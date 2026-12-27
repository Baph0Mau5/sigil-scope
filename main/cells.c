// SPDX-License-Identifier: AGPL-3.0-or-later
// LTE cell wardriving on NoModem's scanner (components/cellscan). Start-up follows NoModem's
// apps/cell_scan/main/app_main.c; the rest is sigil-scope's:
//
// Speed
//   - full sweeps alternate with track passes: after a full sweep, g_cfg.track_passes quick passes
//     visit only the carriers where cells were found (one raster point each, about a second), then
//     a full sweep again for new carriers. Operators reuse their carriers region-wide, so new towers
//     on the road show up in the track passes. The carrier list is kept in NVS for the next boot.
//   - a cell decoded a moment ago nearby is not decoded again (scan_cached): its MIB and SIB1 cost
//     far more than finding it.
//   - chunks are bounded in time (g_cfg.chunk_s), and the Bluetooth window after each one ends as
//     soon as the queue is sent.
// RAM
//   - the scanner's 64 KB of buffers live in the radio's DAC bank 1, which a receive-only build never
//     plays from (scan.c rebuilds what the 15/20 MHz SIB1 reader overwrites there).
// Crystal (NoModem issue #20: a board far off, often slow, finds nothing on the high bands, and only a
// MIB ever stored a value)
//   - three states: none (the wide +-53.7 kHz search), estimated (from PSS offsets of cells that gave
//     no MIB, +-24 kHz), measured (from MIBs, +-15 kHz);
//   - the estimate needs two cells that agree within 1.5 ppm, at most 30 ppm off; sweeps run lowest
//     frequency first, where a ppm is the fewest Hz;
//   - every MIB keeps measuring it while driving (a median of the last 8), so warming up in a car
//     does not walk it out of the narrow search; stored when it moves by more than 1 ppm;
//   - a full sweep that finds nothing after one that found cells widens the search again.
#include "cells.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

#include <esp_sdr/esp_sdr.h>

#include "board_xtal.h"
#include "lte_phy_internal.h"
#include "scan.h"

#include "ble_link.h"
#include "config.h"
#include "drive.h"
#include "gps.h"
#include "out.h"
#include "region.h"
#include "sdlog.h"

#define SCAN_CORE 1
// esp_sdr's DAC bank 1 (esp_sdr_priv.h ESP_SDR_BANK_DAC1_ADDR): 64 KB of internal RAM kept out of the heap.
#define DAC_BANK1 ((float *)0x3fcc0000)
_Static_assert(sizeof(float) * SCAN_FLOATS <= 0x10000, "the scan buffers must fit one 64 KB bank");

static struct cell *s_found;            // SCAN_CELLS_MAX, in PSRAM when there is some
static volatile bool s_abort;
static volatile int64_t s_deadline;     // 0: none
static bool s_ready;
static int s_start_rc = -1;
static unsigned s_cells_total, s_logged, s_chunks, s_cache_hits, s_full_sweeps, s_track_passes;
static int32_t s_now_khz;
static int64_t s_last_full_s, s_last_track_s;

// ---- the crystal ----
static xtal_state_t s_xtal;
static bool s_xtal_fresh;               // a MIB confirmed it this boot (a stored value may have drifted: cold, heat)
static int32_t s_ppb, s_stored_ppb;
static bool s_have_stored;
#define PPB_HIST 8
static int32_t s_ppb_hist[PPB_HIST];
static int s_nhist, s_hist_at;

bool scan_should_stop(void) { return s_abort || (s_deadline && esp_timer_get_time() > s_deadline); }
void cells_abort(void) { s_abort = true; }
int32_t cells_xtal_ppb(void) { return s_ppb; }
xtal_state_t cells_xtal_state(void) { return s_xtal; }
const char *cells_xtal_name(void) { return s_xtal == XTAL_MEASURED ? "measured" : s_xtal == XTAL_ESTIMATED ? "estimated" : "none"; }

