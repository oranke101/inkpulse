/* fb.c — 1bpp framebuffer drawing, font and dirty-rectangle diff for INKPULSE. */
#include "fb.h"

#include <string.h>

void fb_clear(uint8_t *fb) { memset(fb, 0, FB_SIZE); }

int fb_get(const uint8_t *fb, int x, int y) {
    if (x < 0 || y < 0 || x >= FB_W || y >= FB_H)
        return 0;
    return (fb[y * FB_STRIDE + (x >> 3)] >> (7 - (x & 7))) & 1;
}

void fb_fill_rect(uint8_t *fb, int x, int y, int w, int h, int ink) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > FB_W ? FB_W : x + w; /* exclusive */
    int y1 = y + h > FB_H ? FB_H : y + h;
    if (x0 >= x1 || y0 >= y1)
        return;
    /* Per row: a masked first byte, whole middle bytes, a masked last byte (one masked byte if the span fits in it). */
    int b0 = x0 >> 3, b1 = (x1 - 1) >> 3;
    uint8_t m0 = (uint8_t)(0xFFu >> (x0 & 7));
    uint8_t m1 = (uint8_t)(0xFFu << (7 - ((x1 - 1) & 7)));
    if (b0 == b1)
        m0 &= m1;
    uint8_t fill = ink ? 0xFF : 0x00;
    for (int yy = y0; yy < y1; yy++) {
        uint8_t *row = fb + yy * FB_STRIDE;
        row[b0] = ink ? (uint8_t)(row[b0] | m0) : (uint8_t)(row[b0] & ~m0);
        if (b1 > b0) {
            memset(row + b0 + 1, fill, (size_t)(b1 - b0 - 1));
            row[b1] = ink ? (uint8_t)(row[b1] | m1) : (uint8_t)(row[b1] & ~m1);
        }
    }
}

void fb_frame_rect(uint8_t *fb, int x, int y, int w, int h, int t, int ink) {
    fb_fill_rect(fb, x, y, w, t, ink);
    fb_fill_rect(fb, x, y + h - t, w, t, ink);
    fb_fill_rect(fb, x, y + t, t, h - 2 * t, ink);
    fb_fill_rect(fb, x + w - t, y + t, t, h - 2 * t, ink);
}

static void put(uint8_t *fb, int x, int y, int ink) {
    if (x < 0 || y < 0 || x >= FB_W || y >= FB_H)
        return;
    uint8_t bit = (uint8_t)(0x80u >> (x & 7));
    if (ink)
        fb[y * FB_STRIDE + (x >> 3)] |= bit;
    else
        fb[y * FB_STRIDE + (x >> 3)] &= (uint8_t)~bit;
}

static int iabs(int v) { return v < 0 ? -v : v; }

/* round(a / n) for n > 0, halves away from zero. */
static int div_round(int a, int n) { return a >= 0 ? (a + n / 2) / n : -((-a + n / 2) / n); }

int fb_line_steps(int x0, int y0, int x1, int y1) {
    int dx = iabs(x1 - x0), dy = iabs(y1 - y0);
    return dx > dy ? dx : dy;
}

void fb_line_point(int x0, int y0, int x1, int y1, int i, int *x, int *y) {
    int n = fb_line_steps(x0, y0, x1, y1);
    if (n == 0) {
        *x = x0, *y = y0;
        return;
    }
    *x = x0 + div_round((x1 - x0) * i, n);
    *y = y0 + div_round((y1 - y0) * i, n);
}

void fb_line_part(uint8_t *fb, int x0, int y0, int x1, int y1, int from, int to, int ink) {
    int n = fb_line_steps(x0, y0, x1, y1);
    if (from < 0)
        from = 0;
    if (to > n)
        to = n;
    for (int i = from; i <= to; i++) {
        int x, y;
        fb_line_point(x0, y0, x1, y1, i, &x, &y);
        put(fb, x, y, ink);
    }
}

void fb_line(uint8_t *fb, int x0, int y0, int x1, int y1, int ink) { fb_line_part(fb, x0, y0, x1, y1, 0, 1 << 30, ink); }

void fb_circle(uint8_t *fb, int cx, int cy, int r, int t, int ink) {
    if (r < 0 || t <= 0)
        return;
    const int outer = r * r + r;                              /* d < r + 1/2 */
    const int ri = r - t, inner = ri < 0 ? -1 : ri * ri + ri; /* d < ri + 1/2 is the hole */
    int y0 = cy - r < 0 ? 0 : cy - r, y1 = cy + r >= FB_H ? FB_H - 1 : cy + r;
    int x0 = cx - r < 0 ? 0 : cx - r, x1 = cx + r >= FB_W ? FB_W - 1 : cx + r;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (d <= outer && d > inner)
                put(fb, x, y, ink);
        }
}

