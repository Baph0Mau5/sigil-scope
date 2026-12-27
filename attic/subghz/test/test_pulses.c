// SPDX-License-Identifier: AGPL-3.0-or-later
// PC test of the pulse decoders and the ID hash: cc -I../main test_pulses.c ../main/pulses.c -o t && ./t
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pulses.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static pulse_t buf[4096];
static int n;
static unsigned seed = 1;
static unsigned jit(unsigned us, int pct) { seed = seed * 1103515245u + 12345u; int d = (int)((seed >> 16) % (2 * pct + 1)) - pct; return (unsigned)((int)us + (int)us * d / 100); }
static void add(int lvl, unsigned us) { buf[n].level = (uint8_t)lvl; buf[n].us = us; n++; }

static void princeton(uint32_t code, int te, int reps) {
    for (int r = 0; r < reps; r++) {
        for (int i = 23; i >= 0; i--) {
            int b = (code >> i) & 1;
            add(1, jit(b ? 3 * te : te, 10)); add(0, jit(b ? te : 3 * te, 10));
        }
        add(1, jit(te, 10)); add(0, jit(31 * te, 5));
    }
}
static void ppm(const uint8_t *bits, int nb, int reps) {
    for (int r = 0; r < reps; r++) {
        for (int i = 0; i < nb; i++) { add(1, jit(500, 10)); add(0, jit((bits[i / 8] >> (7 - i % 8)) & 1 ? 4000 / 2 : 1000, 10)); }
        add(1, jit(500, 10)); add(0, 9000);
    }
}

int main(void) {
    pulse_find_t f;
    n = 0; add(0, 20000); princeton(0xA5C33Cu, 350, 4);
    n = pulses_clean(buf, n, 60);
    CHECK(pulses_decode(buf, n, &f), "princeton not decoded");
    CHECK(f.proto && !strcmp(f.proto, "Princeton"), "proto %s", f.proto ? f.proto : "-");
    CHECK(f.nbits == 24 && f.repeats >= 3, "nbits %d repeats %d", f.nbits, f.repeats);
    CHECK(f.te_us > 300 && f.te_us < 400, "te %d", f.te_us);
    CHECK(f.bits[0] == 0xA5 && f.bits[1] == 0xC3 && f.bits[2] == 0x3C, "bits %02x%02x%02x", f.bits[0], f.bits[1], f.bits[2]);
    printf("princeton: %s %d bits te %d x%d\n", f.proto, f.nbits, f.te_us, f.repeats);

    // Glitches inside the train must not break it.
    n = 0; princeton(0x123456u, 400, 3);
    for (int i = 10; i < n; i += 37) { memmove(buf + i + 2, buf + i, (n - i) * sizeof *buf); buf[i + 1] = (pulse_t){ 20, !buf[i].level }; buf[i + 2] = buf[i]; buf[i].us /= 2; buf[i + 2].us -= buf[i].us; n += 2; }
    n = pulses_clean(buf, n, 60);
    CHECK(pulses_decode(buf, n, &f) && !strcmp(f.proto, "Princeton"), "princeton with glitches");

    uint8_t wx[5] = { 0x9E, 0x42, 0x17, 0xF0, 0x55 };
    n = 0; ppm(wx, 36, 3);
    n = pulses_clean(buf, n, 60);
    CHECK(pulses_decode(buf, n, &f) && !strcmp(f.proto, "PPM") && f.nbits == 36, "ppm: %s %d", f.proto ? f.proto : "-", f.nbits);
    CHECK(!memcmp(f.bits, wx, 4) && (f.bits[4] & 0xF0) == (wx[4] & 0xF0), "ppm bits");
    printf("ppm: %s %d bits te %d x%d\n", f.proto, f.nbits, f.te_us, f.repeats);

    // Noise: random pulses must not decode.
    int fakes = 0;
    for (int t = 0; t < 2000; t++) {
        n = 0;
        int m = 40 + (int)(seed % 300);
        for (int i = 0; i < m; i++) { seed = seed * 1103515245u + 12345u; add(i & 1 ? 0 : 1, 50 + (seed >> 16) % 3000); }
        n = pulses_clean(buf, n, 60);
        fakes += pulses_decode(buf, n, &f);
    }
    printf("noise: %d of 2000 trains decoded\n", fakes);
    CHECK(fakes <= 2, "noise decoded %d times", fakes);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
