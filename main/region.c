// SPDX-License-Identifier: AGPL-3.0-or-later
#include "region.h"

#include <stdio.h>
#include <string.h>

#include "config.h"

// Bands per region, only those the radio reaches (1840-2780 MHz, LTE FDD): band 66 covers 4 and the
// AWS part of 1/65, 25 covers 2. Where countries in a region differ, the union.
static const uint8_t B_US[] = { 2, 25, 66, 30, 70 };      // PCS, AWS, WCS (AT&T), AWS-4 (Dish)
static const uint8_t B_CA[] = { 2, 66, 7 };               // PCS, AWS, 2600
static const uint8_t B_LATAM[] = { 2, 3, 66, 7 };         // Mexico, Caribbean, Central and South America
static const uint8_t B_EMEA[] = { 1, 3, 7 };              // Europe, Middle East, Africa
static const uint8_t B_APAC[] = { 1, 3, 7 };              // Asia, Oceania (TDD bands 38-41 aren't read yet)
#define R(id, name, b) { id, name, b, sizeof b / sizeof b[0] }
const region_t REGIONS[] = {
    R("us", "United States", B_US),
    R("ca", "Canada", B_CA),
    R("latam", "Mexico, Caribbean, Latin America", B_LATAM),
    R("eu", "Europe", B_EMEA),
    R("mea", "Middle East, Africa", B_EMEA),
    R("apac", "Asia, Oceania", B_APAC),
};
const int REGION_COUNT = sizeof REGIONS / sizeof REGIONS[0];

static uint32_t s_seen_mask;   // auto: regions met this boot (bit = index)
static bool s_hint_off;        // auto: a sweep of the remembered region found nothing (we moved): all bands

int region_find(const char *id) {
    for (int i = 0; i < REGION_COUNT; i++) if (!strcmp(id, REGIONS[i].id)) return i;
    return -1;
}

// ITU E.212: the first digit is the zone. 3xx North America and the Caribbean, 7xx South America.
int region_of_mcc(int mcc) {
    if (mcc >= 310 && mcc <= 316) return region_find("us");
    if (mcc == 330 || mcc == 332) return region_find("us");    // Puerto Rico, US Virgin Islands
    if (mcc == 302) return region_find("ca");
    if ((mcc >= 300 && mcc <= 399) || (mcc >= 700 && mcc <= 799)) return region_find("latam");
    if (mcc >= 200 && mcc <= 299) return region_find("eu");
    if ((mcc >= 412 && mcc <= 432) || (mcc >= 600 && mcc <= 699)) return region_find("mea");
    if ((mcc >= 400 && mcc <= 499) || (mcc >= 500 && mcc <= 599)) return region_find("apac");
    return -1;
}

static int add_bands(uint8_t *out, int n, int max, const region_t *r) {
    for (int i = 0; i < r->nbands && n < max; i++) {
        bool have = false;
        for (int j = 0; j < n; j++) have |= out[j] == r->bands[i];
        if (!have) out[n++] = r->bands[i];
    }
    return n;
}

int region_bands(uint8_t *out, int max) {
    if (g_cfg.rmode == RMODE_BANDS) {
        int n = g_cfg.nbands < max ? g_cfg.nbands : max;
        memcpy(out, g_cfg.bands, (size_t)n);
        return n;
    }
    if (g_cfg.rmode == RMODE_REGION) return g_cfg.region < REGION_COUNT ? add_bands(out, 0, max, &REGIONS[g_cfg.region]) : 0;
    uint32_t m = s_seen_mask;
    if (g_cfg.region < REGION_COUNT && !s_hint_off) m |= 1u << g_cfg.region;   // the last region found, from NVS
    int n = 0;
    for (int i = 0; i < REGION_COUNT; i++) if (m & (1u << i)) n = add_bands(out, n, max, &REGIONS[i]);
    return n;
}

bool region_note_mcc(int mcc) {
    if (g_cfg.rmode != RMODE_AUTO) return false;
    const int r = region_of_mcc(mcc);
    if (r < 0 || (s_seen_mask & (1u << r))) return false;
    uint8_t before[16], after[16];
    const int nb = region_bands(before, sizeof before);
    s_seen_mask |= 1u << r;
    if (g_cfg.region != r) { g_cfg.region = (uint8_t)r; cfg_save(); }   // between captures (cells task)
    const int na = region_bands(after, sizeof after);
    return na != nb || memcmp(before, after, (size_t)na);
}

bool region_sweep_empty(void) {
    if (g_cfg.rmode != RMODE_AUTO || s_seen_mask || s_hint_off || g_cfg.region >= REGION_COUNT) return false;
    s_hint_off = true;
    return true;
}

void region_forget_seen(void) { s_seen_mask = 0; s_hint_off = false; }

const char *region_mode_name(void) {
    return g_cfg.rmode == RMODE_BANDS ? "bands" : g_cfg.rmode == RMODE_REGION ? "region" : "auto";
}

const char *region_now_id(void) {
    if (g_cfg.rmode == RMODE_BANDS) return "custom";
    if (g_cfg.region < REGION_COUNT && !(g_cfg.rmode == RMODE_AUTO && s_hint_off && !s_seen_mask)) return REGIONS[g_cfg.region].id;
    return "all";
}

int region_json(char *out, int cap, bool with_list) {
    uint8_t b[16];
    const int n = region_bands(b, sizeof b);
    int o = snprintf(out, cap, "{\"t\":\"region\",\"mode\":\"%s\",\"region\":\"%s\",\"bands\":[", region_mode_name(), region_now_id());
    for (int i = 0; i < n && o < cap; i++) o += snprintf(out + o, cap - o, "%s%u", i ? "," : "", b[i]);
    if (o < cap) o += snprintf(out + o, cap - o, "],\"all\":%s", n ? "false" : "true");
    if (with_list) {
        if (o < cap) o += snprintf(out + o, cap - o, ",\"list\":[");
        for (int i = 0; i < REGION_COUNT && o < cap; i++) {
            o += snprintf(out + o, cap - o, "%s{\"id\":\"%s\",\"name\":\"%s\",\"bands\":[", i ? "," : "", REGIONS[i].id, REGIONS[i].name);
            for (int k = 0; k < REGIONS[i].nbands && o < cap; k++) o += snprintf(out + o, cap - o, "%s%u", k ? "," : "", REGIONS[i].bands[k]);
            if (o < cap) o += snprintf(out + o, cap - o, "]}");
        }
        if (o < cap) o += snprintf(out + o, cap - o, "]");
    }
    if (o < cap) o += snprintf(out + o, cap - o, "}");
    return o;
}
