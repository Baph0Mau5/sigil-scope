// SPDX-License-Identifier: AGPL-3.0-or-later
#include "bus.h"
#include "board.h"

static bool s_ok;

bool bus_init(void) {
    if (g_board.sclk < 0) return false;
    spi_bus_config_t c = { .sclk_io_num = g_board.sclk, .mosi_io_num = g_board.mosi, .miso_io_num = g_board.miso,
                           .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4096 };
    s_ok = spi_bus_initialize(BUS_HOST, &c, SPI_DMA_CH_AUTO) == ESP_OK;
    return s_ok;
}
bool bus_ready(void) { return s_ok; }
