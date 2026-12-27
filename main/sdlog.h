// SPDX-License-Identifier: AGPL-3.0-or-later
// The SD card log. Each wardrive start opens a new set of files in /sd/scope (the last column of the own-format
// file, up_s, is seconds since power-on: it lines rows up with another track when there is no GPS clock):
//   <n>_cells.csv   WiGLE CSV (WigleWifi-1.6) with Type LTE rows, for cells whose SIB1 gave
//                   operator, area and cell id, and a fix; uploadable to wigle.net
//   <n>_cellsall.csv every cell heard (also no SIB1, no fix), sigil-scope's own columns
#pragma once
#include <stdbool.h>
#include "sigil_proto.h"

bool sdlog_init(void);            // mounts the card; false: no card (or no slot)
bool sdlog_ready(void);
void sdlog_open_drive(void);      // new files (when the log mode includes the card)
void sdlog_close_drive(void);
void sdlog_flush(void);
int sdlog_drive(void);            // the current drive number, 0 = none open

typedef struct {
    int mcc, mnc, mnc_digits;     // mcc 0: no SIB1
    unsigned tac, ci;
    int earfcn, band, pci, prb;
    float mhz, sig_db, snr_db;
    bool tdd;
} sd_cell_t;
void sdlog_cell(const sd_cell_t *c, const sigil_gps_t *g);
void sdlog_status(char *out, int cap);   // JSON fields for the status line