/* 5x7 glyphs, one byte per row, bit 4 = leftmost column. Drawn for INKPULSE. */
static const uint8_t k_digits[10][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* 0 */
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 1 */
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, /* 2 */
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, /* 3 */
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* 4 */
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* 5 */
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, /* 6 */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* 7 */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* 8 */
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, /* 9 */
};

static const uint8_t k_letters[26][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* A */
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, /* B */
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, /* C */
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, /* D */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, /* E */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, /* F */
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, /* G */
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* H */
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* I */
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* J */
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, /* K */
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, /* L */
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, /* M */
    {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}, /* N */
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* O */
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, /* P */
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, /* Q */
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, /* R */
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, /* S */
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* T */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* U */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* V */
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, /* W */
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, /* X */
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, /* Y */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, /* Z */
};

static const uint8_t k_dash[7] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
static const uint8_t k_colon[7] = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00};
static const uint8_t k_bang[7] = {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
static const uint8_t k_dot[7] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
static const uint8_t k_at[7] = {0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0F};
static const uint8_t k_slash[7] = {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10};

static const uint8_t *glyph_for(char c) {
    if (c >= '0' && c <= '9')
        return k_digits[c - '0'];
    if (c >= 'A' && c <= 'Z')
        return k_letters[c - 'A'];
    if (c >= 'a' && c <= 'z')
        return k_letters[c - 'a'];
    switch (c) {
    case '-':
        return k_dash;
    case ':':
        return k_colon;
    case '!':
        return k_bang;
    case '.':
        return k_dot;
    case '@':
        return k_at;
    case '/':
        return k_slash;
    default:
        return NULL;
    }
}

int fb_text_width(const char *s, int scale) {
    int n = (int)strlen(s);
    if (n == 0)
        return 0;
    return (n * FB_GLYPH_ADV - (FB_GLYPH_ADV - FB_GLYPH_W)) * scale;
}

void fb_draw_text(uint8_t *fb, int x, int y, const char *s, int scale, int ink) {
    for (; *s; s++, x += FB_GLYPH_ADV * scale) {
        const uint8_t *g = glyph_for(*s);
        if (!g)
            continue;
        for (int r = 0; r < FB_GLYPH_H; r++)
            for (int c = 0; c < FB_GLYPH_W; c++)
                if (g[r] & (0x10 >> c))
                    fb_fill_rect(fb, x + c * scale, y + r * scale, scale, scale, ink);
    }
}

int fb_dirty_rects(const uint8_t *prev, const uint8_t *cur, fb_rect_t *out, int max) {
    /* Per-row changed byte range; runs of changed rows become rectangles. */
    int n = 0;
    if (max < 1)
        return 0;
    for (int y = 0; y < FB_H; y++) {
        const uint8_t *a = prev + y * FB_STRIDE;
        const uint8_t *b = cur + y * FB_STRIDE;
        if (memcmp(a, b, FB_STRIDE) == 0)
            continue; /* most rows are unchanged */
        int lo = 0, hi = FB_STRIDE - 1;
        while (a[lo] == b[lo])
            lo++;
        while (a[hi] == b[hi])
            hi--;
        int x0 = lo * 8, x1 = (hi + 1) * 8;
        if (n > 0 && out[n - 1].y + out[n - 1].h == y) {
            /* Extend the current run. */
            fb_rect_t *r = &out[n - 1];
            int rx1 = r->x + r->w;
            if (x0 < r->x)
                r->x = (int16_t)x0;
            if (x1 > rx1)
                rx1 = x1;
            r->w = (int16_t)(rx1 - r->x);
            r->h++;
            continue;
        }
        if (n == max) {
            /* Out of slots: merge the pair with the smallest vertical gap
             * (the new run counts as the last element). */
            fb_rect_t nr = {(int16_t)x0, (int16_t)y, (int16_t)(x1 - x0), 1};
            int best = n - 1, best_gap = y - (out[n - 1].y + out[n - 1].h);
            for (int i = 0; i + 1 < n; i++) {
                int gap = out[i + 1].y - (out[i].y + out[i].h);
                if (gap < best_gap) {
                    best_gap = gap;
                    best = i;
                }
            }
            fb_rect_t *a2 = &out[best];
            const fb_rect_t *b2 = best + 1 < n ? &out[best + 1] : &nr;
            int ux0 = a2->x < b2->x ? a2->x : b2->x;
            int ux1 = a2->x + a2->w > b2->x + b2->w ? a2->x + a2->w : b2->x + b2->w;
            a2->x = (int16_t)ux0;
            a2->w = (int16_t)(ux1 - ux0);
            a2->h = (int16_t)(b2->y + b2->h - a2->y);
            if (best + 1 < n) {
                for (int i = best + 1; i + 1 < n; i++)
                    out[i] = out[i + 1];
                out[n - 1] = nr;
            }
            continue;
        }
        out[n].x = (int16_t)x0;
        out[n].y = (int16_t)y;
        out[n].w = (int16_t)(x1 - x0);
        out[n].h = 1;
        n++;
    }
    return n;
}