static void xtal_apply(xtal_state_t st, int32_t ppb) {
    s_xtal = st;
    s_ppb = ppb;
    (void)esp_sdr_set_freq_corr_ppb(ppb);
}
void cells_xtal_set(bool known, int32_t ppb) {
    s_nhist = 0;
    s_xtal_fresh = false;   // set by hand: confirmed only by a MIB
    if (known) { s_stored_ppb = ppb; s_have_stored = true; }
    xtal_apply(known ? XTAL_MEASURED : XTAL_NONE, known ? ppb : 0);
}
// +-15 kHz once a MIB confirmed the crystal this boot; +-24 kHz for a stored value not yet confirmed (a board
// measured warm indoors and taken out into the cold is several ppm off) or a PSS estimate; else +-53.7 kHz.
static int shifts(void) {
    if (s_xtal == XTAL_MEASURED) return s_xtal_fresh ? 3 : 5;
    return s_xtal == XTAL_ESTIMATED ? 5 : CS_SHIFTS_WIDE;
}

static int cmp32(const void *a, const void *b) { int32_t x = *(const int32_t *)a, y = *(const int32_t *)b; return (x > y) - (x < y); }

// After a chunk: MIB-precise values into the running median; else maybe a PSS estimate.
static void xtal_learn(const struct cell *c, int n) {
    bool got = false;
    for (int i = 0; i < n; i++) {
        if (!c[i].xtal_ok || labs(c[i].ppb) > SCAN_XTAL_MAX_PPB) continue;
        s_ppb_hist[s_hist_at] = c[i].ppb;
        s_hist_at = (s_hist_at + 1) % PPB_HIST;
        if (s_nhist < PPB_HIST) s_nhist++;
        got = true;
    }
    if (got) {
        int32_t v[PPB_HIST];
        memcpy(v, s_ppb_hist, sizeof v);
        qsort(v, (size_t)s_nhist, sizeof v[0], cmp32);
        const int32_t med = v[s_nhist / 2];
        if (s_xtal != XTAL_MEASURED || labs(med - s_ppb) > 300) xtal_apply(XTAL_MEASURED, med);
        s_xtal_fresh = true;
        // NVS is written here, between captures.
        if (!s_have_stored || labs(s_stored_ppb - med) > 1000) {
            if (board_xtal_store(med) == 0) { s_stored_ppb = med; s_have_stored = true; }
        }
        return;
    }
    if (s_xtal != XTAL_NONE) return;
    // No precise value: estimates from PSS offsets, kept across chunks (a drive's chunk often finds one cell).
    // A cell whose MIB decoded is a real cell at the right offset: it counts alone. Otherwise two confident cells
    // (not weak, SNR >= 3 dB) that agree within 1.5 ppm.
    static int32_t est[8];
    static int nest, at;
    for (int i = 0; i < n; i++) {
        if (c[i].weak || c[i].snr_db < 3.0f) continue;
        const int32_t e = esp_sdr_get_freq_corr_ppb() - (int32_t)lroundf(c[i].cfo_hz * 1e9f / ((float)c[i].khz * 1000.0f));
        if (labs(e) > 30000) continue;
        if (c[i].nprb > 0) { nest = 0; xtal_apply(XTAL_ESTIMATED, e); return; }
        for (int j = 0; j < nest; j++)
            if (labs(est[j] - e) <= 1500) { nest = 0; xtal_apply(XTAL_ESTIMATED, (est[j] + e) / 2); return; }
        est[at] = e; at = (at + 1) % 8; if (nest < 8) nest++;
    }
}

