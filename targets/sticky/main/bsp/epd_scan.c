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
    uint32_t changed = 0;
    for (int y = y0; y < y1; y++) {
        const uint8_t *n0 = rows + (size_t)(y - y0) * 2 * SSD1677_WB, *n1 = n0 + SSD1677_WB;
        uint8_t *o0 = shown + (size_t)y * 2 * SSD1677_WB, *o1 = o0 + SSD1677_WB;
        uint8_t *d = s->drv + (size_t)y * SSD1677_LWB;
        for (int b = 0; b < SSD1677_LWB; b++) {
            uint8_t h = (uint8_t)((n0[2 * b] ^ o0[2 * b]) | (n1[2 * b] ^ o1[2 * b])); /* either of the two vertical rows */
            uint8_t l = (uint8_t)((n0[2 * b + 1] ^ o0[2 * b + 1]) | (n1[2 * b + 1] ^ o1[2 * b + 1]));
            if ((h | l) == 0) continue;
            uint8_t ch = squeeze(h, l);
            for (int i = 0; i < 8; i++) {
                uint8_t m = (uint8_t)(0x80u >> i);
                if (!(ch & m)) continue;
                /* A logical pixel has two colours, so a change is a reversal: the pixel goes back exactly as far as it went
                 * towards the old target (budget - counter pulses), keeping black and white pulses equal. Settled (0) ->
                 * budget; armed but not yet driven (budget) -> 0, it simply stops. */
                unsigned old = cnt_get(s, y, b * 8 + i), c = s->budget - old;
                cnt_set(s, y, b * 8 + i, c);
                if (old == 0) d[b] |= m, s->act[y]++, s->live++;
                else if (c == 0) d[b] &= (uint8_t)~m, s->act[y]--, s->live--;
                changed++;
            }
        }
        memcpy(o0, n0, 2 * SSD1677_WB);
    }
    return changed;
}

bool epd_scan_active(const epd_scan_t *s) { return s->live != 0; }

static bool span_empty(epd_scan_span_t sp) { return sp.x1 <= sp.x0; }

static epd_scan_span_t span_union(epd_scan_span_t a, epd_scan_span_t b) {
    if (span_empty(a)) return b;
    if (span_empty(b)) return a;
    return (epd_scan_span_t){a.x0 < b.x0 ? a.x0 : b.x0, a.x1 > b.x1 ? a.x1 : b.x1};
}

/* Bytes of row y with drive bits (empty when the row has none) */
static epd_scan_span_t drv_span(const epd_scan_t *s, int y) {
    epd_scan_span_t sp = {0, 0};
    if (s->act[y] == 0) return sp;
    const uint8_t *d = s->drv + (size_t)y * SSD1677_LWB;
    int b0 = 0, b1 = SSD1677_LWB;
    while (b0 < b1 && d[b0] == 0) b0++;
    while (b1 > b0 && d[b1 - 1] == 0) b1--;
    sp.x0 = (uint8_t)b0;
    sp.x1 = (uint8_t)b1;
    return sp;
}

/* Rows with a non-empty span -> runs sorted by row; row gaps of at most EPD_SCAN_MERGE_GAP rows are joined, then the smallest
 * gaps until at most EPD_SCAN_MAX_RUNS remain. A run's byte range is the union of its rows' spans. Joined rows and bytes get
 * written too: safe both for scans (a byte with no driven pixel is RED = BW = 1) and for syncs (writing the picture where it
 * already is). */
static int build_runs(const epd_scan_span_t *sp, epd_scan_run_t out[EPD_SCAN_MAX_RUNS]) {
    epd_scan_run_t tmp[SSD1677_LH / 2 + 1];
    int n = 0;
    for (int y = 0; y < SSD1677_LH;) {
        if (span_empty(sp[y])) {
            y++;
            continue;
        }
        int y0 = y;
        epd_scan_span_t u = {0, 0};
        while (y < SSD1677_LH && !span_empty(sp[y])) u = span_union(u, sp[y++]);
        if (n > 0 && y0 - tmp[n - 1].y1 <= EPD_SCAN_MERGE_GAP) {
            tmp[n - 1].y1 = (int16_t)y;
            if (u.x0 < tmp[n - 1].x0) tmp[n - 1].x0 = u.x0;
            if (u.x1 > tmp[n - 1].x1) tmp[n - 1].x1 = u.x1;
        } else {
            tmp[n++] = (epd_scan_run_t){(int16_t)y0, (int16_t)y, u.x0, u.x1};
        }
    }
    while (n > EPD_SCAN_MAX_RUNS) {
        int best = 0;
        for (int i = 1; i + 1 < n; i++)
            if (tmp[i + 1].y0 - tmp[i].y1 < tmp[best + 1].y0 - tmp[best].y1) best = i;
        tmp[best].y1 = tmp[best + 1].y1;
        if (tmp[best + 1].x0 < tmp[best].x0) tmp[best].x0 = tmp[best + 1].x0;
        if (tmp[best + 1].x1 > tmp[best].x1) tmp[best].x1 = tmp[best + 1].x1;
        memmove(&tmp[best + 1], &tmp[best + 2], (size_t)(n - best - 2) * sizeof tmp[0]);
        n--;
    }
    memcpy(out, tmp, (size_t)n * sizeof tmp[0]);
    return n;
}

int epd_scan_plan(epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]) {
    if (s->live == 0) return 0;
    epd_scan_span_t sel[SSD1677_LH];
    for (int y = 0; y < SSD1677_LH; y++) sel[y] = span_union(drv_span(s, y), s->last[y]);
    int n = build_runs(sel, runs);
    for (int i = 0; i < n; i++) {
        epd_scan_span_t w = {(uint8_t)runs[i].x0, (uint8_t)runs[i].x1};
        for (int y = runs[i].y0; y < runs[i].y1; y++) {
            if (span_empty(s->dirty[y])) s->n_dirty++;
            s->dirty[y] = span_union(s->dirty[y], w);
        }
    }
    return n;
}

void epd_scan_masks(const epd_scan_t *s, const uint8_t *shown, const epd_scan_run_t *run, uint8_t *red, uint8_t *bw) {
    const int x0 = run->x0, pitch = 2 * (run->x1 - run->x0); /* packed output row: panel bytes [2*x0, 2*x1) */
    for (int py = 2 * run->y0; py < 2 * run->y1; py++) {
        const uint8_t *t = shown + (size_t)py * SSD1677_WB + 2 * x0;
        const uint8_t *d = s->drv + (size_t)(py / 2) * SSD1677_LWB + x0;
        uint8_t *r = red + (size_t)(py - 2 * run->y0) * pitch, *w = bw + (size_t)(py - 2 * run->y0) * pitch;
        if (s->act[py / 2] == 0) { /* row with no driven pixel: 1 on both planes */
            memset(r, 0xFF, (size_t)pitch);
            memset(w, 0xFF, (size_t)pitch);
            continue;
        }
        for (int b = 0; b < run->x1 - x0; b++) {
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
        s->last[y] = drv_span(s, y); /* driven in this scan: its bits are swapped now */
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
