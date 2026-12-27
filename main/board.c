// SPDX-License-Identifier: AGPL-3.0-or-later
// Board pins. T-Deck Plus and T-Watch Ultra pins are the ones sigil-sense uses on those boards
// (rune repo, firmware/sigil-sense/boards.conf), which came from LilyGo's and Meshtastic's sources.
#include "board.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_SCOPE_BOARD_TWATCH_ULTRA
static const char *TAG = "board";
#endif

#if CONFIG_SCOPE_BOARD_TDECK_PLUS
const board_t g_board = {
    .name = "lilygo-t-deck-plus", .sclk = 40, .mosi = 41, .miso = 38,
    .sd_cs = 39, .gps_rx = 44, .gps_tx = 43, .gps_baud = 38400,
    .hold_high = { 12, 9, -1, -1 },   // the screen's CS; the SX1262's CS (not used: cell towers only)
};
#elif CONFIG_SCOPE_BOARD_TWATCH_ULTRA
const board_t g_board = {
    .name = "lilygo-t-watch-ultra", .sclk = 35, .mosi = 34, .miso = 33,
    .sd_cs = 21, .gps_rx = 44, .gps_tx = 43, .gps_baud = 38400,
    .hold_high = { 4, 36, -1, -1 },   // the NFC chip's CS; the SX1262's CS (not used: cell towers only)
};
#else
const board_t g_board = {
    .name = CONFIG_SCOPE_BOARD_LABEL,
    .sclk = CONFIG_SCOPE_SPI_SCLK, .mosi = CONFIG_SCOPE_SPI_MOSI, .miso = CONFIG_SCOPE_SPI_MISO,
    .sd_cs = CONFIG_SCOPE_SD_CS, .gps_rx = CONFIG_SCOPE_GPS_RX, .gps_tx = CONFIG_SCOPE_GPS_TX,
    .gps_baud = CONFIG_SCOPE_GPS_BAUD, .hold_high = { -1, -1, -1, -1 },
};
#endif

static void out_high(int pin) {
    if (pin < 0) return;
    gpio_config_t c = { .pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&c);
    gpio_set_level(pin, 1);
}

#if CONFIG_SCOPE_BOARD_TWATCH_ULTRA
// AXP2101 (0x34): ALDO1 SD, ALDO3 LoRa (powered only so its pins on the shared bus stay quiet), BLDO1 GPS at 3.3 V (LDO = 500 mV + 100 mV a step, low 5
// bits of 0x92..; 0x90 bit n switches ALDO1..4, BLDO1, BLDO2, CPUSLDO, DLDO1). DLDO1 powers the NFC
// chip, which shares the SPI bus: on, so its pins stay quiet. As sigil-sense's watch_board.c, from LilyGoLib.
static bool wr(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v) {
    uint8_t b[2] = { reg, v };
    return i2c_master_transmit(d, b, 2, 50) == ESP_OK;
}
static bool rd(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *v) {
    return i2c_master_transmit_receive(d, &reg, 1, v, 1, 50) == ESP_OK;
}
static void watch_rails(void) {
    i2c_master_bus_config_t bc = { .i2c_port = 0, .sda_io_num = 3, .scl_io_num = 2,
                                   .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                   .flags.enable_internal_pullup = true };
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) { ESP_LOGE(TAG, "I2C bus failed"); return; }
    i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .scl_speed_hz = 400000 };
    i2c_master_dev_handle_t axp;
    dc.device_address = 0x34; i2c_master_bus_add_device(bus, &dc, &axp);
    uint8_t v;
    if (rd(axp, 0x90, &v)) {
        const uint8_t mv33 = (3300 - 500) / 100;
        wr(axp, 0x92, mv33);        // ALDO1 SD
        wr(axp, 0x94, mv33);        // ALDO3 LoRa
        wr(axp, 0x96, mv33);        // BLDO1 GPS
        wr(axp, 0x99, mv33);        // DLDO1 NFC
        v |= 0x01 | 0x04 | 0x10 | 0x80;
        wr(axp, 0x90, v);
        ESP_LOGI(TAG, "AXP2101 rails on (0x90 = 0x%02x)", v);
    } else {
        ESP_LOGE(TAG, "AXP2101 not answering: rails left as they are");
    }
    vTaskDelay(pdMS_TO_TICKS(50));   // rails settle
}
#endif

void board_power_up(void) {
#if CONFIG_SCOPE_BOARD_TDECK_PLUS
    out_high(10);                    // peripheral power (LoRa, GPS, SD, screen)
    vTaskDelay(pdMS_TO_TICKS(50));
#elif CONFIG_SCOPE_BOARD_TWATCH_ULTRA
    watch_rails();
#endif
    for (int i = 0; i < 4; i++) out_high(g_board.hold_high[i]);
    out_high(g_board.sd_cs);
}
