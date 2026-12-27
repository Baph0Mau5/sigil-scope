// SPDX-License-Identifier: AGPL-3.0-or-later
#include "subghz.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tasks.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"

#include "board.h"
#include "config.h"
#include "drive.h"
#include "gps.h"
#include "idhash.h"
#include "out.h"
#include "pulses.h"
#include "sdlog.h"
#include "sigil_proto.h"
#include "subradio.h"

static const char *TAG = "subghz";

static const subradio_t *s_radio;
static int s_pin = -1;                 // CC1101 GDO0

// ---- pulse capture (CC1101): a GPIO interrupt on every edge, timestamps in microseconds ----
// The interrupt writes 2 bytes an edge (level in bit 15, microseconds capped at 32767) to internal
// RAM; the decoder works on a pulse_t copy in PSRAM.
#define EDGES_MAX 1536
static uint16_t *s_edges;
static pulse_t *s_pulses;
static volatile int s_nedges;
static volatile int64_t s_last_edge;
static volatile bool s_capturing;

static void IRAM_ATTR edge_isr(void *arg) {
    (void)arg;
    int64_t now = esp_timer_get_time();
    int lvl = gpio_ll_get_level(&GPIO, s_pin);
    if (s_capturing && s_nedges < EDGES_MAX) {
        int64_t d = now - s_last_edge;
        s_edges[s_nedges++] = (uint16_t)((lvl ? 0 : 0x8000) | (d > 0x7FFF ? 0x7FFF : d));   // the pulse that ended had the other level
    }
    s_last_edge = now;
}

static void capture(bool on) {
    if (s_pin < 0) return;
    if (on) {
        s_nedges = 0;
        s_last_edge = esp_timer_get_time();
        s_capturing = true;
        gpio_intr_enable(s_pin);
    } else {
        gpio_intr_disable(s_pin);
        s_capturing = false;
    }
}

// ---- finds ----
typedef struct { uint32_t h, khz; int64_t at; } seen_t;
#define SEEN_MAX 64
#define REPEAT_US (60LL * 1000000)         // the same find on the same channel: logged once a minute
#define ACTIVITY_US (20LL * 1000000)       // unexplained activity: once per channel per 20 s
static seen_t s_seen[SEEN_MAX];
static int64_t s_activity_at[CFG_MAX_SUBF];
static float s_floor[CFG_MAX_SUBF];
static unsigned s_finds, s_logged, s_nofix, s_counts_remote, s_counts_other, s_counts_act;
static uint32_t s_cur_khz;
static int s_cur_rssi = -130;

static bool seen_recently(uint32_t h, uint32_t khz) {
    int64_t now = esp_timer_get_time();
    int old = 0;
    for (int i = 0; i < SEEN_MAX; i++) {
        if (s_seen[i].h == h && s_seen[i].khz == khz && now - s_seen[i].at < REPEAT_US) return true;
        if (s_seen[i].at < s_seen[old].at) old = i;
    }
    s_seen[old] = (seen_t){ h, khz, now };
    return false;
}

static void emit(const char *kind, const char *proto, const char *id, uint32_t khz, int rssi, const char *info) {
    sigil_gps_t g;
    gps_get(&g);
    s_finds++;
    if (!g.valid) s_nofix++;
    float mhz = khz / 1000.0f;
    char pos[96] = "";
    if (g.valid) snprintf(pos, sizeof pos, ",\"lat\":%.6f,\"lon\":%.6f,\"alt\":%.1f", g.lat, g.lon, g.alt);
    out_jsonf(true, "{\"t\":\"subghz\",\"kind\":\"%s\",\"proto\":\"%s\",\"id\":\"%s\",\"mhz\":%.3f,\"mod\":\"%s\","
                    "\"rssi\":%d%s,\"info\":\"%s\",\"radio\":\"%s\",\"up\":%lu}",
              kind, proto, id, (double)mhz, s_radio->mod, rssi, pos, info, s_radio->name, (unsigned long)(esp_timer_get_time() / 1000000));
    if (log_to_sd()) { sdlog_sub(kind, proto, id, mhz, s_radio->mod, rssi, info, &g); s_logged++; }
}

// A finished capture: decode it, or count it as activity.
static bool process(uint32_t khz, int peak) {
    const int m = s_nedges;
    for (int i = 0; i < m; i++) { s_pulses[i].us = s_edges[i] & 0x7FFF; s_pulses[i].level = (uint8_t)(s_edges[i] >> 15); }
    int n = pulses_clean(s_pulses, m, 60);
    pulse_find_t f;
    if (!pulses_decode(s_pulses, n, &f)) return false;
    uint8_t key[PULSE_MAX_BITS / 8 + 2];
    memcpy(key, f.bits, sizeof f.bits);
    key[sizeof f.bits] = (uint8_t)f.nbits;
    key[sizeof f.bits + 1] = (uint8_t)f.proto[0];
    uint32_t h = idhash(key, sizeof key);
    if (seen_recently(h, khz)) return true;
    char id[12], info[48];
    snprintf(id, sizeof id, "h%08lX", (unsigned long)h);
    snprintf(info, sizeof info, "%d bit, te %d us, x%d", f.nbits, f.te_us, f.repeats);
    if (!strcmp(f.kind, "remote")) s_counts_remote++; else s_counts_other++;
    emit(f.kind, f.proto, id, khz, peak, info);
    return true;
}