// ---- carriers seen (for track passes), kept in NVS ----
// Every carrier a cell was heard on, from full sweeps and track passes alike, with when it was last heard. A
// carrier not heard for CAR_AGE_US drops out; a full sweep adds to the list, it doesn't replace it (on a drive,
// one sweep through a poor patch once cut the list to a single carrier).
#define CAR_MAX 24
#define CAR_AGE_US (20LL * 60 * 1000000)
static int32_t s_car[CAR_MAX];
static int64_t s_car_at[CAR_MAX];
static int s_ncar;
static bool s_car_dirty;
static void car_heard(int32_t khz) {
    const int64_t now = esp_timer_get_time();
    int old = 0;
    for (int i = 0; i < s_ncar; i++) {
        if (labs(s_car[i] - khz) <= 300) { s_car_at[i] = now; return; }
        if (s_car_at[i] < s_car_at[old]) old = i;
    }
    if (s_ncar < CAR_MAX) old = s_ncar++;
    s_car[old] = khz; s_car_at[old] = now; s_car_dirty = true;
}
static void car_age(void) {
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < s_ncar;)
        if (s_car_at[i] && now - s_car_at[i] > CAR_AGE_US) { s_car[i] = s_car[s_ncar - 1]; s_car_at[i] = s_car_at[s_ncar - 1]; s_ncar--; s_car_dirty = true; }
        else i++;
}
static void car_load(void) {
    nvs_handle_t h;
    if (nvs_open("scope", NVS_READONLY, &h) != ESP_OK) return;
    size_t sz = sizeof s_car;
    if (nvs_get_blob(h, "carriers", s_car, &sz) == ESP_OK) s_ncar = (int)(sz / sizeof s_car[0]);
    for (int i = 0; i < s_ncar; i++) s_car_at[i] = esp_timer_get_time();   // from the last boot: fresh until proven quiet
    nvs_close(h);
}
static void car_store(void) {
    nvs_handle_t h;
    if (nvs_open("scope", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "carriers", s_car, sizeof s_car[0] * (size_t)s_ncar);
    nvs_commit(h);
    nvs_close(h);
}

// ---- cells decoded a moment ago (scan_cached) ----
typedef struct { int32_t khz; int pci, nprb, ports; bool sib1; struct sib1_info si; int64_t at; double lat, lon; bool pos; } dcache_t;
#define DCACHE_MAX 64
#define DCACHE_US (5LL * 60 * 1000000)
static dcache_t *s_dc;

static double metres(double la1, double lo1, double la2, double lo2) {
    const double k = 111320.0, x = (lo2 - lo1) * k * cos(la1 * M_PI / 180.0), y = (la2 - la1) * k;
    return sqrt(x * x + y * y);
}
bool scan_cached(struct cell *c) {
    if (!s_dc || s_xtal != XTAL_MEASURED) return false;   // a decode still teaches the crystal
    sigil_gps_t g;
    const bool pos = gps_get(&g);
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < DCACHE_MAX; i++) {
        dcache_t *d = &s_dc[i];
        if (!d->at || d->pci != c->pci || labs(d->khz - c->khz) > 300 || now - d->at > DCACHE_US) continue;
        // A PCI is reused by towers a few km apart: trust the copy only nearby (or for 2 minutes without a fix).
        if (pos && d->pos ? metres(g.lat, g.lon, d->lat, d->lon) > 1500 : now - d->at > 120LL * 1000000) continue;
        c->nprb = d->nprb; c->ports = d->ports; c->sib1 = d->sib1; c->si = d->si;
        c->xtal_ok = false; c->ppb = s_ppb;
        s_cache_hits++;
        return true;
    }
    return false;
}
static void dcache_put(const struct cell *c, const sigil_gps_t *g) {
    if (!s_dc || !c->nprb) return;
    int slot = 0;
    for (int i = 0; i < DCACHE_MAX; i++) {
        if (s_dc[i].pci == c->pci && labs(s_dc[i].khz - c->khz) <= 300) { slot = i; break; }
        if (s_dc[i].at < s_dc[slot].at) slot = i;
    }
    s_dc[slot] = (dcache_t){ c->khz, c->pci, c->nprb, c->ports, c->sib1, c->si, esp_timer_get_time(), g->lat, g->lon, g->valid };
}

// ---- output ----
// Every FDD band the radio reaches (1840-2780 MHz), as NoModem's cell_scan has them; lowest first.
static const int32_t ALL[][2] = {
    { 1840000, 1880000 }, { 1930000, 2020000 }, { 2110000, 2200000 }, { 2350000, 2360000 }, { 2620000, 2690000 },
};

