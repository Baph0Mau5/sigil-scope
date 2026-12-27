// SPDX-License-Identifier: AGPL-3.0-or-later
#include "drive.h"

#include "esp_timer.h"

#include "cells.h"
#include "out.h"
#include "sdlog.h"

static volatile bool s_run;
static int64_t s_started;

void drive_start(void) {
    if (s_run) return;
    sdlog_open_drive();
    s_started = esp_timer_get_time();
    s_run = true;
    out_jsonf(true, "{\"t\":\"drive\",\"run\":true,\"drive\":%d}", sdlog_drive());
}

void drive_stop(void) {
    if (!s_run) return;
    s_run = false;
    cells_abort();
    sdlog_flush();
    sdlog_close_drive();
    out_json("{\"t\":\"drive\",\"run\":false}", true);
}

bool drive_running(void) { return s_run; }
unsigned drive_seconds(void) { return s_run ? (unsigned)((esp_timer_get_time() - s_started) / 1000000) : 0; }
