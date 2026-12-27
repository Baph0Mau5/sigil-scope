// SPDX-License-Identifier: AGPL-3.0-or-later
// Settings kept in NVS, changed by commands (serial or Bluetooth).
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Where finds are logged. USB serial gets every line in every mode while a cable is plugged in.
typedef enum { LOG_BOTH, LOG_SD, LOG_BLE, LOG_USB, LOG_MODES } log_mode_t;

typedef struct {
    const char *name;     // the command word
    const char *title;
    const char *pros, *cons;
} log_mode_info_t;
extern const log_mode_info_t LOG_MODE_INFO[LOG_MODES];

#define CFG_MAX_BANDS 8

typedef struct {
    log_mode_t log;
    bool cells;                 // LTE cell scanning on
    bool autostart;             // start the wardrive at power-on
    uint8_t rmode;              // region.h: auto, one region, or an exact band list
    uint8_t region;             // the chosen region, or (auto) the last one found; 0xFF none
    uint8_t nbands;             // the exact band list (rmode bands)
    uint8_t bands[CFG_MAX_BANDS];
    uint8_t chunk_s;            // longest the scanner keeps the radio before Bluetooth gets a window
    uint8_t track_passes;       // quick passes over known carriers between full sweeps (0: always full)
    uint16_t ble_window_s;      // longest Bluetooth window after a chunk (it ends early once the queue is sent)
    uint8_t ble_share;          // 0 hold the link (slow, high latency), 1 drop it
} scope_cfg_t;

extern scope_cfg_t g_cfg;

void cfg_load(void);
void cfg_save(void);
bool log_to_sd(void);
bool log_to_ble(void);
// What the Bluetooth stack does at boot depends on this; a change of it needs a restart.
bool cfg_ble_needed(log_mode_t m);
int log_mode_from(const char *s);   // -1 if unknown
