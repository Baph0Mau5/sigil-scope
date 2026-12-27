// SPDX-License-Identifier: AGPL-3.0-or-later
// LTE cell wardriving with NoModem's receive-only scanner on the S3's own radio (core 1).
// Full sweeps and quick track passes over known carriers; see the notes at the top of cells.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The decoders' 27 KB work arena: first thing at boot, while the internal heap is in one piece.
int cells_prealloc(void);
bool cells_init(void);            // the radio and the scan buffers; false: start failed
bool cells_start(void);           // the task, first thing at boot; false: no memory for it
void cells_go(void);              // after cells_init(): the task starts work           // the task on core 1
void cells_abort(void);           // ends a running chunk or manual job soon
// One-off jobs from commands (run on the scanner's task, between chunks).
typedef enum { JOB_SCAN, JOB_LOCK, JOB_NR, JOB_SELFTEST, JOB_DIAG } cell_job_t;
bool cells_job(cell_job_t j, int32_t a_khz, int32_t b_khz, int arg);
void cells_status(char *out, int cap);
// A band's downlink in reach: 0 and its kHz range, -2 a TDD band (found but not read; not swept), -1 out of reach.
int cells_band_range(int band, int32_t *lo, int32_t *hi);
typedef enum { XTAL_NONE, XTAL_ESTIMATED, XTAL_MEASURED } xtal_state_t;
int32_t cells_xtal_ppb(void);
xtal_state_t cells_xtal_state(void);
const char *cells_xtal_name(void);   // "none", "estimated", "measured"
void cells_xtal_set(bool known, int32_t ppb);