static void hop_task(void *arg) {
    (void)arg;
    int64_t stat_at = 0;
    for (;;) {
        if (!drive_running() || !g_cfg.sub || !g_cfg.nsub) { capture(false); vTaskDelay(pdMS_TO_TICKS(200)); continue; }
        for (int c = 0; c < g_cfg.nsub && drive_running(); c++) {
            uint32_t khz = g_cfg.sub_khz[c];
            if (!s_radio->tune(khz)) continue;
            s_cur_khz = khz;
            vTaskDelay(pdMS_TO_TICKS(2));                    // AGC settles
            int64_t end = esp_timer_get_time() + (int64_t)g_cfg.sub_dwell_ms * 1000;
            int peak = -200, low = 0, decoded = 0;
            int64_t quiet_at = 0, cap_start = 0;
            float thr = s_floor[c] ? s_floor[c] + g_cfg.sub_thr_db : -80;
            while (esp_timer_get_time() < end) {
                int r = s_radio->rssi();
                int64_t now = esp_timer_get_time();
                if (r > peak) peak = r;
                if (!low || r < low) low = r;
                bool loud = r > thr;
                if (s_pin >= 0) {
                    if (loud && !s_capturing) { capture(true); cap_start = now; quiet_at = 0; }
                    if (s_capturing) {
                        if (!loud && !quiet_at) quiet_at = now;
                        if (loud) quiet_at = 0;
                        // The burst ended (30 ms quiet), the buffer is full, or it ran 1.5 s.
                        if ((quiet_at && now - quiet_at > 30000) || s_nedges >= EDGES_MAX || now - cap_start > 1500000) {
                            capture(false);
                            decoded += process(khz, peak);
                        }
                    }
                    if (s_capturing && end - now < 50000) end += 50000;   // don't hop away mid-burst
                }
                vTaskDelay(1);
            }
            if (s_capturing) { capture(false); decoded += process(khz, peak); }
            // The noise floor follows each dwell's quietest reading, slowly (a burst can't drag it up).
            if (low) s_floor[c] = s_floor[c] ? (low < s_floor[c] ? low : 0.9f * s_floor[c] + 0.1f * low) : (float)low;
            s_cur_rssi = peak;
            int64_t now = esp_timer_get_time();
            if (!decoded && peak > thr && s_floor[c] && now - s_activity_at[c] > ACTIVITY_US) {
                s_activity_at[c] = now;
                s_counts_act++;
                char info[40];
                snprintf(info, sizeof info, "%.0f dB over the floor", peak - s_floor[c]);
                emit("activity", s_pin >= 0 ? "OOK" : "Signal", "", khz, peak, info);
            }
            if (now - stat_at > 5000000) {
                stat_at = now;
                char st[200];
                subghz_status(st, sizeof st);
                out_json(st, false);
            }
        }
    }
}

bool subghz_init(void) {
    if (g_board.radio == RADIO_CC1101) s_radio = &CC1101_RADIO;
    else if (g_board.radio == RADIO_SX1262) s_radio = &SX1262_RADIO;
    if (!s_radio || !s_radio->init()) { s_radio = NULL; return false; }
    if (g_board.radio == RADIO_CC1101 && g_board.cc_gdo0 >= 0) {
        s_edges = heap_caps_malloc(EDGES_MAX * sizeof *s_edges, MALLOC_CAP_INTERNAL);
        s_pulses = heap_caps_malloc(EDGES_MAX * sizeof *s_pulses, MALLOC_CAP_SPIRAM);
        if (!s_pulses) s_pulses = heap_caps_malloc(EDGES_MAX * sizeof *s_pulses, MALLOC_CAP_INTERNAL);
        if (s_edges && s_pulses) {
            s_pin = g_board.cc_gdo0;
            gpio_config_t c = { .pin_bit_mask = 1ULL << s_pin, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_ANYEDGE };
            gpio_config(&c);
            gpio_install_isr_service(ESP_INTR_FLAG_IRAM);   // from core 0: the interrupt stays off the scanner's core
            gpio_isr_handler_add(s_pin, edge_isr, NULL);
            gpio_intr_disable(s_pin);
        }
    }
    ESP_LOGI(TAG, "%s ready%s", s_radio->name, s_pin >= 0 ? ", OOK decoding on" : ", power only");
    return true;
}

void subghz_start(void) {
    if (s_radio) task_psram(hop_task, "subghz", 6144, NULL, 5, NULL, 0);
}

const char *subghz_radio(void) { return s_radio ? s_radio->name : "none"; }

void subghz_status(char *out, int cap) {
    snprintf(out, cap, "{\"t\":\"subghzstat\",\"run\":%s,\"radio\":\"%s\",\"band\":0,\"mhz\":%.3f,\"mod\":\"%s\","
                       "\"rssi\":%d,\"finds\":%u,\"logged\":%u,\"nofix\":%u,\"remote\":%u,\"other\":%u,\"activity\":%u}",
             drive_running() && g_cfg.sub ? "true" : "false", subghz_radio(), s_cur_khz / 1000.0,
             s_radio ? s_radio->mod : "", s_cur_rssi, s_finds, s_logged, s_nofix, s_counts_remote, s_counts_other,
             s_counts_act);
}
