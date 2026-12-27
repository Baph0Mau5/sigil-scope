// SPDX-License-Identifier: AGPL-3.0-or-later
// The board: pins, and the power rails some boards must switch on first. sigil-scope scans cell towers only:
// a board's other radios (a T-Deck's or T-Watch's SX1262) are kept quiet, never used.
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"

typedef struct {
    const char *name;
    int sclk, mosi, miso;          // the SPI bus of the SD card
    int sd_cs;                     // -1: no SD card
    int gps_rx, gps_tx, gps_baud;  // gps_rx -1: no GPS
    int hold_high[4];              // other chip selects on that bus (screen, LoRa, NFC), held high (-1 = none)
} board_t;

extern const board_t g_board;

// Switches on what the board needs (peripheral power, PMIC rails). Before anything else touches the SPI bus
// or the GPS.
void board_power_up(void);
