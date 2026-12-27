// SPDX-License-Identifier: AGPL-3.0-or-later
#include "config.h"

#include <string.h>
#include "nvs.h"
#include "sdkconfig.h"

const log_mode_info_t LOG_MODE_INFO[LOG_MODES] = {
    [LOG_BOTH] = { "both", "SD card + Bluetooth (Rune Link)",
        "nothing is lost when Rune is out of range or closed; Rune shows cells live on its map; "
        "the card keeps a WiGLE CSV of the cells",
        "needs a card; Bluetooth pauses during each cell-scan chunk (finds wait in a queue); "
        "uses the most RAM and power; a cell sweep takes a little longer" },
    [LOG_SD] = { "sd", "SD card only",
        "fastest cell scanning (Bluetooth is never started, so the radio and RAM are the scanner's); "
        "lowest power; works with no computer or phone at all",
        "no live view; copy the files off the card afterwards; positions only from the board's own GPS; "
        "a card that fills up or is pulled stops the log" },
    [LOG_BLE] = { "ble", "Bluetooth (Rune Link) only",
        "no card needed; Rune shows cells live and writes its own cell CSV (Documents/Rune/cells)",
        "anything found while Rune is out of range or closed is lost once the queue (64 lines) is full; "
        "Bluetooth pauses during each cell-scan chunk; Rune does not save cell lines to a file yet" },
    [LOG_USB] = { "usb", "USB serial only",
        "simplest: no pairing, no card; full scan speed; any terminal or Rune over USB reads the lines",
        "the board is tied to a computer by its cable; the computer does all the logging" },
};

scope_cfg_t g_cfg;

static void defaults(void) {
    memset(&g_cfg, 0, sizeof g_cfg);
#if CONFIG_SCOPE_LOG_DEFAULT_SD
    g_cfg.log = LOG_SD;
#elif CONFIG_SCOPE_LOG_DEFAULT_BLE
    g_cfg.log = LOG_BLE;
#elif CONFIG_SCOPE_LOG_DEFAULT_USB
    g_cfg.log = LOG_USB;
#else
    g_cfg.log = LOG_BOTH;
#endif
    g_cfg.cells = true;
    g_cfg.rmode = 0;            // auto
    g_cfg.region = 0xFF;
    g_cfg.autostart = false;
    g_cfg.chunk_s = 8;
    g_cfg.track_passes = 10;
    g_cfg.ble_window_s = 6;
    g_cfg.ble_share = 0;
}

// Each setting is its own NVS key (namespace "scope"), so a firmware that adds or drops a setting keeps the rest.
// (Up to 0.2.0 they were one blob, which a layout change wiped: 0.2.0's blob, version 4, is read once, saved as keys,
// and erased.)
#define BLOB_V4 4
typedef struct { uint8_t ver; scope_cfg_t c; } blob_v4_t;   // scope_cfg_t is still 0.2.0's layout

static void u8(nvs_handle_t h, const char *k, uint8_t *v) { uint8_t x; if (nvs_get_u8(h, k, &x) == ESP_OK) *v = x; }
static void u16(nvs_handle_t h, const char *k, uint16_t *v) { uint16_t x; if (nvs_get_u16(h, k, &x) == ESP_OK) *v = x; }
static void boolean(nvs_handle_t h, const char *k, bool *v) { uint8_t x; if (nvs_get_u8(h, k, &x) == ESP_OK) *v = x != 0; }

void cfg_load(void) {
    defaults();
    nvs_handle_t h;
    if (nvs_open("scope", NVS_READWRITE, &h) != ESP_OK) return;
    blob_v4_t b;
    size_t n = sizeof b;
    if (nvs_get_blob(h, "cfg", &b, &n) == ESP_OK) {
        const bool ok = n == sizeof b && b.ver == BLOB_V4 && b.c.log < LOG_MODES;
        nvs_erase_key(h, "cfg");
        nvs_commit(h);
        nvs_close(h);
        if (ok) { g_cfg = b.c; cfg_save(); }
        return;
    }
    uint8_t log = (uint8_t)g_cfg.log;
    u8(h, "log", &log); if (log < LOG_MODES) g_cfg.log = (log_mode_t)log;
    boolean(h, "cells", &g_cfg.cells);
    boolean(h, "autostart", &g_cfg.autostart);
    u8(h, "rmode", &g_cfg.rmode);
    u8(h, "region", &g_cfg.region);
    size_t bn = sizeof g_cfg.bands;
    if (nvs_get_blob(h, "bands", g_cfg.bands, &bn) == ESP_OK && bn <= sizeof g_cfg.bands) g_cfg.nbands = (uint8_t)bn;
    u8(h, "chunk_s", &g_cfg.chunk_s);
    u8(h, "track", &g_cfg.track_passes);
    u16(h, "ble_win", &g_cfg.ble_window_s);
    u8(h, "ble_share", &g_cfg.ble_share);
    nvs_close(h);
}

void cfg_save(void) {
    nvs_handle_t h;
    if (nvs_open("scope", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "log", (uint8_t)g_cfg.log);
    nvs_set_u8(h, "cells", g_cfg.cells);
    nvs_set_u8(h, "autostart", g_cfg.autostart);
    nvs_set_u8(h, "rmode", g_cfg.rmode);
    nvs_set_u8(h, "region", g_cfg.region);
    if (g_cfg.nbands) nvs_set_blob(h, "bands", g_cfg.bands, g_cfg.nbands); else nvs_erase_key(h, "bands");
    nvs_set_u8(h, "chunk_s", g_cfg.chunk_s);
    nvs_set_u8(h, "track", g_cfg.track_passes);
    nvs_set_u16(h, "ble_win", g_cfg.ble_window_s);
    nvs_set_u8(h, "ble_share", g_cfg.ble_share);
    nvs_commit(h);
    nvs_close(h);
}

bool log_to_sd(void) { return g_cfg.log == LOG_BOTH || g_cfg.log == LOG_SD; }
bool log_to_ble(void) { return g_cfg.log == LOG_BOTH || g_cfg.log == LOG_BLE; }
bool cfg_ble_needed(log_mode_t m) { return m == LOG_BOTH || m == LOG_BLE; }

int log_mode_from(const char *s) {
    for (int i = 0; i < LOG_MODES; i++) if (!strcmp(s, LOG_MODE_INFO[i].name)) return i;
    return -1;
}
