// SPDX-License-Identifier: AGPL-3.0-or-later
// Where every line goes: USB serial ("@SIGIL <json>", always), and Bluetooth (the Sigil EVT
// characteristic, Rune Link relays it to Rune) when the log mode includes it. While the cell
// scanner has the radio, Bluetooth lines wait in a queue (OUT_QUEUE lines, oldest dropped).
#pragma once
#include <stdbool.h>

#define OUT_QUEUE 64
#define OUT_LINE_MAX 600

void out_init(void);
// One JSON object (no prefix, no newline). keep: a find that must wait for Bluetooth if the link
// is busy; status lines (keep false) are only sent when they can go at once.
void out_json(const char *json, bool keep);
void out_jsonf(bool keep, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
// Plain text for the serial console (command replies, help).
void out_text(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// The cell scanner holds the radio: Bluetooth sends wait.
void out_ble_hold(bool on);
unsigned out_dropped(void);
unsigned out_queued(void);
