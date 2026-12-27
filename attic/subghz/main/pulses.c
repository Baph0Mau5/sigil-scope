// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pulses.h"

#include <string.h>

#define GAP_US 4000          // a low longer than this ends a frame
#define MAX_FRAMES 12

int pulses_clean(pulse_t *p, int n, uint32_t min_us) {
    int o = 0;
    for (int i = 0; i < n; i++) {
        if (!p[i].us) continue;
        if (o && p[o - 1].level == p[i].level) { p[o - 1].us += p[i].us; continue; }
        if (p[i].us < min_us && o && i + 1 < n) {
            // A glitch: it and the next pulse join the previous one (same level as the previous).
            p[o - 1].us += p[i].us + p[i + 1].us;
            i++;
            continue;
        }
        p[o++] = p[i];
    }
    return o;
}

static bool near(uint32_t v, uint32_t ref, int pct) {
    uint32_t d = v > ref ? v - ref : ref - v;
    return d * 100 <= ref * (uint32_t)pct;
}

typedef struct { int start, n; } frame_t;   // pulses [start, start + n), starting with a high

// Splits at long lows. A frame ends with its last high; the gap after it is not part of it.
static int frames(const pulse_t *p, int n, frame_t *f, int max) {
    int k = 0, s = -1;
    for (int i = 0; i < n && k < max; i++) {
        if (s < 0) { if (p[i].level) s = i; continue; }
        if (!p[i].level && p[i].us > GAP_US) { f[k].start = s; f[k].n = i - s; k++; s = -1; }
    }
    if (s >= 0 && k < max) { f[k].start = s; f[k].n = n - s; if (f[k].n && !p[n - 1].level) f[k].n--; k++; }
    return k;
}

static void set_bit(uint8_t *b, int i, int v) {
    if (v) b[i / 8] |= (uint8_t)(0x80 >> (i % 8)); else b[i / 8] &= (uint8_t)~(0x80 >> (i % 8));
}

// Two clusters: short and long around the midpoint of min and max. Returns false if the values are
// not two clean groups (each within 35 % of its mean, long at least 1.7 x short).
static bool two_classes(const uint32_t *v, int n, uint32_t *s_mean, uint32_t *l_mean, uint32_t *mid) {
    uint32_t mn = UINT32_MAX, mx = 0;
    for (int i = 0; i < n; i++) { if (v[i] < mn) mn = v[i]; if (v[i] > mx) mx = v[i]; }
    if (!n || mx * 10 < mn * 17) return false;
    *mid = (mn + mx) / 2;
    uint64_t ss = 0, ls = 0; int sn = 0, ln = 0;
    for (int i = 0; i < n; i++) { if (v[i] < *mid) { ss += v[i]; sn++; } else { ls += v[i]; ln++; } }
    if (!sn || !ln) return false;
    *s_mean = (uint32_t)(ss / sn); *l_mean = (uint32_t)(ls / ln);
    for (int i = 0; i < n; i++) if (!near(v[i], v[i] < *mid ? *s_mean : *l_mean, 35)) return false;
    return true;
}
static bool one_class(const uint32_t *v, int n, uint32_t *mean) {
    uint64_t s = 0;
    for (int i = 0; i < n; i++) s += v[i];
    if (!n) return false;
    *mean = (uint32_t)(s / n);
    for (int i = 0; i < n; i++) if (!near(v[i], *mean, 35)) return false;
    return true;
}

// One frame to bits. Pairs (high, low); the frame's last high has no low (the gap follows).
static bool decode_frame(const pulse_t *p, int n, pulse_find_t *r) {
    int pairs = n / 2;                    // complete (high, low) pairs
    if (pairs < 12 || pairs > PULSE_MAX_BITS) return false;
    uint32_t hi[PULSE_MAX_BITS], lo[PULSE_MAX_BITS];
    for (int i = 0; i < pairs; i++) { hi[i] = p[2 * i].us; lo[i] = p[2 * i + 1].us; }
    uint32_t hs, hl, hm, ls, ll, lm, h1, l1;
    memset(r->bits, 0, sizeof r->bits);
    bool hi2 = two_classes(hi, pairs, &hs, &hl, &hm), lo2 = two_classes(lo, pairs, &ls, &ll, &lm);
    if (hi2 && lo2) {
        // PWM: each pair is short-long or long-short with a steady period.
        for (int i = 0; i < pairs; i++) {
            bool lh = hi[i] >= hm, ll_ = lo[i] >= lm;
            if (lh == ll_) return false;
            set_bit(r->bits, i, lh);
        }
        // Princeton / EV1527: 24 bits, long = 3 x short (2.4 to 4.2).
        bool princeton = pairs == 24 && hl * 10 >= hs * 24 && hl * 10 <= hs * 42;
        r->proto = princeton ? "Princeton" : "PWM";
        r->kind = princeton ? "remote" : "unknown";
        r->nbits = pairs;
        r->te_us = (int)hs;
        return true;
    }
    if (!hi2 && one_class(hi, pairs, &h1) && lo2) {
        // PPM: steady highs, two low widths (pulse distance). Long low = 1.
        for (int i = 0; i < pairs; i++) set_bit(r->bits, i, lo[i] >= lm);
        r->proto = "PPM"; r->kind = "unknown"; r->nbits = pairs; r->te_us = (int)h1;
        return true;
    }
    if (hi2 && !lo2 && one_class(lo, pairs, &l1)) {
        // Steady lows, two high widths: PWM too.
        for (int i = 0; i < pairs; i++) set_bit(r->bits, i, hi[i] >= hm);
        r->proto = "PWM"; r->kind = "unknown"; r->nbits = pairs; r->te_us = (int)l1;
        return true;
    }
    // Manchester-like: every element is T or 2T. The element classes are the "bits".
    uint32_t all[2 * PULSE_MAX_BITS], s, l, m;
    int k = 0;
    for (int i = 0; i < n && k < 2 * PULSE_MAX_BITS; i++) all[k++] = p[i].us;
    if (k >= 24 && k <= PULSE_MAX_BITS && two_classes(all, k, &s, &l, &m) && l * 10 >= s * 17 && l * 10 <= s * 23) {
        for (int i = 0; i < k; i++) set_bit(r->bits, i, all[i] >= m);
        r->proto = "Manchester"; r->kind = "unknown"; r->nbits = k; r->te_us = (int)s;
        return true;
    }
    return false;
}

bool pulses_decode(const pulse_t *p, int n, pulse_find_t *out) {
    frame_t f[MAX_FRAMES];
    int k = frames(p, n, f, MAX_FRAMES);
    pulse_find_t best = { 0 }, cur;
    for (int i = 0; i < k; i++) {
        if (!decode_frame(p + f[i].start, f[i].n, &cur)) continue;
        cur.repeats = 1;
        for (int j = i + 1; j < k; j++) {
            pulse_find_t o;
            if (decode_frame(p + f[j].start, f[j].n, &o) && o.nbits == cur.nbits && o.proto == cur.proto &&
                !memcmp(o.bits, cur.bits, (size_t)(cur.nbits + 7) / 8))
                cur.repeats++;
        }
        if (cur.repeats > best.repeats || (cur.repeats == best.repeats && cur.nbits > best.nbits)) best = cur;
    }
    // A single frame is too easy for noise to fake unless it is long.
    if (!best.proto || (best.repeats < 2 && best.nbits < 32)) return false;
    *out = best;
    return true;
}
