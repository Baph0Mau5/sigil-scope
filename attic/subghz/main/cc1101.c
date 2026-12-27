// SPDX-License-Identifier: AGPL-3.0-or-later
// TI CC1101 as an OOK/ASK receiver: asynchronous serial mode, the demodulated data on GDO0.
// Register values from the CC1101 datasheet (SWRS061) for a 650 kHz receive bandwidth with OOK.
// Receive only: the driver never sends STX/SFSTXON and never writes the PA table.
#include <string.h>

#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "board.h"
#include "bus.h"
#include "subradio.h"

static const char *TAG = "cc1101";
static spi_device_handle_t s_dev;

enum { IOCFG2 = 0x00, IOCFG0 = 0x02, FIFOTHR = 0x03, PKTCTRL1 = 0x07, PKTCTRL0 = 0x08, FSCTRL1 = 0x0B,
       FSCTRL0 = 0x0C, FREQ2 = 0x0D, FREQ1 = 0x0E, FREQ0 = 0x0F, MDMCFG4 = 0x10, MDMCFG3 = 0x11, MDMCFG2 = 0x12,
       MDMCFG1 = 0x13, MDMCFG0 = 0x14, DEVIATN = 0x15, MCSM2 = 0x16, MCSM1 = 0x17, MCSM0 = 0x18, FOCCFG = 0x19,
       BSCFG = 0x1A, AGCCTRL2 = 0x1B, AGCCTRL1 = 0x1C, AGCCTRL0 = 0x1D, WORCTRL = 0x20, FREND1 = 0x21,
       FREND0 = 0x22, FSCAL3 = 0x23, FSCAL2 = 0x24, FSCAL1 = 0x25, FSCAL0 = 0x26, TEST2 = 0x2C, TEST1 = 0x2D,
       TEST0 = 0x2E,
       SRES = 0x30, SRX = 0x34, SIDLE = 0x36, SFRX = 0x3A,
       PARTNUM = 0x30, VERSION = 0x31, RSSI = 0x34, MARCSTATE = 0x35 };

// Transactions are static: the calling task's stack is in PSRAM (main/tasks.c), and SPI DMA wants internal RAM.
// One task drives the radio.
static spi_transaction_t s_t;
static uint8_t xfer(uint8_t a, uint8_t v) {
    s_t = (spi_transaction_t){ .length = 16, .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA, .tx_data = { a, v } };
    if (spi_device_polling_transmit(s_dev, &s_t) != ESP_OK) return 0xFF;
    return s_t.rx_data[1];
}
static void wr(uint8_t r, uint8_t v) { xfer(r, v); }
static uint8_t rd_status(uint8_t r) { return xfer(r | 0xC0, 0); }   // status registers need the burst bit
static void strobe(uint8_t s) {
    s_t = (spi_transaction_t){ .length = 8, .flags = SPI_TRANS_USE_TXDATA, .tx_data = { s } };
    spi_device_polling_transmit(s_dev, &s_t);
}

static const uint8_t REGS[][2] = {
    { IOCFG2, 0x2E },     // GDO2 hi-Z
    { IOCFG0, 0x0D },     // GDO0: serial data out (asynchronous)
    { FIFOTHR, 0x07 },
    { PKTCTRL1, 0x00 },
    { PKTCTRL0, 0x32 },   // asynchronous serial mode, infinite length
    { FSCTRL1, 0x06 }, { FSCTRL0, 0x00 },
    { MDMCFG4, 0x17 },    // channel bandwidth 650 kHz
    { MDMCFG3, 0x32 },
    { MDMCFG2, 0x30 },    // ASK/OOK, no sync word
    { MDMCFG1, 0x00 }, { MDMCFG0, 0x00 },
    { DEVIATN, 0x47 },
    { MCSM2, 0x07 }, { MCSM1, 0x30 },
    { MCSM0, 0x18 },      // calibrate on IDLE -> RX
    { FOCCFG, 0x18 }, { BSCFG, 0x6C },
    { AGCCTRL2, 0x07 }, { AGCCTRL1, 0x00 }, { AGCCTRL0, 0x91 },
    { WORCTRL, 0xFB }, { FREND1, 0xB6 }, { FREND0, 0x11 },
    { FSCAL3, 0xE9 }, { FSCAL2, 0x2A }, { FSCAL1, 0x00 }, { FSCAL0, 0x1F },
    { TEST2, 0x81 }, { TEST1, 0x35 }, { TEST0, 0x09 },
};

static bool cc_init(void) {
    if (!bus_ready()) return false;
    spi_device_interface_config_t d = { .clock_speed_hz = 4000000, .mode = 0, .spics_io_num = g_board.radio_cs,
                                        .queue_size = 1 };
    if (spi_bus_add_device(BUS_HOST, &d, &s_dev) != ESP_OK) return false;
    strobe(SRES);
    esp_rom_delay_us(1000);
    uint8_t part = rd_status(PARTNUM), ver = rd_status(VERSION);
    if (part != 0x00 || (ver != 0x14 && ver != 0x04 && ver != 0x03)) {
        ESP_LOGE(TAG, "no CC1101 (partnum 0x%02x version 0x%02x)", part, ver);
        return false;
    }
    for (size_t i = 0; i < sizeof REGS / sizeof REGS[0]; i++) wr(REGS[i][0], REGS[i][1]);
    ESP_LOGI(TAG, "CC1101 version 0x%02x", ver);
    return true;
}

static bool in_range(uint32_t khz) {
    return (khz >= 300000 && khz <= 348000) || (khz >= 387000 && khz <= 464000) || (khz >= 779000 && khz <= 928000);
}

static bool cc_tune(uint32_t khz) {
    if (!in_range(khz)) return false;
    strobe(SIDLE);
    for (int i = 0; i < 100 && (rd_status(MARCSTATE) & 0x1F) != 0x01; i++) esp_rom_delay_us(10);
    uint32_t f = (uint32_t)(((uint64_t)khz * 1000ULL << 16) / 26000000ULL);   // 26 MHz crystal
    wr(FREQ2, (f >> 16) & 0xFF); wr(FREQ1, (f >> 8) & 0xFF); wr(FREQ0, f & 0xFF);
    strobe(SFRX);
    strobe(SRX);
    for (int i = 0; i < 200 && (rd_status(MARCSTATE) & 0x1F) != 0x0D; i++) esp_rom_delay_us(10);
    return (rd_status(MARCSTATE) & 0x1F) == 0x0D;
}

static int cc_rssi(void) {
    int r = rd_status(RSSI);
    if (r >= 128) r -= 256;
    return r / 2 - 74;
}

const subradio_t CC1101_RADIO = {
    .name = "cc1101", .mod = "AM", .init = cc_init, .tune = cc_tune, .rssi = cc_rssi, .data_pin = -1,
    .lo_khz = { 300000, 387000, 779000 }, .hi_khz = { 348000, 464000, 928000 },
};
