// SPDX-License-Identifier: AGPL-3.0-or-later
// Bluetooth to Rune (through Rune Link, or Rune's own Bluetooth): the Sigil service from
// sigil-sense (ble_ctl.c). Started at boot only when the log mode includes Bluetooth.
//
// The S3 has one radio. The cell scanner drives it directly (NoModem's esp_sdr), so Bluetooth must
// be silent while a cell-scan chunk runs. ble_link_quiet(true) before a chunk, (false) after it:
//   hold (default): the link stays up; the board asks for a 1 s connection interval with a
//                   peripheral latency of 14, so the controller may skip up to 15 s of events;
//   drop:           the link is closed and advertising stops; Rune Link dials the board again
//                   when it advertises after the chunk.
// Either way, lines made meanwhile wait in out.c's queue and go out after the chunk.
#pragma once
#include <stdbool.h>

typedef void (*ble_link_cmd_fn)(char *line);
bool ble_link_init(ble_link_cmd_fn fn);
bool ble_link_on(void);
void ble_link_quiet(bool on);
const char *ble_link_state(void);
bool ble_link_connected(void);
bool ble_link_was_connected(void);   // a central was connected when the last quiet began   // "off", "advertising", "connected", "quiet"
