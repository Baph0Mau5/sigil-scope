// SPDX-License-Identifier: AGPL-3.0-or-later
// SipHash-2-4 against the paper's test vector (key 00..0f, message 00..0e -> a129ca6149be45e5).
// cc -Istub -I../main test_idhash.c ../main/idhash.c -o t && ./t
#include <stdio.h>
#include <stdint.h>
#include "idhash.h"
int main(void) {
    idhash_init();
    uint8_t m[15];
    for (int i = 0; i < 15; i++) m[i] = (uint8_t)i;
    uint64_t want = 0xa129ca6149be45e5ULL;
    uint32_t got = idhash(m, sizeof m), exp = (uint32_t)(want ^ (want >> 32));
    printf("idhash %08x, expected %08x: %s\n", got, exp, got == exp ? "ok" : "FAIL");
    return got != exp;
}
