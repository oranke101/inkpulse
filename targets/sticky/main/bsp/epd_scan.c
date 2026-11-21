/* Per-pixel scan state: see epd_scan.h. Pure C, tested by tests/test_epd_scan.c. */
#include "epd_scan.h"

#include <string.h>

#define CNT_ROW (SSD1677_LW / 2)

static unsigned cnt_get(const epd_scan_t *s, int y, int x) {
    uint8_t b = s->cnt[(size_t)y * CNT_ROW + (size_t)(x >> 1)];
    return (x & 1) ? (b & 0x0Fu) : (b >> 4);
}

static void cnt_set(epd_scan_t *s, int y, int x, unsigned v) {
    uint8_t *b = &s->cnt[(size_t)y * CNT_ROW + (size_t)(x >> 1)];
    *b = (x & 1) ? (uint8_t)((*b & 0xF0u) | v) : (uint8_t)((*b & 0x0Fu) | (v << 4));
}

bool epd_scan_init(epd_scan_t *s, uint8_t *cnt, uint8_t *drv, uint8_t budget) {
    if (s == NULL || cnt == NULL || drv == NULL || budget < 1 || budget > EPD_SCAN_BUDGET_MAX) return false;
    memset(cnt, 0, EPD_SCAN_CNT_BYTES);
    memset(drv, 0, EPD_SCAN_DRV_BYTES);
    *s = (epd_scan_t){.cnt = cnt, .drv = drv, .budget = budget};
    return true;
}

bool epd_scan_set_budget(epd_scan_t *s, uint8_t budget) {
    if (budget < 1 || budget > EPD_SCAN_BUDGET_MAX || s->live != 0 || s->n_dirty != 0) return false;
    s->budget = budget;
    return true;
}

/* Difference of two panel bytes (16 pixels) -> 8 logical pixels (1 if either bit differs) */
static uint8_t squeeze(uint8_t hi, uint8_t lo) {
    uint16_t w = (uint16_t)((hi << 8) | lo);
    uint8_t v = 0;
    for (int i = 0; i < 8; i++)
        if (w & (3u << (14 - 2 * i))) v |= (uint8_t)(0x80u >> i);
    return v;
}

uint32_t epd_scan_accept(epd_scan_t *s, uint8_t *shown, const uint8_t *rows, int y0, int y1) {
    if (y0 < 0 || y1 > SSD1677_LH || y0 >= y1) return 0;
    uint32_t armed = 0;
    for (int y = y0; y < y1; y++) {
        const uint8_t *n0 = rows + (size_t)(y - y0) * 2 * SSD1677_WB, *n1 = n0 + SSD1677_WB;
        uint8_t *o0 = shown + (size_t)y * 2 * SSD1677_WB, *o1 = o0 + SSD1677_WB;
        uint8_t *d = s->drv + (size_t)y * SSD1677_LWB;
        for (int b = 0; b < SSD1677_LWB; b++) {
            uint8_t h = (uint8_t)((n0[2 * b] ^ o0[2 * b]) | (n1[2 * b] ^ o1[2 * b])); /* either of the two vertical rows */
            uint8_t l = (uint8_t)((n0[2 * b + 1] ^ o0[2 * b + 1]) | (n1[2 * b + 1] ^ o1[2 * b + 1]));
            if ((h | l) == 0) continue;
            uint8_t ch = squeeze(h, l);
            uint8_t fresh = (uint8_t)(ch & ~d[b]);
            for (int i = 0; i < 8; i++)
                if (ch & (0x80u >> i)) cnt_set(s, y, b * 8 + i, s->budget);
            for (uint8_t f = fresh; f; f &= (uint8_t)(f - 1)) s->act[y]++, s->live++;
            d[b] |= ch;
            for (uint8_t c = ch; c; c &= (uint8_t)(c - 1)) armed++;
        }
        memcpy(o0, n0, 2 * SSD1677_WB);
    }
    return armed;
}

bool epd_scan_active(const epd_scan_t *s) { return s->live != 0; }

/* Selected rows -> sorted runs; gaps of at most EPD_SCAN_MERGE_GAP rows are joined, then the smallest gaps until at most
 * EPD_SCAN_MAX_RUNS remain. Joined rows get written too: safe both for scans (a row with no driven pixel is RED = BW = 1)
 * and for syncs (writing the picture to a row that already holds it). */
