// SPDX-License-Identifier: AGPL-3.0-or-later
#include "out.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tasks.h"

#include "ble_ctl.h"
#include "config.h"
#include "sdr_os.h"

static char (*s_q)[OUT_LINE_MAX];
static unsigned s_head, s_count, s_dropped;
static SemaphoreHandle_t s_mtx;
static volatile bool s_hold;
static TaskHandle_t s_task;

static bool ble_ready(void) { return log_to_ble() && !s_hold && ble_ctl_connected(); }

// The only task that calls ble_ctl_send (it has one static buffer).
static void out_task(void *arg) {
    (void)arg;
    char line[OUT_LINE_MAX];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(250));
        while (ble_ready()) {
            bool have = false;
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            if (s_count) {
                memcpy(line, s_q[s_head], OUT_LINE_MAX);
                s_head = (s_head + 1) % OUT_QUEUE; s_count--; have = true;
            }
            xSemaphoreGive(s_mtx);
            if (!have) break;
            ble_ctl_send(line, (int)strlen(line));
            vTaskDelay(pdMS_TO_TICKS(8));      // a few notifications per connection event
        }
    }
}

void out_init(void) {
    s_mtx = xSemaphoreCreateMutex();
    s_q = heap_caps_malloc(OUT_QUEUE * OUT_LINE_MAX, MALLOC_CAP_SPIRAM);
    if (!s_q) s_q = heap_caps_malloc(OUT_QUEUE * OUT_LINE_MAX, MALLOC_CAP_INTERNAL);
    task_psram(out_task, "out", 4096, NULL, 4, &s_task, 0);
}

// A line cut short (no host read the USB port for half a second: sdr_console drops the rest) would run into the
// next one; after a cut, the next line starts on a fresh one.
static volatile bool s_cut;
static void console_line(const char *json) {
    const size_t n = strlen(json);
    char *b = malloc(n + 10);
    if (!b) { sdr_console_printf("@SIGIL %s\n", json); return; }
    int o = 0;
    if (s_cut) b[o++] = '\n';
    memcpy(b + o, "@SIGIL ", 7); o += 7;
    memcpy(b + o, json, n); o += (int)n;
    b[o++] = '\n';
    s_cut = sdr_console_write(b, (size_t)o) != 0;
    free(b);
}

void out_json(const char *json, bool keep) {
    console_line(json);
    if (!log_to_ble() || !s_q) return;
    if (!keep && !ble_ready()) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_count == OUT_QUEUE) { s_head = (s_head + 1) % OUT_QUEUE; s_count--; s_dropped++; }
    snprintf(s_q[(s_head + s_count) % OUT_QUEUE], OUT_LINE_MAX, "%s", json);
    s_count++;
    xSemaphoreGive(s_mtx);
    xTaskNotifyGive(s_task);
}

void out_jsonf(bool keep, const char *fmt, ...) {
    char b[OUT_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    out_json(b, keep);
}

void out_text(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    sdr_console_vprintf(fmt, ap);
    va_end(ap);
}

void out_ble_hold(bool on) {
    s_hold = on;
    if (!on && s_task) xTaskNotifyGive(s_task);
}
unsigned out_dropped(void) { return s_dropped; }
unsigned out_queued(void) { return s_count; }