// EARFCN of a downlink frequency in a band (36.101 table 5.7.3-1).
static int earfcn(int band, int32_t khz) {
    static const struct { int band, flow_mhz10, noff; } T[] = {
        { 1, 21100, 0 }, { 2, 19300, 600 }, { 3, 18050, 1200 }, { 4, 21100, 1950 }, { 7, 26200, 2750 },
        { 23, 21800, 7500 }, { 25, 19300, 8040 }, { 30, 23500, 9770 }, { 33, 19000, 36000 }, { 34, 20100, 36200 },
        { 38, 25700, 37750 }, { 39, 18800, 38250 }, { 40, 23000, 38650 }, { 41, 24960, 39650 },
        { 65, 21100, 65536 }, { 66, 21100, 66436 }, { 70, 19950, 68336 },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (T[i].band == band) return T[i].noff + (int)(khz / 100) - T[i].flow_mhz10;
    return -1;
}

// Cells already logged: again only after 2 minutes (a new position for the same tower).
typedef struct { int32_t khz; int pci; int64_t at; } seen_t;
#define SEEN_MAX 128
static seen_t *s_seen;
static bool seen_recently(int32_t khz, int pci) {
    int64_t now = esp_timer_get_time();
    int old = 0;
    for (int i = 0; i < SEEN_MAX; i++) {
        if (s_seen[i].pci == pci && labs(s_seen[i].khz - khz) <= 300 && s_seen[i].at && now - s_seen[i].at < 120LL * 1000000)
            return true;
        if (s_seen[i].at < s_seen[old].at) old = i;
    }
    s_seen[old] = (seen_t){ khz, pci, now };
    return false;
}

static void emit(const struct cell *c) {
    s_cells_total++;
    car_heard(c->khz);
    sigil_gps_t g;
    gps_get(&g);
    dcache_put(c, &g);
    if (seen_recently(c->khz, c->pci)) return;
    // SIB1's freqBandIndicator stops at 64: a cell on a higher band (66, US AWS) says 64 and puts the real band in
    // an extension (freqBandIndicator-v9e0) the SIB1 reader doesn't decode. So 64 means "ask the frequency".
    const bool sib_band = c->sib1 && c->si.band > 0 && c->si.band != 64;
    int band = sib_band ? c->si.band : c->band;
    if (!sib_band) {
        // No SIB1 to say: where bands overlap, the first of the user's bands that holds the frequency (in the
        // US, 2110-2170 MHz is band 66, not band 1).
        uint8_t rb[16];
        const int nrb = region_bands(rb, sizeof rb);
        for (int b = 0; b < nrb; b++) {
            int32_t lo, hi;
            if (cells_band_range(rb[b], &lo, &hi) == 0 && c->khz >= lo && c->khz <= hi) { band = rb[b]; break; }
        }
    }
    const bool tdd = c->layout >= CS_TDD_NORMAL;
    sd_cell_t r = { .earfcn = earfcn(band, c->khz), .band = band, .pci = c->pci, .prb = c->nprb,
                    .mhz = c->khz / 1000.0f, .sig_db = c->signal_db, .snr_db = c->snr_db, .tdd = tdd };
    char ids[160] = "";
    if (c->sib1 && c->si.nplmn > 0) {
        r.mcc = c->si.plmn[0].mcc; r.mnc = c->si.plmn[0].mnc; r.mnc_digits = c->si.plmn[0].mnc_digits;
        r.tac = c->si.tac; r.ci = c->si.cell_id;
        if (region_note_mcc(r.mcc)) {
            char j[300];
            region_json(j, sizeof j, false);
            out_json(j, true);
        }
        snprintf(ids, sizeof ids, ",\"mcc\":%d,\"mnc\":%d,\"mncd\":%d,\"tac\":%u,\"ci\":%u,\"enb\":%u,\"barred\":%s",
                 r.mcc, r.mnc, r.mnc_digits, r.tac, r.ci, r.ci >> 8, c->si.barred ? "true" : "false");
    }
    char pos[96] = "";
    if (g.valid) snprintf(pos, sizeof pos, ",\"lat\":%.6f,\"lon\":%.6f,\"alt\":%.1f", g.lat, g.lon, g.alt);
    out_jsonf(true, "{\"t\":\"cell\",\"rat\":\"lte\",\"mhz\":%.1f,\"band\":%d,\"earfcn\":%d,\"pci\":%d,\"duplex\":\"%s\","
                    "\"prb\":%d,\"sig\":%.1f,\"snr\":%.1f%s%s,\"up\":%lu}",
              (double)r.mhz, band, r.earfcn, c->pci, tdd ? "TDD" : "FDD", c->nprb, (double)c->signal_db,
              (double)c->snr_db, ids, pos, (unsigned long)(esp_timer_get_time() / 1000000));
    if (log_to_sd()) sdlog_cell(&r, &g);
    s_logged++;
}

// ---- the radio between the scanner and Bluetooth ----
static bool s_have_radio;
static int64_t s_radio_since;

static void radio_take(void) {
    if (s_have_radio) return;
    ble_link_quiet(true);
    s_have_radio = true;
    s_radio_since = esp_timer_get_time();
    s_deadline = s_radio_since + (int64_t)(g_cfg.chunk_s ? g_cfg.chunk_s : 8) * 1000000;
}
// Gives the radio back once the chunk time is up (or now, with force), then a Bluetooth window.
static void radio_give(bool force) {
    if (!s_have_radio) return;
    if (!force && esp_timer_get_time() < s_deadline) return;
    s_deadline = 0;
    s_have_radio = false;
    ble_link_quiet(false);
    if (!ble_link_on() || !log_to_ble()) return;
    // The window ends once the link is up and the queue is sent, after at least 300 ms (commands get
    // in); nobody connected before the chunk: 1 s of advertising, so Rune Link can find the board.
    const int64_t t0 = esp_timer_get_time();
    const int64_t max_us = ble_link_was_connected() ? (int64_t)g_cfg.ble_window_s * 1000000 : 1000000;
    while (esp_timer_get_time() - t0 < max_us) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (esp_timer_get_time() - t0 >= 300000 && ble_link_connected() && out_queued() == 0) break;
    }
}

