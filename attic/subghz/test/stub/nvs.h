// PC stand-in for the test: no NVS, so idhash_init uses esp_fill_random (key 00..0f).
#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef int nvs_handle_t;
#define NVS_READWRITE 1
#define ESP_OK 0
static inline int nvs_open(const char *a, int m, nvs_handle_t *h) { (void)a; (void)m; (void)h; return -1; }
static inline int nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { (void)h; (void)k; (void)v; (void)n; return -1; }
static inline int nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h; (void)k; (void)v; (void)n; return -1; }
static inline int nvs_commit(nvs_handle_t h) { (void)h; return 0; }
static inline void nvs_close(nvs_handle_t h) { (void)h; }
