// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ble_link.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "ble_ctl.h"
#include "config.h"
#include "out.h"

static const char *TAG = "ble_link";
static bool s_on;
static volatile bool s_quiet;
static bool s_was_connected;

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_ctl_on_sync();
}
static void on_reset(int reason) { ESP_LOGW(TAG, "host reset (%d)", reason); }

static void host_task(void *arg) {
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool ble_link_init(ble_link_cmd_fn fn) {
    if (nimble_port_init() != ESP_OK) { ESP_LOGE(TAG, "NimBLE init failed"); return false; }
    ble_ctl_init(fn, false);          // no screen: pairs without a code, in the first 2 minutes after power-on
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_ctl_register();
    nimble_port_freertos_init(host_task);
    s_on = true;
    return true;
}

bool ble_link_on(void) { return s_on; }

void ble_link_quiet(bool on) {
    if (!s_on) return;
    if (on) {
        out_ble_hold(true);
        s_was_connected = ble_ctl_connected();
        s_quiet = true;
        bool held = false;
        if (g_cfg.ble_share == 0 && ble_ctl_connected() && ble_ctl_quiet(true, 0) == 0) {
            // Wait for the central to take the slow parameters (it may refuse).
            for (int i = 0; i < 30 && !held; i++) {
                vTaskDelay(pdMS_TO_TICKS(50));
                held = ble_ctl_conn_itvl() >= 600;
            }
        }
        if (!held) {
            ble_ctl_quiet(true, 1);
            vTaskDelay(pdMS_TO_TICKS(150));   // the disconnect goes out
        }
    } else {
        ble_ctl_quiet(false, g_cfg.ble_share);
        s_quiet = false;
        out_ble_hold(false);
    }
}

bool ble_link_connected(void) { return s_on && ble_ctl_connected(); }
bool ble_link_was_connected(void) { return s_was_connected; }

const char *ble_link_state(void) {
    if (!s_on) return "off";
    if (s_quiet) return "quiet";
    return ble_ctl_connected() ? "connected" : "advertising";
}