// One range [lo, hi] kHz, in as many chunks as the deadline makes it. false: stopped.
static bool sweep_range(int32_t lo, int32_t hi) {
    while (lo <= hi) {
        if (!drive_running() || s_abort) return false;
        radio_take();
        s_now_khz = lo;
        const int32_t r[1][2] = { { lo, hi } };
        const int n = scan_run(r, 1, 100, shifts(), s_found, SCAN_CELLS_MAX);
        s_chunks++;
        if (n > 0) {
            xtal_learn(s_found, n);
            for (int i = 0; i < n; i++) emit(&s_found[i]);
        }
        if (s_abort) return false;
        lo = scan_next_khz > lo ? scan_next_khz : lo + 100;
        radio_give(false);
    }
    return true;
}

// LTE FDD downlinks (36.101 table 5.5-1), clipped to what the radio reaches (1840-2780 MHz). Bands overlap
// (1, 4, 65, 66; 2, 25), so a band's range comes from this table, never from scan_band(), which names only
// the first band of a frequency.
static const struct { uint8_t band; int32_t lo, hi; } FDD[] = {
    { 1, 2110000, 2170000 }, { 2, 1930000, 1990000 }, { 3, 1840000, 1880000 }, { 4, 2110000, 2155000 },
    { 7, 2620000, 2690000 }, { 23, 2180000, 2200000 }, { 25, 1930000, 1995000 }, { 30, 2350000, 2360000 },
    { 65, 2110000, 2200000 }, { 66, 2110000, 2200000 }, { 70, 1995000, 2020000 },
};
static const uint8_t TDD_IN_REACH[] = { 33, 34, 35, 36, 37, 38, 39, 40, 41 };

int cells_band_range(int band, int32_t *lo, int32_t *hi) {
    for (size_t i = 0; i < sizeof FDD / sizeof FDD[0]; i++)
        if (FDD[i].band == band) { *lo = FDD[i].lo; *hi = FDD[i].hi; return 0; }
    for (size_t i = 0; i < sizeof TDD_IN_REACH; i++) if (TDD_IN_REACH[i] == band) return -2;
    return -1;
}

// The kHz ranges of a full sweep: every band in reach, or the bands in g_cfg.bands, lowest first (an
// unknown crystal is the fewest Hz off there), overlaps merged so no raster point is searched twice.
static int ranges(int32_t (*out)[2], int max) {
    int k = 0;
    uint8_t bl[16];
    const int nb = region_bands(bl, sizeof bl);
    if (!nb) {
        for (size_t i = 0; i < sizeof ALL / sizeof ALL[0] && k < max; i++) { out[k][0] = ALL[i][0]; out[k][1] = ALL[i][1]; k++; }
        return k;
    }
    for (int b = 0; b < nb && k < max; b++) {
        int32_t a, z;
        if (cells_band_range(bl[b], &a, &z) == 0) { out[k][0] = a; out[k][1] = z; k++; }
    }
    for (int i = 1; i < k; i++)
        for (int j = i; j > 0 && out[j][0] < out[j - 1][0]; j--) {
            int32_t t0 = out[j][0], t1 = out[j][1];
            out[j][0] = out[j - 1][0]; out[j][1] = out[j - 1][1]; out[j - 1][0] = t0; out[j - 1][1] = t1;
        }
    int m = 0;
    for (int i = 0; i < k; i++) {
        if (m && out[i][0] <= out[m - 1][1] + 100) { if (out[i][1] > out[m - 1][1]) out[m - 1][1] = out[i][1]; }
        else { out[m][0] = out[i][0]; out[m][1] = out[i][1]; m++; }
    }
    return m;
}

