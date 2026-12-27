// PC stand-in for the test.
#pragma once
#include <stddef.h>
#include <string.h>
static inline void esp_fill_random(void *b, size_t n) { for (size_t i = 0; i < n; i++) ((unsigned char *)b)[i] = (unsigned char)i; }
