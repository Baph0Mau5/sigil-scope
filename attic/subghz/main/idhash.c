// SPDX-License-Identifier: AGPL-3.0-or-later
// SipHash-2-4 (Aumasson and Bernstein, 2012), written from the paper.
#include "idhash.h"

#include <string.h>
#include "esp_random.h"
#include "nvs.h"

static uint64_t k0, k1;

#define ROTL(x, b) (uint64_t)(((x) << (b)) | ((x) >> (64 - (b))))
#define ROUND do { v0 += v1; v1 = ROTL(v1, 13); v1 ^= v0; v0 = ROTL(v0, 32); v2 += v3; v3 = ROTL(v3, 16); \
                   v3 ^= v2; v0 += v3; v3 = ROTL(v3, 21); v3 ^= v0; v2 += v1; v1 = ROTL(v1, 17); v1 ^= v2; \
                   v2 = ROTL(v2, 32); } while (0)

static uint64_t siphash(const uint8_t *m, size_t n) {
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0, v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0, v3 = 0x7465646279746573ULL ^ k1;
    uint64_t b = (uint64_t)n << 56;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        memcpy(&w, m + i, 8);   // little-endian on the S3
        v3 ^= w; ROUND; ROUND; v0 ^= w;
    }
    for (size_t j = 0; i + j < n; j++) b |= (uint64_t)m[i + j] << (8 * j);
    v3 ^= b; ROUND; ROUND; v0 ^= b;
    v2 ^= 0xff;
    ROUND; ROUND; ROUND; ROUND;
    return v0 ^ v1 ^ v2 ^ v3;
}

void idhash_init(void) {
    uint8_t key[16];
    size_t n = sizeof key;
    nvs_handle_t h;
    bool have = false;
    if (nvs_open("scope", NVS_READWRITE, &h) == ESP_OK) {
        have = nvs_get_blob(h, "idkey", key, &n) == ESP_OK && n == sizeof key;
        if (!have) {
            esp_fill_random(key, sizeof key);
            nvs_set_blob(h, "idkey", key, sizeof key);
            nvs_commit(h);
        }
        nvs_close(h);
    } else {
        esp_fill_random(key, sizeof key);
    }
    memcpy(&k0, key, 8);
    memcpy(&k1, key + 8, 8);
}

uint32_t idhash(const void *data, size_t n) {
    uint64_t h = siphash(data, n);
    return (uint32_t)(h ^ (h >> 32));
}
