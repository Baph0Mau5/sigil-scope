// SPDX-License-Identifier: AGPL-3.0-or-later
// Sub-GHz survey: hops g_cfg.sub_khz on the board's radio (CC1101 or SX1262, on core 0, beside
// the cell scanner on core 1), finds bursts above each channel's noise floor, decodes OOK pulse
// trains on a CC1101, and logs finds as {"t":"subghz",...} lines, the same ones the Flipper Sigil
// app sends, so Rune takes them as they are.
#pragma once
#include <stdbool.h>

bool subghz_init(void);          // false: no radio found
void subghz_start(void);         // the task (idles while the wardrive is stopped)
const char *subghz_radio(void);  // "cc1101", "sx1262", or "none"
void subghz_status(char *out, int cap);
