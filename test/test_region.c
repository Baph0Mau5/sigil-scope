// SPDX-License-Identifier: AGPL-3.0-or-later
// PC test of the region choice: cc -I../main test_region.c ../main/region.c -o t && ./t
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "region.h"

scope_cfg_t g_cfg;
static int saves;
void cfg_save(void) { saves++; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static const char *bands(void) {
    static char s[64]; uint8_t b[16]; int n = region_bands(b, 16), o = 0; s[0] = 0;
    if (!n) return "all";
    for (int i = 0; i < n; i++) o += snprintf(s + o, sizeof s - o, "%s%u", i ? "," : "", b[i]);
    return s;
}

int main(void) {
    struct { int mcc; const char *id; } m[] = { {310,"us"}, {311,"us"}, {316,"us"}, {330,"us"}, {302,"ca"}, {334,"latam"},
        {338,"latam"}, {722,"latam"}, {724,"latam"}, {234,"eu"}, {262,"eu"}, {420,"mea"}, {424,"mea"}, {621,"mea"},
        {440,"apac"}, {505,"apac"}, {460,"apac"}, {404,"apac"} };
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        int r = region_of_mcc(m[i].mcc);
        CHECK(r >= 0 && !strcmp(REGIONS[r].id, m[i].id), "mcc %d -> %s, want %s", m[i].mcc, r >= 0 ? REGIONS[r].id : "-", m[i].id);
    }
    CHECK(region_of_mcc(1) < 0 && region_of_mcc(901) < 0, "test / satellite MCCs map to nothing");

    memset(&g_cfg, 0, sizeof g_cfg); g_cfg.rmode = RMODE_AUTO; g_cfg.region = 0xFF;
    CHECK(!strcmp(bands(), "all"), "auto before any cell: all, got %s", bands());
    CHECK(region_note_mcc(310), "first US cell changes the set");
    CHECK(!strcmp(bands(), "2,25,66,30,70"), "auto after a US cell: %s", bands());
    CHECK(!region_note_mcc(311), "a second US cell changes nothing");
    CHECK(region_note_mcc(302), "a Canadian cell (near the border) widens it");
    CHECK(!strcmp(bands(), "2,25,66,30,70,7"), "US + Canada: %s", bands());
    printf("auto: all -> us -> us+ca = %s (region kept for next boot: %s, %d saves)\n", bands(), region_now_id(), saves);

    // Next boot: the last region found is the start, not "all".
    region_forget_seen();
    memset(&g_cfg, 0, sizeof g_cfg); g_cfg.rmode = RMODE_AUTO; g_cfg.region = (uint8_t)region_find("us");
    CHECK(!strcmp(bands(), "2,25,66,30,70"), "next boot starts from the remembered region: %s", bands());
    // Flew to Europe: a whole US sweep hears nothing, so every band, then the first European cell decides.
    CHECK(region_sweep_empty() && !strcmp(bands(), "all"), "empty sweep of the remembered region: all, got %s", bands());
    CHECK(!region_sweep_empty(), "only once");
    CHECK(region_note_mcc(208) && !strcmp(bands(), "1,3,7") && !strcmp(region_now_id(), "eu"), "French cell: %s %s", bands(), region_now_id());
    printf("moved: us -> empty sweep -> all -> eu = %s\n", bands());
    // At home with bad reception after a cell was heard this boot: no fallback.
    CHECK(!region_sweep_empty() && !strcmp(bands(), "1,3,7"), "no fallback once a cell was heard this boot");

    g_cfg.rmode = RMODE_REGION; g_cfg.region = (uint8_t)region_find("eu");
    CHECK(!region_note_mcc(310) && !strcmp(bands(), "1,3,7"), "a chosen region never switches: %s", bands());
    g_cfg.rmode = RMODE_REGION; g_cfg.region = 0xFF;
    CHECK(!strcmp(bands(), "all"), "region all: %s", bands());
    g_cfg.rmode = RMODE_BANDS; g_cfg.nbands = 2; g_cfg.bands[0] = 66; g_cfg.bands[1] = 2;
    CHECK(!strcmp(bands(), "66,2") && !strcmp(region_now_id(), "custom"), "exact list: %s", bands());

    char j[600];
    g_cfg.rmode = RMODE_AUTO; g_cfg.region = (uint8_t)region_find("us");
    int n = region_json(j, sizeof j, true);
    CHECK(n < (int)sizeof j - 1 && j[n - 1] == '}', "region JSON fits (%d bytes)", n);
    printf("%s\n", j);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
