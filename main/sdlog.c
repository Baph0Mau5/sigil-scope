// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sdlog.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "driver/sdspi_host.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "sdmmc_cmd.h"

#include "board.h"
#include "bus.h"
#include "config.h"

#define MNT "/sd"
#define DIR_PATH MNT "/scope"

static sdmmc_card_t *s_card;
static FILE *s_wigle, *s_all;
static int s_drive;
static unsigned s_rows, s_errors;
static SemaphoreHandle_t s_mtx;

bool sdlog_init(void) {
    s_mtx = xSemaphoreCreateMutex();
    if (g_board.sd_cs < 0 || !bus_ready()) return false;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = BUS_HOST;
    host.max_freq_khz = 16000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = g_board.sd_cs;
    slot.host_id = BUS_HOST;
    esp_vfs_fat_sdmmc_mount_config_t mc = { .format_if_mount_failed = false, .max_files = 4,
                                            .allocation_unit_size = 16 * 1024 };
    if (esp_vfs_fat_sdspi_mount(MNT, &host, &slot, &mc, &s_card) != ESP_OK) { s_card = NULL; return false; }
    mkdir(DIR_PATH, 0775);
    return true;
}

bool sdlog_ready(void) { return s_card != NULL; }
int sdlog_drive(void) { return s_drive; }

// Seconds since power-on: with no GPS there is no clock, but with the power-on time noted, rows line up
// against another track (a phone's location history) afterwards.
static unsigned long uptime_s(void) { return (unsigned long)(esp_timer_get_time() / 1000000); }

static void utc_now(char *b, size_t n) {
    time_t t = time(NULL);
    if (t < 1700000000) { snprintf(b, n, "%s", ""); return; }   // no GPS time yet
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(b, n, "%Y-%m-%d %H:%M:%S", &tm);
}

static int next_drive(void) {
    nvs_handle_t h;
    uint32_t n = 0;
    if (nvs_open("scope", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "drive", &n);
        n++;
        nvs_set_u32(h, "drive", n);
        nvs_commit(h);
        nvs_close(h);
    }
    return (int)n;
}

static FILE *open_new(const char *suffix, const char *header) {
    char p[64];
    snprintf(p, sizeof p, DIR_PATH "/%04d_%s.csv", s_drive, suffix);
    FILE *f = fopen(p, "w");
    if (!f) { s_errors++; return NULL; }
    fputs(header, f);
    return f;
}

void sdlog_open_drive(void) {
    if (!s_card || !log_to_sd()) return;
    sdlog_close_drive();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_drive = next_drive();
    s_wigle = open_new("cells",
        "WigleWifi-1.6,appRelease=sigil-scope-0.1,model=ESP32-S3,release=0.1,device=sigil-scope,display=,"
        "board=,brand=sigil,star=Sol,body=3,subBody=0\n"
        "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,"
        "AccuracyMeters,RCOIs,MfgrId,Type\n");
    s_all = open_new("cellsall",
        "time_utc,lat,lon,alt_m,rat,mhz,band,earfcn,pci,duplex,prb,mcc,mnc,tac,cell_id,signal_db_rel,snr_db,up_s\n");
    s_rows = 0;
    xSemaphoreGive(s_mtx);
}

void sdlog_close_drive(void) {
    if (!s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    FILE **fs[] = { &s_wigle, &s_all };
    for (int i = 0; i < 2; i++) if (*fs[i]) { fclose(*fs[i]); *fs[i] = NULL; }
    xSemaphoreGive(s_mtx);
}

void sdlog_flush(void) {
    if (!s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    FILE *fs[] = { s_wigle, s_all };
    // A full or pulled card fails here: count it (the status line's sd_err), so it doesn't fail silently.
    for (int i = 0; i < 2; i++)
        if (fs[i] && (fflush(fs[i]) != 0 || fsync(fileno(fs[i])) != 0 || ferror(fs[i]))) { s_errors++; clearerr(fs[i]); }
    xSemaphoreGive(s_mtx);
}

void sdlog_cell(const sd_cell_t *c, const sigil_gps_t *g) {
    if (!s_all) return;
    char t[24];
    utc_now(t, sizeof t);
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (g->valid) fprintf(s_all, "%s,%.6f,%.6f,%.1f,", t, g->lat, g->lon, g->alt);
    else fprintf(s_all, "%s,,,,", t);
    fprintf(s_all, "lte,%.1f,%d,%d,%d,%s,%d,", c->mhz, c->band, c->earfcn, c->pci, c->tdd ? "TDD" : "FDD", c->prb);
    if (c->mcc) fprintf(s_all, "%03d,%0*d,%u,%u,", c->mcc, c->mnc_digits, c->mnc, c->tac, c->ci);
    else fprintf(s_all, ",,,,");
    fprintf(s_all, "%.1f,%.1f,%lu\n", c->sig_db, c->snr_db, uptime_s());
    // WiGLE: MAC = <MCC><MNC>_<TAC>_<cell identity>, AuthMode = "LTE;", Channel = EARFCN.
    // RSSI: the scanner's level is relative (dB), not dBm; it is written as it is.
    if (s_wigle && c->mcc && g->valid && t[0]) {
        double acc = g->hdop > 0 ? g->hdop * 5.0 : 10.0;
        fprintf(s_wigle, "%03d%0*d_%u_%u,,LTE;,%s,%d,%.0f,%.0f,%.6f,%.6f,%.1f,%.1f,,,LTE\n", c->mcc, c->mnc_digits,
                c->mnc, c->tac, c->ci, t, c->earfcn, (double)c->mhz, (double)c->sig_db, g->lat, g->lon, g->alt, acc);
    }
    s_rows++;
    xSemaphoreGive(s_mtx);
}

void sdlog_status(char *out, int cap) {
    uint64_t total = 0, freeb = 0;
    if (s_card) esp_vfs_fat_info(MNT, &total, &freeb);
    snprintf(out, cap, "\"sd\":%s,\"sd_free_mb\":%u,\"drive\":%d,\"rows\":%u,\"sd_err\":%u",
             s_card ? "true" : "false", (unsigned)(freeb >> 20), s_drive, s_rows, s_errors);
}