static int build_runs(const uint8_t *sel, epd_scan_run_t out[EPD_SCAN_MAX_RUNS]) {
    epd_scan_run_t tmp[SSD1677_LH / 2 + 1];
    int n = 0;
    for (int y = 0; y < SSD1677_LH;) {
        if (!sel[y]) {
            y++;
            continue;
        }
        int y0 = y;
        while (y < SSD1677_LH && sel[y]) y++;
        if (n > 0 && y0 - tmp[n - 1].y1 <= EPD_SCAN_MERGE_GAP) tmp[n - 1].y1 = (int16_t)y;
        else tmp[n++] = (epd_scan_run_t){(int16_t)y0, (int16_t)y};
    }
    while (n > EPD_SCAN_MAX_RUNS) {
        int best = 0;
        for (int i = 1; i + 1 < n; i++)
            if (tmp[i + 1].y0 - tmp[i].y1 < tmp[best + 1].y0 - tmp[best].y1) best = i;
        tmp[best].y1 = tmp[best + 1].y1;
        memmove(&tmp[best + 1], &tmp[best + 2], (size_t)(n - best - 2) * sizeof tmp[0]);
        n--;
    }
    memcpy(out, tmp, (size_t)n * sizeof tmp[0]);
    return n;
}

int epd_scan_plan(epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]) {
    if (s->live == 0) return 0;
    uint8_t sel[SSD1677_LH];
    for (int y = 0; y < SSD1677_LH; y++) sel[y] = (uint8_t)(s->act[y] != 0 || s->last[y]);
    int n = build_runs(sel, runs);
    for (int i = 0; i < n; i++)
        for (int y = runs[i].y0; y < runs[i].y1; y++)
            if (!s->dirty[y]) {
                s->dirty[y] = 1;
                s->n_dirty++;
            }
    return n;
}

void epd_scan_masks(const epd_scan_t *s, const uint8_t *shown, int w0, int w1, uint8_t *red, uint8_t *bw) {
    for (int py = 2 * w0; py < 2 * w1; py++) {
        const uint8_t *t = shown + (size_t)py * SSD1677_WB;
        const uint8_t *d = s->drv + (size_t)(py / 2) * SSD1677_LWB;
        uint8_t *r = red + (size_t)(py - 2 * w0) * SSD1677_WB, *w = bw + (size_t)(py - 2 * w0) * SSD1677_WB;
        if (s->act[py / 2] == 0) { /* row with no driven pixel: 1 on both planes */
            memset(r, 0xFF, SSD1677_WB);
            memset(w, 0xFF, SSD1677_WB);
            continue;
        }
        for (int b = 0; b < SSD1677_LWB; b++) {
            uint16_t e = ssd1677_expand_byte(d[b]);
            uint8_t dh = (uint8_t)(e >> 8), dl = (uint8_t)e;
            r[2 * b] = (uint8_t)~(t[2 * b] & dh);
            r[2 * b + 1] = (uint8_t)~(t[2 * b + 1] & dl);
            w[2 * b] = (uint8_t)(t[2 * b] | ~dh);
            w[2 * b + 1] = (uint8_t)(t[2 * b + 1] | ~dl);
        }
    }
}

void epd_scan_step(epd_scan_t *s) {
    for (int y = 0; y < SSD1677_LH; y++) {
        s->last[y] = (uint8_t)(s->act[y] != 0); /* driven in this scan: its bits are swapped now */
        if (s->act[y] == 0) continue;
        uint8_t *d = s->drv + (size_t)y * SSD1677_LWB;
        for (int b = 0; b < SSD1677_LWB; b++) {
            for (uint8_t m = d[b]; m; m &= (uint8_t)(m - 1)) {
                int i = __builtin_ctz(m); /* lowest bit first; bit i = pixel 7-i */
                int x = b * 8 + 7 - i;
                unsigned c = cnt_get(s, y, x) - 1u;
                cnt_set(s, y, x, c);
                if (c == 0) {
                    d[b] &= (uint8_t)~(1u << i);
                    s->act[y]--;
                    s->live--;
                }
            }
        }
    }
}

int epd_scan_sync_runs(const epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]) {
    if (s->live != 0 || s->n_dirty == 0) return 0;
    return build_runs(s->dirty, runs);
}

void epd_scan_synced(epd_scan_t *s) {
    memset(s->dirty, 0, sizeof s->dirty);
    memset(s->last, 0, sizeof s->last);
    s->n_dirty = 0;
}

void epd_scan_cancel(epd_scan_t *s) {
    for (int y = 0; y < SSD1677_LH && s->live; y++) {
        if (s->act[y] == 0) continue;
        memset(s->drv + (size_t)y * SSD1677_LWB, 0, SSD1677_LWB);
        memset(s->cnt + (size_t)y * CNT_ROW, 0, CNT_ROW);
        s->live -= s->act[y];
        s->act[y] = 0;
    }
}
