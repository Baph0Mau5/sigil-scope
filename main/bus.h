// SPDX-License-Identifier: AGPL-3.0-or-later
// The SPI bus the Sub-GHz radio and the SD card share (SPI2).
#pragma once
#include <stdbool.h>
#include "driver/spi_master.h"

#define BUS_HOST SPI2_HOST
bool bus_init(void);
bool bus_ready(void);
