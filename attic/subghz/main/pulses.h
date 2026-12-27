// SPDX-License-Identifier: AGPL-3.0-or-later
// OOK pulse trains to finds. Plain C, also built on the PC (test/test_pulses.c).
// Decoders: Princeton / PT2262 / EV1527 style fixed-code remotes (24 bits), and generic pulse-width
// (PWM), pulse-distance (PPM) and Manchester-like trains. Bits are only ever hashed (idhash): the
// result says which protocol, how many bits and the timing, never the code itself.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t us;
    uint8_t level;     // 1 = carrier on
} pulse_t;

#define PULSE_MAX_BITS 128

typedef struct {
    const char *proto;   // "Princeton", "PWM", "PPM", "Manchester"
    const char *kind;    // "remote", "unknown"
    int nbits;
    int te_us;           // the short element
    int repeats;         // identical frames seen
    uint8_t bits[PULSE_MAX_BITS / 8];
} pulse_find_t;

// Cleans the train (glitches under min_us merged away) in place; returns the new count.
int pulses_clean(pulse_t *p, int n, uint32_t min_us);
// The best find in the train; false if nothing passes the checks.
bool pulses_decode(const pulse_t *p, int n, pulse_find_t *out);