static void full_sweep(void) {
    int32_t rg[CFG_MAX_BANDS + 5][2];
    const int nr = ranges(rg, CFG_MAX_BANDS + 5);
    const int64_t t0 = esp_timer_get_time();
    const unsigned before = s_cells_total;
    bool done = true;
    for (int i = 0; i < nr && done; i++) {
        // The region may have been learned during this sweep: sweep only what is still wanted of this range.
        int32_t now_rg[CFG_MAX_BANDS + 5][2];
        const int nn = ranges(now_rg, CFG_MAX_BANDS + 5);
        for (int j = 0; j < nn && done; j++) {
            const int32_t lo = rg[i][0] > now_rg[j][0] ? rg[i][0] : now_rg[j][0];
            const int32_t hi = rg[i][1] < now_rg[j][1] ? rg[i][1] : now_rg[j][1];
            if (lo <= hi) done = sweep_range(lo, hi);
        }
    }
    radio_give(true);
    if (!done) return;
    s_full_sweeps++;
    s_last_full_s = (esp_timer_get_time() - t0) / 1000000;
    const bool found = s_cells_total > before;
    if (!found && region_sweep_empty()) {
        char j[300];
        region_json(j, sizeof j, false);
        out_json(j, true);   // nothing in the remembered region: every band next
    }
    // Nothing in a whole sweep, after cells were heard or with a crystal value this boot never confirmed: maybe it
    // walked off. Search wider, still around the value (the wide search then covers it +-27 ppm at 2 GHz).
    if (!found && s_xtal != XTAL_NONE && (s_ncar || !s_xtal_fresh)) {
        xtal_apply(s_xtal == XTAL_MEASURED ? XTAL_ESTIMATED : XTAL_NONE, s_ppb);
        s_xtal_fresh = false;
        s_nhist = 0;
        out_jsonf(true, "{\"t\":\"xtal\",\"state\":\"%s\",\"ppb\":%ld,\"why\":\"empty sweep\"}", cells_xtal_name(), (long)s_ppb);
    }
    car_age();
    if (s_car_dirty) { car_store(); s_car_dirty = false; }   // NVS, between sweeps
}

static void track_pass(void) {
    const int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < s_ncar; i++)
        if (!sweep_range(s_car[i], s_car[i])) { radio_give(true); return; }
    radio_give(true);
    s_track_passes++;
    s_last_track_s = (esp_timer_get_time() - t0) / 1000000;
}

// ---- one-off jobs from commands ----
typedef struct { cell_job_t j; int32_t a, b; int arg; } job_t;
static QueueHandle_t s_jobs;

static void run_job(const job_t *j) {
    s_abort = false;
    s_deadline = 0;
    ble_link_quiet(true);
    if (j->j == JOB_DIAG) {
        // One raster point with every step printed, as NoModem's "diag": the burst power (dBFS) shows whether
        // anything reaches the radio at all. The crystal is not learned from it.
        const int32_t r[1][2] = { { j->a, j->a } };
        scan_diag = 1;
        out_text("diag: %ld.%ld MHz, crystal %ld ppb\n", (long)(j->a / 1000), (long)(j->a % 1000 / 100), (long)esp_sdr_get_freq_corr_ppb());
        int n = scan_run(r, 1, 100, shifts(), s_found, SCAN_CELLS_MAX);
        scan_diag = 0;
        ble_link_quiet(false);
        scan_print(s_found, n);
        return;
    }
    if (j->j == JOB_SCAN) {
        const int32_t r[1][2] = { { j->a, j->b } };
        int n = scan_run(r, 1, 100, shifts(), s_found, SCAN_CELLS_MAX);
        ble_link_quiet(false);
        scan_print(s_found, n);
        if (n > 0) { xtal_learn(s_found, n); for (int i = 0; i < n; i++) emit(&s_found[i]); }
        return;
    }
    if (j->j == JOB_LOCK) scan_lock(j->a, j->arg, shifts());
    else if (j->j == JOB_NR) nr_scan(j->arg, j->a, s_xtal == XTAL_MEASURED);
    else if (j->j == JOB_SELFTEST) scan_selftest();
    ble_link_quiet(false);
}

