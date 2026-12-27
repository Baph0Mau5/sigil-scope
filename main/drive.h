// SPDX-License-Identifier: AGPL-3.0-or-later
// The wardrive: started and stopped by command (or at power-on with autostart). Each start opens
// new log files on the card.
#pragma once
#include <stdbool.h>

void drive_start(void);
void drive_stop(void);
bool drive_running(void);
unsigned drive_seconds(void);
