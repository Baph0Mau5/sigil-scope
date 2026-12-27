// SPDX-License-Identifier: AGPL-3.0-or-later
// The board's GPS (NMEA on a UART). Sets the clock from the first fix with a date.
#pragma once
#include <stdbool.h>
#include "sigil_proto.h"

void gps_start(void);
bool gps_present(void);          // a GPS is wired (it may still be silent)
bool gps_talking(void);          // well-formed NMEA seen in the last few seconds
// A copy of the latest fix; returns g->valid.
bool gps_get(sigil_gps_t *g);
bool gps_time_set(void);         // the clock came from the GPS
