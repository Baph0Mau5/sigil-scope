// SPDX-License-Identifier: AGPL-3.0-or-later
// sigil-scope: an ESP32-S3 dedicated to wardriving LTE cell towers (NoModem's receive-only scanner on the
// S3's own radio), and nothing else: no Sub-GHz, Wi-Fi or Bluetooth scanning. Logs to the SD card, to Rune over Bluetooth
// (Rune Link), or both; USB serial always gets every line. Commands come from USB serial or from
// Rune over Bluetooth, one per line ("help" lists them).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tasks.h"
#include "nvs_flash.h"

#include "board_xtal.h"
#include "sdr_os.h"
#include <esp_sdr/esp_sdr.h>

#include "ble_ctl.h"
#include "ble_link.h"
#include "board.h"
#include "bus.h"
#include "cells.h"
#include "config.h"
#include "drive.h"
#include "gps.h"
#include "out.h"
#include "region.h"
#include "sdlog.h"
#include "scan.h"

#define FW "sigil-scope/" SCOPE_VERSION

static bool s_sd, s_cells, s_ble;

// ---- replies ----
static void reply(const char *msg) {
    char q[OUT_LINE_MAX - 32];
    sigil_json_quote(q, sizeof q, msg);
    out_jsonf(false, "{\"t\":\"reply\",\"msg\":%s}", q);
}
static void replyf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void replyf(const char *fmt, ...) {
    char b[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    reply(b);
}

static void hello(void) {
    out_jsonf(false, "{\"t\":\"hello\",\"fw\":\"" FW "\",\"chip\":\"esp32s3\",\"board\":\"%s\",\"band\":\"2g4\","
                     "\"job\":\"cells\",\"cells\":%s,\"gps\":%s,\"sd\":%s,\"log\":\"%s\",\"ble\":%s,\"rx_only\":true}",
              g_board.name, s_cells ? "true" : "false", gps_talking() ? "true" : "false",
              s_sd ? "true" : "false", LOG_MODE_INFO[g_cfg.log].name, s_ble ? "true" : "false");
}

static void stat_line(void) {
    sigil_gps_t g;
    gps_get(&g);
    char c[300], sd[120];
    cells_status(c, sizeof c);
    sdlog_status(sd, sizeof sd);
    out_jsonf(false, "{\"t\":\"stat\",\"wifi\":0,\"ble\":0,\"ch\":0,\"run\":%s,\"up\":%u,\"drive_s\":%u,\"log\":\"%s\",\"bt_link\":\"%s\",\"q\":%u,"
                     "\"qdrop\":%u,\"gps\":%d,\"sats\":%d,\"gps_talk\":%s,%s,%s,\"heap\":%u,\"psram\":%u}",
              drive_running() ? "true" : "false", (unsigned)(esp_timer_get_time() / 1000000), drive_seconds(),
              LOG_MODE_INFO[g_cfg.log].name, ble_link_state(), out_queued(), out_dropped(), g.valid ? g.fix : 0,
              g.sats, gps_talking() ? "true" : "false", c, sd,
              (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

// ---- the log mode, with what each choice costs ----
static void log_list(void) {
    out_text("\nLogging: where finds go (USB serial gets every line in every mode). Now: %s.\n\n",
             LOG_MODE_INFO[g_cfg.log].name);
    for (int i = 0; i < LOG_MODES; i++) {
        const log_mode_info_t *m = &LOG_MODE_INFO[i];
        out_text("  log %-5s %s%s\n        + %s\n        - %s\n\n", m->name, m->title, i == (int)g_cfg.log ? "  (now)" : "",
                 m->pros, m->cons);
        char t[90], p[300], c[300];
        sigil_json_quote(t, sizeof t, m->title);
        sigil_json_quote(p, sizeof p, m->pros);
        sigil_json_quote(c, sizeof c, m->cons);
        out_jsonf(false, "{\"t\":\"logmode\",\"name\":\"%s\",\"title\":%s,\"pros\":%s,\"cons\":%s,\"now\":%s}", m->name, t, p,
                  c, i == (int)g_cfg.log ? "true" : "false");
    }
    if (!s_sd && g_board.sd_cs >= 0) out_text("  (no SD card was found at power-on)\n");
    if (g_board.sd_cs < 0) out_text("  (this board has no SD card slot: sd and both log nothing to a card)\n");
}

static void log_set(const char *name) {
    int m = log_mode_from(name);
    if (m < 0) { replyf("log: unknown mode \"%s\"; one of both, sd, ble, usb", name); return; }
    if ((m == LOG_SD || m == LOG_BOTH) && !s_sd) reply("log: note: no SD card is mounted; insert one and restart");
    const bool restart = cfg_ble_needed((log_mode_t)m) != cfg_ble_needed(g_cfg.log);
    const bool was_running = drive_running();
    if (was_running) drive_stop();
    g_cfg.log = (log_mode_t)m;
    cfg_save();
    replyf("log: %s (%s)%s", LOG_MODE_INFO[m].name, LOG_MODE_INFO[m].title,
           restart ? "; restarting to switch Bluetooth on or off" : "");
    if (restart) { vTaskDelay(pdMS_TO_TICKS(300)); esp_restart(); }
    if (was_running) drive_start();
}

// ---- regions ----
static void region_show(bool with_list) {
    char j[OUT_LINE_MAX];
    region_json(j, sizeof j, with_list);
    out_json(j, false);
    if (!with_list) return;
    out_text("\nRegion: which LTE bands the drive sweeps. Now: %s (%s).\n  region auto   every band until a cell's country code says where you are, then that region's bands (default)\n",
             region_now_id(), region_mode_name());
    for (int i = 0; i < REGION_COUNT; i++) {
        out_text("  region %-5s %s: bands", REGIONS[i].id, REGIONS[i].name);
        for (int k = 0; k < REGIONS[i].nbands; k++) out_text(" %u", REGIONS[i].bands[k]);
        out_text("\n");
    }
    out_text("  region all    every band in reach, always\n  cells bands 2,66,30   an exact list\n\n");
}
// auto | all | a region id: from the console or from Rune.
static void region_set(const char *id) {
    const int r = region_find(id);
    if (!strcmp(id, "auto")) { g_cfg.rmode = RMODE_AUTO; }
    else if (!strcmp(id, "all")) { g_cfg.rmode = RMODE_REGION; g_cfg.region = 0xFF; }
    else if (r >= 0) { g_cfg.rmode = RMODE_REGION; g_cfg.region = (uint8_t)r; }
    else { replyf("region: unknown \"%s\"; region lists them", id); return; }
    cfg_save();
    region_show(false);   // the next sweep uses it
}

// ---- what Rune asks every Sigil board for when it connects ----
static void info_line(void) {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char rj[OUT_LINE_MAX];
    region_json(rj, sizeof rj, true);
    out_jsonf(false, "{\"t\":\"info\",\"board\":\"%s\",\"id\":\"%02X%02X\",\"fw\":\"" FW "\",\"chip\":\"esp32s3\","
                     "\"screen\":false,\"sd\":%s,\"gps\":%s,\"5g\":false,\"band\":\"2g4\",\"role\":\"off\",\"pair_open\":%s,"
                     "\"wardrive\":true,\"scope\":{\"job\":\"cells\",\"cells\":%s,\"log\":\"%s\",\"xtal\":\"%s\"}}",
              g_board.name, mac[4], mac[5], s_sd ? "true" : "false", gps_talking() ? "true" : "false",
              ble_ctl_pairing_open() ? "true" : "false", s_cells ? "true" : "false",
              LOG_MODE_INFO[g_cfg.log].name, cells_xtal_name());
    out_json(rj, false);
}
static void gps_line(void) {
    sigil_gps_t g;
    gps_get(&g);
    if (!g.valid && !gps_talking()) return;   // no NMEA from it: no GPS to report
    if (g.valid) out_jsonf(false, "{\"t\":\"gps\",\"fix\":%d,\"sats\":%d,\"lat\":%.6f,\"lon\":%.6f,\"alt\":%.1f,\"spd\":%.1f}",
                           g.fix, g.sats, g.lat, g.lon, g.alt, g.speed_mps);
    else out_jsonf(false, "{\"t\":\"gps\",\"fix\":0,\"sats\":%d,\"lat\":0,\"lon\":0,\"alt\":0,\"spd\":0}", g.sats);
}
static void sd_line(void) {
    out_jsonf(false, "{\"t\":\"sd\",\"state\":\"%s\",\"on\":%s,\"file\":%d,\"rows\":0}", s_sd ? "ok" : "none",
              s_sd && log_to_sd() ? "true" : "false", sdlog_drive());
}

// ---- commands ----
static int32_t mhz_to_khz(const char *s) { return (int32_t)(strtof(s, NULL) * 10.0f + 0.5f) * 100; }

static void help(void) {
    out_text("\nsigil-scope commands (USB serial or Bluetooth):\n"
             "  scan | start        start the wardrive (new log files)      stop       stop it\n"
             "  status | id         a status / hello line                    log [mode] show or pick the logging\n"
             "  cells on|off        LTE cells in the drive\n"
             "  region [auto|all|us|ca|latam|eu|mea|apac]   which bands the drive sweeps (region alone lists them)\n"
             "  cells bands 2,66,30   cells chunk <s>   cells track <passes>   cells window <s>   cells share hold|drop\n"
             "  autostart on|off    start the drive at power-on\n"
             "  lte <band> | lte <from MHz> <to MHz>   one scan, printed (drive stopped)\n"
             "  diag <MHz>          one point, every step printed (burst power: is any signal reaching the radio?)\n"
             "  lock <MHz> [PCI]    signal meter   nr [band|MHz] 5G NR search   selftest   xtal [set <ppb>|clear]\n"
             "  unpair              forget paired centrals   reboot\n\n");
}

static bool parse_list_u32(const char *s, uint32_t *out, int max, int *n, bool mhz) {
    *n = 0;
    char b[160];
    snprintf(b, sizeof b, "%s", s);
    for (char *t = strtok(b, ", "); t && *n < max; t = strtok(NULL, ", ")) {
        float v = strtof(t, NULL);
        if (v <= 0) return false;
        out[(*n)++] = mhz ? (uint32_t)(v * 1000.0f + 0.5f) : (uint32_t)v;
    }
    return *n > 0;
}

static void cmd(char *line) {
    while (*line == ' ') line++;
    size_t L = strlen(line);
    while (L && (line[L - 1] == '\r' || line[L - 1] == '\n' || line[L - 1] == ' ')) line[--L] = 0;
    if (!L) return;
    // Rune's JSON commands for Sigil boards: {"cmd":"scan",...}, {"cmd":"stop"}, {"cmd":"id"}.
    if (line[0] == '{') {
        char *c = strstr(line, "\"cmd\"");
        if (!c) return;
        if (strstr(c, "\"scan\"")) drive_start();
        else if (strstr(c, "\"stop\"")) drive_stop();
        else if (strstr(c, "\"id\"")) hello();
        else if (strstr(c, "\"region\"")) { char *v = strstr(c, "\"v\":\""); if (v) { char m[12] = ""; sscanf(v + 5, "%11[a-z]", m); region_set(m); } else region_show(true); }
        else if (strstr(c, "\"log\"")) { char *v = strstr(c, "\"v\":\""); if (v) { char m[8] = ""; sscanf(v + 5, "%7[a-z]", m); log_set(m); } else log_list(); }
        else reply("not supported on sigil-scope");
        return;
    }
    char *w[8];
    int n = 0;
    for (char *t = strtok(line, " "); t && n < 8; t = strtok(NULL, " ")) w[n++] = t;
    const char *a = w[0];
    if (!strcmp(a, "help") || !strcmp(a, "?")) help();
    else if (!strcmp(a, "scan") || !strcmp(a, "start")) {
        if (n > 1) { reply("scan takes no arguments here; for one cell scan use: lte <band>"); return; }
        drive_start();
    }
    else if (!strcmp(a, "stop")) { drive_stop(); cells_abort(); }
    else if (!strcmp(a, "status")) stat_line();
    else if (!strcmp(a, "region")) { if (n == 1) region_show(true); else region_set(w[1]); }
    else if (!strcmp(a, "info")) info_line();
    else if (!strcmp(a, "gps")) gps_line();
    else if (!strcmp(a, "sd")) sd_line();
    else if (!strcmp(a, "batt")) out_json("{\"t\":\"batt\",\"present\":false,\"mv\":0}", false);
    else if (!strcmp(a, "cluster")) out_json("{\"t\":\"cluster\",\"role\":\"off\",\"linked\":false,\"nodes\":0}", false);
    else if (!strcmp(a, "id")) hello();
    else if (!strcmp(a, "log")) { if (n == 1) log_list(); else log_set(w[1]); }
    else if (!strcmp(a, "stream") && n == 2) { ble_ctl_set_stream(!strcmp(w[1], "on")); reply("ok"); }
    else if (!strcmp(a, "autostart") && n == 2) { g_cfg.autostart = !strcmp(w[1], "on"); cfg_save(); replyf("autostart %s", g_cfg.autostart ? "on" : "off"); }
    else if (!strcmp(a, "cells") && n >= 2) {
        if (!strcmp(w[1], "on") || !strcmp(w[1], "off")) g_cfg.cells = !strcmp(w[1], "on");
        else if (!strcmp(w[1], "bands") && n == 3) {
            if (region_find(w[2]) >= 0 || !strcmp(w[2], "auto") || !strcmp(w[2], "all")) { region_set(w[2]); return; }
            uint32_t v[CFG_MAX_BANDS]; int k;
            if (!parse_list_u32(w[2], v, CFG_MAX_BANDS, &k, false)) { reply("cells bands: auto, all, a region (region lists them), or bands such as 2,66,30"); return; }
            int kept = 0;
            for (int i = 0; i < k; i++) {
                int32_t lo, hi;
                int rc = cells_band_range((int)v[i], &lo, &hi);
                if (rc == 0) g_cfg.bands[kept++] = (uint8_t)v[i];
                else replyf("cells bands: band %lu skipped (%s)", (unsigned long)v[i], rc == -2 ? "TDD, not read yet" : "out of reach");
            }
            if (!kept) { reply("cells bands: none of those bands can be swept; kept the old setting"); return; }
            g_cfg.nbands = (uint8_t)kept;
            g_cfg.rmode = RMODE_BANDS;
            cfg_save();
            region_show(false);
            return;
        } else if (!strcmp(w[1], "chunk") && n == 3) {
            int v = atoi(w[2]);
            // hold keeps the link with 15 s of peripheral latency: a chunk must end well before that
            if (v < 2 || v > (g_cfg.ble_share ? 60 : 10)) { replyf("cells chunk: 2 to %d s", g_cfg.ble_share ? 60 : 10); return; }
            g_cfg.chunk_s = (uint8_t)v;
        } else if (!strcmp(w[1], "track") && n == 3) {
            int v = atoi(w[2]);
            if (v < 0 || v > 100) { reply("cells track: 0 (always full sweeps) to 100 passes"); return; }
            g_cfg.track_passes = (uint8_t)v;
        } else if (!strcmp(w[1], "window") && n == 3) {
            int v = atoi(w[2]);
            if (v < 1 || v > 120) { reply("cells window: 1 to 120 s"); return; }
            g_cfg.ble_window_s = (uint16_t)v;
        } else if (!strcmp(w[1], "share") && n == 3 && (!strcmp(w[2], "hold") || !strcmp(w[2], "drop"))) {
            g_cfg.ble_share = !strcmp(w[2], "drop");
            if (!g_cfg.ble_share && g_cfg.chunk_s > 10) g_cfg.chunk_s = 10;
        } else { help(); return; }
        cfg_save();
        replyf("cells %s, region %s (%s), chunk %u s, track %u passes, window %u s, share %s", g_cfg.cells ? "on" : "off",
               region_now_id(), region_mode_name(), g_cfg.chunk_s, g_cfg.track_passes, g_cfg.ble_window_s, g_cfg.ble_share ? "drop" : "hold");
    }
    else if (!strcmp(a, "lte") && (n == 2 || n == 3)) {
        if (drive_running()) { reply("lte: stop the drive first"); return; }
        int32_t lo, hi;
        if (n == 3) { lo = mhz_to_khz(w[1]); hi = mhz_to_khz(w[2]); }
        else {
            int band = atoi(w[1]);
            int rc = cells_band_range(band, &lo, &hi);
            if (rc == -2) { replyf("lte: band %d is TDD: the scanner finds TDD cells but can't read them yet", band); return; }
            if (rc != 0) { replyf("lte: band %d is out of this radio's reach (about 1840-2780 MHz)", band); return; }
        }
        reply(cells_job(JOB_SCAN, lo, hi, 0) ? "lte: scanning; \"stop\" ends it" : "lte: the cell radio did not start");
    }
    else if (!strcmp(a, "lock") && (n == 2 || n == 3)) {
        if (drive_running()) { reply("lock: stop the drive first"); return; }
        reply(cells_job(JOB_LOCK, mhz_to_khz(w[1]), 0, n == 3 ? atoi(w[2]) : -1) ? "lock: on; \"stop\" ends it" : "lock: not available");
    }
    else if (!strcmp(a, "nr") && n <= 2) {
        if (drive_running()) { reply("nr: stop the drive first"); return; }
        float v = n == 2 ? strtof(w[1], NULL) : 0;
        cells_job(JOB_NR, v >= 1000 ? (int32_t)(v * 1000) : 0, 0, v < 1000 ? (int)v : 0);
    }
    else if (!strcmp(a, "diag") && n == 2) {
        if (drive_running()) { reply("diag: stop the drive first"); return; }
        if (!cells_job(JOB_DIAG, mhz_to_khz(w[1]), 0, 0)) reply("diag: not available");
    }
    else if (!strcmp(a, "selftest")) { if (!cells_job(JOB_SELFTEST, 0, 0, 0)) reply("selftest: not available"); }
    else if (!strcmp(a, "xtal")) {
        int32_t ppb;
        if (n == 3 && !strcmp(w[1], "set")) {
            long v = strtol(w[2], NULL, 10);
            if (labs(v) > ESP_SDR_FREQ_CORR_MAX_PPB) { replyf("xtal set: within +-%d ppb", ESP_SDR_FREQ_CORR_MAX_PPB); return; }
            board_xtal_store((int32_t)v); esp_sdr_set_freq_corr_ppb((int32_t)v); cells_xtal_set(true, (int32_t)v);
            replyf("xtal: %ld ppb stored", v);
        } else if (n == 2 && !strcmp(w[1], "clear")) {
            board_xtal_clear(); esp_sdr_set_freq_corr_ppb(0); cells_xtal_set(false, 0);
            reply("xtal: cleared; the next scan that finds a cell measures it");
        } else {
            const bool st = board_xtal_load(&ppb) == 0;
            replyf("xtal: %s, %ld ppb in use%s%s", cells_xtal_name(), (long)cells_xtal_ppb(), st ? ", stored " : ", nothing stored",
                   st ? "" : "");
            if (st) replyf("xtal: stored %ld ppb", (long)ppb);
            if (cells_xtal_state() == XTAL_NONE)
                reply("xtal: until a cell gives it, the search is wide (slow) and a crystal past ~19 ppm misses the "
                      "high bands; lock <MHz> on any cell shows its offset: xtal set <-offset_Hz * 1000 / MHz>");
        }
    }
    else if (!strcmp(a, "heap")) {
        replyf("heap: internal free %u, min %u, largest block %u; psram free %u",
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        heap_caps_print_heap_info(MALLOC_CAP_INTERNAL);
    }
    else if (!strcmp(a, "tasks")) {
        static char buf[1024];
        vTaskList(buf);
        out_text("%s", buf);
    }
    else if (!strcmp(a, "unpair")) { ble_ctl_unpair_all(); reply("unpaired; power-cycle to pair again (2 minute window)"); }
    else if (!strcmp(a, "reboot")) { drive_stop(); vTaskDelay(pdMS_TO_TICKS(200)); esp_restart(); }
    else replyf("unknown command \"%s\"; try help", a);
}

// USB serial: the console FIFO, read directly (NoModem's sdr_console owns the port).
static void console_task(void *arg) {
    (void)arg;
    char line[200];
    int n = 0;
    for (;;) {
        int c;
        bool got = false;
        while ((c = sdr_console_getc()) >= 0) {
            got = true;
            if (c == '\r' || c == '\n') { if (n) { line[n] = 0; cmd(line); n = 0; } }
            else if (n < (int)sizeof line - 1) line[n++] = (char)c;
        }
        vTaskDelay(pdMS_TO_TICKS(got ? 1 : 20));
    }
}

static void stat_task(void *arg) {
    (void)arg;
    int64_t flush_at = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        stat_line();
        if (esp_timer_get_time() - flush_at > 10000000) { sdlog_flush(); flush_at = esp_timer_get_time(); }
    }
}

void app_main(void) {
    sdr_os_init();
    esp_log_set_vprintf(sdr_console_vprintf);
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    cfg_load();
    // The scanner's task (16 KB stack) and 27 KB arena first, while the internal heap is in one piece.
    const bool task_ok = cells_start();
    if (cells_prealloc() != 0) out_text("sigil-scope: decoder arena reserve failed\n");
    board_power_up();
    bus_init();
    out_init();
    s_sd = sdlog_init();
    gps_start();
    if (cfg_ble_needed(g_cfg.log)) s_ble = ble_link_init(cmd);
    else esp_bt_mem_release(ESP_BT_MODE_BLE);   // no Bluetooth in this mode: its RAM goes to the scanner
    s_cells = cells_init();
    out_text("\n" FW " on %s (idf %s), receive only, cell towers only. Cells: %s. GPS: %s. SD: %s. Log: %s. Bluetooth: %s.\n"
             "Type help for commands, log to pick where finds go.\n",
             g_board.name, IDF_VER, s_cells ? "ready" : "start failed",
             gps_present() ? "wired" : "none", s_sd ? "mounted" : "none", LOG_MODE_INFO[g_cfg.log].name,
             s_ble ? "on" : "off");
    hello();
    if (!task_ok) { out_text("sigil-scope: no memory for the cell scanner's task\n"); s_cells = false; }
    cells_go();
    xTaskCreatePinnedToCore(console_task, "console", 6144, NULL, 3, NULL, 0);
    task_psram(stat_task, "stat", 4096, NULL, 2, NULL, 0);
    if (g_cfg.autostart) drive_start();
}
