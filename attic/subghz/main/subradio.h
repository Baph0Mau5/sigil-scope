// SPDX-License-Identifier: AGPL-3.0-or-later
// A Sub-GHz receiver. Receive only: neither driver has any transmit command in it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char *name;        // "cc1101", "sx1262"
    const char *mod;         // what the demodulator is set to ("AM" = OOK/ASK, "RSSI" = power only)
    bool (*init)(void);
    bool (*tune)(uint32_t khz);   // false: out of the chip's range
    int (*rssi)(void);            // dBm, while receiving
    int data_pin;                 // demodulated OOK out (GPIO), -1: no pulses, power only
    uint32_t lo_khz[3], hi_khz[3];   // tunable ranges
} subradio_t;

extern const subradio_t CC1101_RADIO, SX1262_RADIO;
