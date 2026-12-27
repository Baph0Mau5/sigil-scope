// SPDX-License-Identifier: AGPL-3.0-or-later
#include "gps.h"

#include <string.h>
#include <sys/time.h>

#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tasks.h"

#include "board.h"
#include "nmea.h"

#define GPS_UART UART_NUM_1
#define FIX_STALE_US (5LL * 1000000)

static nmea_t s_nmea;
static sigil_gps_t s_fix;
static int64_t s_fix_at, s_talk_at;
static unsigned s_lines_seen;
static bool s_time_set;
static SemaphoreHandle_t s_mtx;

static bool on_fix(const sigil_gps_t *g, void *ctx) {
    (void)ctx;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_fix = *g;
    s_fix_at = esp_timer_get_time();
    xSemaphoreGive(s_mtx);
    if (!s_time_set && g->year) {
        int64_t t = nmea_epoch(g);
        if (t > 1700000000) {
            struct timeval tv = { .tv_sec = (time_t)t };
            settimeofday(&tv, NULL);
            s_time_set = true;
        }
    }
    return true;
}

static void gps_task(void *arg) {
    (void)arg;
    char buf[128];
    for (;;) {
        int n = uart_read_bytes(GPS_UART, buf, sizeof buf, pdMS_TO_TICKS(200));
        if (n > 0) nmea_feed(&s_nmea, buf, (unsigned)n, on_fix, NULL);
        if (s_nmea.lines != s_lines_seen) { s_lines_seen = s_nmea.lines; s_talk_at = esp_timer_get_time(); }
    }
}

void gps_start(void) {
    s_mtx = xSemaphoreCreateMutex();
    nmea_init(&s_nmea);
    if (g_board.gps_rx < 0) return;
    uart_config_t c = { .baud_rate = g_board.gps_baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                        .source_clk = UART_SCLK_DEFAULT };
    if (uart_driver_install(GPS_UART, 1024, 0, 0, NULL, 0) != ESP_OK) return;
    uart_param_config(GPS_UART, &c);
    uart_set_pin(GPS_UART, g_board.gps_tx, g_board.gps_rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    task_psram(gps_task, "gps", 4096, NULL, 3, NULL, 0);
}

bool gps_present(void) { return g_board.gps_rx >= 0; }
bool gps_talking(void) { return s_talk_at && esp_timer_get_time() - s_talk_at < FIX_STALE_US; }
bool gps_time_set(void) { return s_time_set; }

bool gps_get(sigil_gps_t *g) {
    if (!s_mtx) { memset(g, 0, sizeof *g); return false; }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    *g = s_fix;
    bool fresh = s_fix_at && esp_timer_get_time() - s_fix_at < FIX_STALE_US;
    xSemaphoreGive(s_mtx);
    if (!fresh) g->valid = false;
    return g->valid;
}