static TaskHandle_t s_task;

static void cells_task(void *arg) {
    (void)arg;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   // cells_init() is done (or failed)
    unsigned since_full = 0;
    for (;;) {
        job_t j;
        if (xQueueReceive(s_jobs, &j, 0) == pdTRUE) { run_job(&j); continue; }
        if (!drive_running() || !g_cfg.cells || !s_ready) { s_abort = false; vTaskDelay(pdMS_TO_TICKS(200)); continue; }
        s_abort = false;
        // Track passes only with known carriers and a crystal good enough to find them quickly.
        if (s_ncar && s_xtal != XTAL_NONE && g_cfg.track_passes && since_full < g_cfg.track_passes) {
            track_pass();
            since_full++;
        } else {
            full_sweep();
            since_full = 0;
        }
    }
}

int cells_prealloc(void) { return pusch_arena_init(); }

bool cells_init(void) {
    s_jobs = xQueueCreate(2, sizeof(job_t));
    s_found = heap_caps_calloc(SCAN_CELLS_MAX, sizeof *s_found, MALLOC_CAP_SPIRAM);
    if (!s_found) s_found = heap_caps_calloc(SCAN_CELLS_MAX, sizeof *s_found, MALLOC_CAP_INTERNAL);
    s_seen = heap_caps_calloc(SEEN_MAX, sizeof *s_seen, MALLOC_CAP_SPIRAM);
    if (!s_seen) s_seen = heap_caps_calloc(SEEN_MAX, sizeof *s_seen, MALLOC_CAP_INTERNAL);
    s_dc = heap_caps_calloc(DCACHE_MAX, sizeof *s_dc, MALLOC_CAP_SPIRAM);   // optional: no cache without PSRAM
    if (!s_found || !s_seen) return false;
    car_load();
    int32_t ppb = 0;
    s_have_stored = board_xtal_load(&ppb) == 0;
    s_stored_ppb = ppb;
    s_xtal = s_have_stored ? XTAL_MEASURED : XTAL_NONE;
    s_ppb = ppb;
    int rc = esp_sdr_set_freq_corr_ppb(ppb);
    if (rc == 0) rc = esp_sdr_init();
    if (rc == 0) rc = esp_sdr_rx_set_lpf(0);
    if (rc == 0) rc = esp_sdr_rx_set_gain(40);
    if (rc == 0) rc = scan_init(DAC_BANK1);
    s_start_rc = rc;
    s_ready = rc == 0;
    return s_ready;
}

// Created first thing at boot: its 16 KB stack needs one piece of internal RAM, and later the heap is in
// pieces (Bluetooth, the arena). It waits for cells_go().
bool cells_start(void) {
    return xTaskCreatePinnedToCore(cells_task, "cells", 16384, NULL, 5, &s_task, SCAN_CORE) == pdPASS;
}
void cells_go(void) { if (s_task) xTaskNotifyGive(s_task); }

bool cells_job(cell_job_t j, int32_t a, int32_t b, int arg) {
    if (!s_ready) return false;
    job_t x = { j, a, b, arg };
    cells_abort();     // a drive chunk in progress gives way
    return xQueueSend(s_jobs, &x, 0) == pdTRUE;
}

void cells_status(char *out, int cap) {
    snprintf(out, cap, "\"cells_on\":%s,\"cells_ok\":%s,\"cells_rc\":%d,\"cells\":%u,\"cells_logged\":%u,\"chunks\":%u,"
                       "\"carriers\":%d,\"full\":%u,\"full_s\":%lld,\"track\":%u,\"track_s\":%lld,\"cached\":%u,"
                       "\"scan_mhz\":%.1f,\"xtal\":\"%s\",\"xtal_ppb\":%ld",
             g_cfg.cells ? "true" : "false", s_ready ? "true" : "false", s_start_rc, s_cells_total, s_logged, s_chunks,
             s_ncar, s_full_sweeps, (long long)s_last_full_s, s_track_passes, (long long)s_last_track_s, s_cache_hits,
             s_now_khz / 1000.0, cells_xtal_name(), (long)s_ppb);
}
