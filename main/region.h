// SPDX-License-Identifier: AGPL-3.0-or-later
// Which LTE bands to sweep. Three modes (kept in NVS):
//   auto   (the default): until a cell says where we are, every band in reach; then the bands of the
//          region its country code (MCC, from SIB1) belongs to. Regions met this boot add up, so near
//          a border both countries' bands are swept. The last region found is kept for the next boot;
//          if a whole sweep of it hears nothing (we moved), it sweeps every band again.
//   region one preset, chosen with "region <id>" (by hand or from Rune); no switching.
//   bands  an exact list, "cells bands 2,66,30"; no switching.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { RMODE_AUTO, RMODE_REGION, RMODE_BANDS } region_mode_t;

typedef struct {
    const char *id;       // command word: "us"
    const char *name;     // "United States"
    const uint8_t *bands; // LTE FDD bands within the radio's reach that operators there use
    int nbands;
} region_t;

extern const region_t REGIONS[];
extern const int REGION_COUNT;

int region_find(const char *id);         // index, -1 if unknown
int region_of_mcc(int mcc);              // index, -1 if no preset fits
// The bands to sweep now; 0 means every band in reach.
int region_bands(uint8_t *out, int max);
// A cell's SIB1 gave this MCC (auto mode may widen or switch). Returns true when the band set changed.
bool region_note_mcc(int mcc);
// Auto: a full sweep heard no cell at all. With only the remembered region (no cell this boot), we have
// probably moved: the next sweeps take every band until a cell says where we are. True if that changed.
bool region_sweep_empty(void);
void region_forget_seen(void);           // as at boot (tests)
// One JSON line: mode, chosen or detected region, bands now, and every preset.
int region_json(char *out, int cap, bool with_list);
const char *region_mode_name(void);
const char *region_now_id(void);         // the region in use ("auto" with none yet: "all")
