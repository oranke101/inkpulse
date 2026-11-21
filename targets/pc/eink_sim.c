/* eink_sim.c — per-pixel scan drive model; see eink_sim.h. */
#include "eink_sim.h"

#include <string.h>

void eink_init(eink_sim_t *s, int scans_per_s, int64_t now_us) {
    memset(s, 0, sizeof *s);
    eink_set_rate(s, scans_per_s);
    s->levels = EINK_LEVELS;
    s->next_scan_us = now_us + s->scan_period_us;
    s->last_change_us = now_us;
    s->washed_since_change = true;
}

void eink_set_rate(eink_sim_t *s, int scans_per_s) {
    if (scans_per_s < 1)
        scans_per_s = 1;
    s->scan_period_us = 1000000 / scans_per_s;
}

void eink_set_pulses(eink_sim_t *s, int pulses) {
    if (pulses < 1)
        pulses = 1;
    if (pulses > EINK_LEVELS_MAX)
        pulses = EINK_LEVELS_MAX;
    s->levels = pulses;
}

void eink_present(eink_sim_t *s, const uint8_t *fb, int64_t now_us) {
    if (memcmp(s->target, fb, FB_SIZE) == 0)
        return;
    memcpy(s->target, fb, FB_SIZE);
    s->last_change_us = now_us;
    s->washed_since_change = false;
}

bool eink_washing(const eink_sim_t *s) { return s->wash_end_us > 0; }

static void scan_once(eink_sim_t *s) {
    for (int y = 0; y < FB_H; y++) {
        const uint8_t *row = s->target + y * FB_STRIDE;
        for (int x = 0; x < FB_W; x++) {
            uint8_t t = (row[x >> 3] >> (7 - (x & 7))) & 1;
            if (t != s->drive[y][x]) {
                s->drive[y][x] = t;
                s->pulses[y][x] = (uint8_t)s->levels;
            }
            if (!s->pulses[y][x])
                continue;
            s->pulses[y][x]--;
            if (t) {
                if (s->ink[y][x] < s->levels)
                    s->ink[y][x]++;
            } else if (s->ink[y][x] > 0) {
                s->ink[y][x]--;
                if (s->ink[y][x] == 0 && s->resid[y][x] < EINK_RESID_MAX)
                    s->resid[y][x]++; /* erase never quite reaches white */
            }
        }
    }
    s->scans++;
}

static void wash_finish(eink_sim_t *s) {
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            uint8_t t = (s->wash_img[y * FB_STRIDE + (x >> 3)] >> (7 - (x & 7))) & 1;
            s->ink[y][x] = t ? (uint8_t)s->levels : 0;
            s->drive[y][x] = t;
            s->pulses[y][x] = 0;
            s->resid[y][x] = 0;
        }
    s->wash_end_us = 0;
    s->washes++;
}

void eink_snap(eink_sim_t *s, const uint8_t *fb, int64_t now_us) {
    int64_t period = s->scan_period_us;
    int levels = s->levels;
    uint32_t scans = s->scans, washes = s->washes;
    memset(s, 0, sizeof *s);
    s->scan_period_us = period;
    s->levels = levels;
    s->scans = scans;
    s->washes = washes;
    memcpy(s->target, fb, FB_SIZE);
    memcpy(s->wash_img, fb, FB_SIZE);
    wash_finish(s);
    s->washes = washes;
    s->next_scan_us = now_us + period;
    s->last_change_us = now_us;
    s->washed_since_change = true;
}

void eink_advance(eink_sim_t *s, int64_t now_us) {
    for (;;) {
        if (s->wash_end_us > 0) {
            if (now_us < s->wash_end_us)
                return;
            int64_t end = s->wash_end_us;
            wash_finish(s);
            if (s->next_scan_us < end)
                s->next_scan_us = end + s->scan_period_us;
            continue;
        }
        int64_t wash_at = s->last_change_us + EINK_WASH_IDLE_US;
        if (!s->washed_since_change && wash_at <= now_us && wash_at <= s->next_scan_us) {
            memcpy(s->wash_img, s->target, FB_SIZE);
            s->wash_end_us = wash_at + EINK_WASH_US;
            s->washed_since_change = true;
            continue;
        }
        if (s->next_scan_us > now_us)
            return;
        scan_once(s);
        s->next_scan_us += s->scan_period_us;
    }
}

uint8_t eink_grey(const eink_sim_t *s, int x, int y) {
    int ink = s->ink[y][x];
    if (ink >= s->levels)
        return 16;
    int g = 255 - ink * 224 / s->levels - s->resid[y][x] * 14;
    return (uint8_t)(g < 16 ? 16 : g);
}

int eink_rect_ink_pct(const eink_sim_t *s, int x, int y, int w, int h) {
    long sum = 0, n = 0;
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || yy < 0 || xx >= FB_W || yy >= FB_H)
                continue;
            sum += s->ink[yy][xx];
            n++;
        }
    return n ? (int)(sum * 100 / (n * s->levels)) : 0;
}

int eink_count_stale_white(const eink_sim_t *s) {
    int n = 0;
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            uint8_t t = (s->target[y * FB_STRIDE + (x >> 3)] >> (7 - (x & 7))) & 1;
            if (!t && (s->ink[y][x] || s->resid[y][x]))
                n++;
        }
    return n;
}
