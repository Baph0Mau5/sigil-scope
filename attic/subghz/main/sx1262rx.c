// SPDX-License-Identifier: AGPL-3.0-or-later
// Semtech SX1262 as a power meter: GFSK receive at the widest bandwidth (467 kHz), the
// instantaneous RSSI read while it listens. The SX1262 has no OOK demodulator, so it finds activity
// but decodes nothing. Commands from the SX1261/2 datasheet (DS.SX1261-2). Receive only: no SetTx,
// no payload writes.
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "bus.h"
#include "subradio.h"

static const char *TAG = "sx1262";
static spi_device_handle_t s_dev;

static void busy_wait(void) {
    for (int i = 0; i < 2000 && gpio_get_level(g_board.sx_busy); i++) esp_rom_delay_us(10);
}
// Static, word-aligned buffers: the calling task's stack is in PSRAM (main/tasks.c), and SPI DMA wants internal RAM.
static spi_transaction_t s_t;
static uint8_t s_tx[16] __attribute__((aligned(4))), s_rx[16] __attribute__((aligned(4)));
static bool cmd(const uint8_t *tx, uint8_t *rx, int n) {
    if (n > (int)sizeof s_tx) return false;
    busy_wait();
    memcpy(s_tx, tx, n);
    s_t = (spi_transaction_t){ .length = n * 8, .tx_buffer = s_tx, .rx_buffer = rx ? s_rx : NULL };
    const bool ok = spi_device_polling_transmit(s_dev, &s_t) == ESP_OK;
    if (ok && rx) memcpy(rx, s_rx, n);
    return ok;
}
#define CMD(...) do { const uint8_t _b[] = { __VA_ARGS__ }; cmd(_b, NULL, sizeof _b); } while (0)

static bool sx_init(void) {
    if (!bus_ready() || g_board.sx_busy < 0) return false;
    gpio_config_t in = { .pin_bit_mask = 1ULL << g_board.sx_busy, .mode = GPIO_MODE_INPUT };
    gpio_config(&in);
    if (g_board.sx_rst >= 0) {
        gpio_config_t o = { .pin_bit_mask = 1ULL << g_board.sx_rst, .mode = GPIO_MODE_OUTPUT };
        gpio_config(&o);
        gpio_set_level(g_board.sx_rst, 0);
        vTaskDelay(pdMS_TO_TICKS(2));
        gpio_set_level(g_board.sx_rst, 1);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    spi_device_interface_config_t d = { .clock_speed_hz = 8000000, .mode = 0, .spics_io_num = g_board.radio_cs,
                                        .queue_size = 1 };
    if (spi_bus_add_device(BUS_HOST, &d, &s_dev) != ESP_OK) return false;
    CMD(0x80, 0x00);                                  // SetStandby(STDBY_RC)
    uint8_t tx[3] = { 0xC0, 0, 0 }, rx[3] = { 0 };    // GetStatus
    cmd(tx, rx, 2);
    if (((rx[1] >> 4) & 0x7) != 0x2) { ESP_LOGE(TAG, "no SX1262 (status 0x%02x)", rx[1]); return false; }   // chip mode STBY_RC
    if (g_board.sx_tcxo_mv) {
        static const int mv[] = { 1600, 1700, 1800, 2200, 2400, 2700, 3000, 3300 };
        uint8_t code = 0;
        for (int i = 0; i < 8; i++) if (mv[i] <= g_board.sx_tcxo_mv) code = (uint8_t)i;
        CMD(0x97, code, 0x00, 0x01, 0x40);            // SetDio3AsTcxoCtrl, 5 ms
    }
    CMD(0x89, 0x7F);                                  // Calibrate everything
    vTaskDelay(pdMS_TO_TICKS(5));
    CMD(0x96, 0x01);                                  // SetRegulatorMode(DC-DC)
    CMD(0x9D, 0x01);                                  // SetDio2AsRfSwitchCtrl
    CMD(0x8A, 0x00);                                  // SetPacketType(GFSK)
    // SetModulationParams: 50 kb/s, no shaping, RX bandwidth 467 kHz, deviation 25 kHz
    CMD(0x8B, 0x00, 0x50, 0x00, 0x00, 0x09, 0x00, 0x66, 0x66);
    CMD(0x8C, 0x00, 0x20, 0x04, 0x00, 0x00, 0x01, 0xFF, 0x01, 0x00);   // SetPacketParams (unused)
    CMD(0x0D, 0x08, 0xAC, 0x96);                      // RX boosted gain
    ESP_LOGI(TAG, "SX1262 ready");
    return true;
}

static bool sx_tune(uint32_t khz) {
    if (khz < 150000 || khz > 960000) return false;
    CMD(0x80, 0x00);
    uint8_t f1 = (uint8_t)((khz - 10000) / 4000), f2 = (uint8_t)((khz + 10000 + 3999) / 4000);
    CMD(0x98, f1, f2);                                // CalibrateImage around the frequency
    uint32_t f = (uint32_t)(((uint64_t)khz * 1000ULL << 25) / 32000000ULL);
    CMD(0x86, (uint8_t)(f >> 24), (uint8_t)(f >> 16), (uint8_t)(f >> 8), (uint8_t)f);
    CMD(0x82, 0xFF, 0xFF, 0xFF);                      // SetRx, continuous
    return true;
}

static int sx_rssi(void) {
    uint8_t tx[3] = { 0x15, 0, 0 }, rx[3] = { 0 };    // GetRssiInst
    cmd(tx, rx, 3);
    return -(int)rx[2] / 2;
}

const subradio_t SX1262_RADIO = {
    .name = "sx1262", .mod = "RSSI", .init = sx_init, .tune = sx_tune, .rssi = sx_rssi, .data_pin = -1,
    .lo_khz = { 150000, 0, 0 }, .hi_khz = { 960000, 0, 0 },
};
