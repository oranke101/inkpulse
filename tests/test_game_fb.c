/* test_game_fb.c — lines and rings in fb.c: exact pixels, parts equal the whole, clipping at every edge and corner. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "credit.h"
#include "notice.h"
#include "fb.h"

#include "test_game_util.h"

static uint8_t a[FB_SIZE], b[FB_SIZE];

static int count_ink(const uint8_t *fb) {
    int n = 0;
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++)
            n += fb_get(fb, x, y);
    return n;
}

static void test_line_basic(void) {
    fb_clear(a);
    fb_line(a, 10, 10, 10, 10, 1); /* a point */
    CHECK(count_ink(a) == 1 && fb_get(a, 10, 10));
    fb_clear(a);
    fb_line(a, 5, 7, 25, 7, 1); /* horizontal, both ends */
    CHECK(count_ink(a) == 21 && fb_get(a, 5, 7) && fb_get(a, 25, 7) && !fb_get(a, 26, 7));
    fb_clear(a);
    fb_line(a, 30, 40, 30, 20, 1); /* vertical, drawn upwards */
    CHECK(count_ink(a) == 21 && fb_get(a, 30, 20) && fb_get(a, 30, 40));
    fb_clear(a);
    fb_line(a, 0, 0, 9, 9, 1); /* diagonal */
    CHECK(count_ink(a) == 10);
    for (int i = 0; i < 10; i++)
        CHECK(fb_get(a, i, i));
    /* One pixel per step, every step 8-connected to the previous one. */
    for (int k = 0; k < 200; k++) {
        int x0 = rand() % FB_W, y0 = rand() % FB_H, x1 = rand() % FB_W, y1 = rand() % FB_H;
        int n = fb_line_steps(x0, y0, x1, y1), px = x0, py = y0;
        for (int i = 0; i <= n; i++) {
            int x, y;
            fb_line_point(x0, y0, x1, y1, i, &x, &y);
            CHECK(abs(x - px) <= 1 && abs(y - py) <= 1);
            px = x, py = y;
        }
        CHECK(px == x1 && py == y1);
        fb_clear(a);
        fb_line(a, x0, y0, x1, y1, 1);
        CHECK(count_ink(a) == n + 1);
        fb_line(a, x0, y0, x1, y1, 0); /* erasing redraws exactly the same pixels */
        CHECK(count_ink(a) == 0);
    }
}

/* A line drawn in parts (as a growing trail does) equals the whole line; a reversed line may differ only at ties, so
 * parts always use the same direction. */
static void test_line_parts_equal_whole(void) {
    for (int k = 0; k < 200; k++) {
        int x0 = rand() % FB_W, y0 = rand() % FB_H, x1 = rand() % FB_W, y1 = rand() % FB_H;
        int n = fb_line_steps(x0, y0, x1, y1);
        fb_clear(a);
        fb_line(a, x0, y0, x1, y1, 1);
        fb_clear(b);
        for (int from = 0; from <= n; from += 7)
            fb_line_part(b, x0, y0, x1, y1, from, from + 6, 1);
        CHECK(memcmp(a, b, FB_SIZE) == 0);
        /* Clamping: out-of-range steps draw nothing extra. */
        fb_clear(b);
        fb_line_part(b, x0, y0, x1, y1, -100, n + 100, 1);
        CHECK(memcmp(a, b, FB_SIZE) == 0);
        fb_clear(b);
        fb_line_part(b, x0, y0, x1, y1, n + 1, n + 9, 1);
        fb_line_part(b, x0, y0, x1, y1, 5, 4, 1);
        CHECK(count_ink(b) == 0);
    }
}

/* Lines through and beyond every edge and corner: no write outside the buffer (ASan/valgrind would flag it; here the
 * buffer is surrounded by guard bytes), and the on-screen part is drawn. */
static void test_line_clipping(void) {
    static uint8_t guarded[FB_SIZE + 64];
    uint8_t *fb = guarded + 32;
    static const int pts[][4] = {
        {-50, -50, 450, 290}, {450, -50, -50, 290}, {-1, 0, 400, 0}, {0, -1, 0, 240}, {399, -10, 399, 250},
        {-10, 239, 410, 239}, {0, 0, -5, -5},       {399, 239, 405, 245}, {400, 240, 500, 300}, {-1, -1, -1, -1},
        {399, 0, 400, 0},     {0, 239, 0, 240},
    };
    for (size_t k = 0; k < sizeof pts / sizeof pts[0]; k++) {
        memset(guarded, 0xA5, sizeof guarded);
        fb_clear(fb);
        fb_line(fb, pts[k][0], pts[k][1], pts[k][2], pts[k][3], 1);
        for (int i = 0; i < 32; i++)
            CHECK(guarded[i] == 0xA5 && guarded[FB_SIZE + 32 + i] == 0xA5);
    }
    fb_clear(a);
    fb_line(a, -50, -50, 450, 290, 1); /* passes through (0,0)…(240,240)-ish: corner pixel reached */
    CHECK(count_ink(a) > 0);
    fb_clear(a);
    fb_line(a, -1, 0, 400, 0, 1); /* top edge: x 0..399 all drawn, nothing else */
    CHECK(count_ink(a) == FB_W);
    fb_clear(a);
    fb_line(a, 399, -10, 399, 250, 1); /* right edge column */
    CHECK(count_ink(a) == FB_H && fb_get(a, 399, 0) && fb_get(a, 399, 239));
    fb_clear(a);
    fb_line(a, 399, 239, 405, 245, 1); /* only the bottom-right corner pixel is on screen */
    CHECK(count_ink(a) == 1 && fb_get(a, FB_W - 1, FB_H - 1));
    fb_clear(a);
    fb_line(a, 400, 240, 500, 300, 1); /* max+1: fully off screen */
    CHECK(count_ink(a) == 0);
}

static void test_circle_shape(void) {
    fb_clear(a);
    fb_circle(a, 50, 50, 0, 1, 1);
    CHECK(count_ink(a) == 1 && fb_get(a, 50, 50));
    fb_clear(a);
    fb_circle(a, 50, 50, -1, 1, 1);
    fb_circle(a, 50, 50, 5, 0, 1);
    CHECK(count_ink(a) == 0);
    for (int r = 1; r <= 30; r++)
        for (int t = 1; t <= 3; t++) {
            fb_clear(a);
            fb_circle(a, 100, 100, r, t, 1);
            /* Extremes at exactly r, nothing beyond, hole in the middle (unless filled). */
            CHECK(fb_get(a, 100 + r, 100) && fb_get(a, 100 - r, 100) && fb_get(a, 100, 100 + r) && fb_get(a, 100, 100 - r));
            CHECK(!fb_get(a, 101 + r, 100) && !fb_get(a, 100, 99 - r));
            CHECK(fb_get(a, 100, 100) == (t > r));
            /* Eight-fold symmetric. */
            for (int dy = -r; dy <= r; dy++)
                for (int dx = -r; dx <= r; dx++) {
                    int v = fb_get(a, 100 + dx, 100 + dy);
                    CHECK(v == fb_get(a, 100 - dx, 100 + dy) && v == fb_get(a, 100 + dy, 100 + dx));
                }
            /* Closed ring: every column within the radius has ink at its top. */
            for (int dx = -r; dx <= r; dx++) {
                int found = 0;
                for (int dy = -r; dy <= 0 && !found; dy++)
                    found = fb_get(a, 100 + dx, 100 + dy);
                CHECK(found);
            }
            /* Erase with the same call leaves nothing. */
            fb_circle(a, 100, 100, r, t, 0);
            CHECK(count_ink(a) == 0);
        }
    /* Ring of thickness t is the filled disc minus the disc of radius r-t. */
    fb_clear(a);
    fb_circle(a, 60, 60, 12, 3, 1);
    fb_clear(b);
    fb_circle(b, 60, 60, 12, 13, 1);
    fb_circle(b, 60, 60, 9, 10, 0);
    CHECK(memcmp(a, b, FB_SIZE) == 0);
}

static void test_circle_clipping(void) {
    static uint8_t guarded[FB_SIZE + 64];
    uint8_t *fb = guarded + 32;
    static const int c[][2] = {{0, 0}, {399, 0}, {0, 239}, {399, 239}, {200, 0}, {200, 239}, {0, 120}, {399, 120},
                               {-1, -1}, {400, 240}, {-20, 120}, {420, 120}};
    for (size_t k = 0; k < sizeof c / sizeof c[0]; k++) {
        memset(guarded, 0xA5, sizeof guarded);
        fb_clear(fb);
        fb_circle(fb, c[k][0], c[k][1], 16, 2, 1);
        for (int i = 0; i < 32; i++)
            CHECK(guarded[i] == 0xA5 && guarded[FB_SIZE + 32 + i] == 0xA5);
    }
    /* Centre on a corner: the quarter on screen matches the same quarter of an unclipped ring. */
    fb_clear(a);
    fb_circle(a, 0, 0, 16, 2, 1);
    fb_clear(b);
    fb_circle(b, 100, 100, 16, 2, 1);
    for (int y = 0; y <= 16; y++)
        for (int x = 0; x <= 16; x++)
            CHECK(fb_get(a, x, y) == fb_get(b, 100 + x, 100 + y));
    fb_clear(a);
    fb_circle(a, FB_W - 1, FB_H - 1, 16, 2, 1);
    for (int y = 0; y <= 16; y++)
        for (int x = 0; x <= 16; x++)
            CHECK(fb_get(a, FB_W - 1 - x, FB_H - 1 - y) == fb_get(b, 100 - x, 100 - y));
    /* max+1 beyond the edge by more than r: nothing. */
    fb_clear(a);
    fb_circle(a, FB_W + 17, 100, 16, 2, 1);
    fb_circle(a, 100, -17, 16, 2, 1);
    CHECK(count_ink(a) == 0);
    /* Just touching: r away from the edge, only the extreme pixel on screen. */
    fb_clear(a);
    fb_circle(a, FB_W + 15, 100, 16, 1, 1);
    CHECK(fb_get(a, FB_W - 1, 100) && count_ink(a) >= 1);
}

/* Every character of the credit line has a glyph (the font skips unknown ones silently), '@' as drawn. */
static void test_credit_glyphs(void) {
    static const uint8_t at[FB_GLYPH_H] = {0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0F};
    memset(a, 0, sizeof a);
    fb_draw_text(a, 0, 0, "@", 1, 1);
    for (int r = 0; r < FB_GLYPH_H; r++)
        for (int c = 0; c < FB_GLYPH_W; c++)
            CHECK(fb_get(a, c, r) == ((at[r] & (0x10 >> c)) != 0));
    const char *credit = APP_CREDIT;
    for (const char *p = credit; *p; p++) {
        if (*p == ' ')
            continue;
        char one[2] = {*p, 0};
        memset(a, 0, sizeof a);
        fb_draw_text(a, 0, 0, one, 1, 1);
        CHECKF(count_ink(a) > 0, "no glyph for '%c'", *p);
    }
}

/* fb_fill_rect equals a pixel-by-pixel reference at byte boundaries and every edge, on both ink values and over a
 * random background (so bits outside the rectangle must survive). */
static void test_fill_rect_reference(void) {
    static const int xs[] = {-9, -1, 0, 1, 7, 8, 9, 15, 16, 200, 391, 392, 399, 400};
    static const int ws[] = {-1, 0, 1, 2, 7, 8, 9, 16, 17, 33, 401};
    static const int ys[] = {-2, 0, 5, 239, 240};
    static const int hs[] = {0, 1, 3, 241};
    for (int ink = 0; ink <= 1; ink++)
        for (unsigned i = 0; i < sizeof xs / sizeof xs[0]; i++)
            for (unsigned j = 0; j < sizeof ws / sizeof ws[0]; j++)
                for (unsigned k = 0; k < sizeof ys / sizeof ys[0]; k++)
                    for (unsigned m = 0; m < sizeof hs / sizeof hs[0]; m++) {
                        for (int n = 0; n < FB_SIZE; n++)
                            a[n] = (uint8_t)(n * 37 + 11);
                        memcpy(b, a, FB_SIZE);
                        int x = xs[i], w = ws[j], y = ys[k], h = hs[m];
                        fb_fill_rect(a, x, y, w, h, ink);
                        for (int yy = y; yy < y + h; yy++)
                            for (int xx = x; xx < x + w; xx++) {
                                if (xx < 0 || yy < 0 || xx >= FB_W || yy >= FB_H)
                                    continue;
                                uint8_t bit = (uint8_t)(0x80u >> (xx & 7));
                                if (ink)
                                    b[yy * FB_STRIDE + (xx >> 3)] |= bit;
                                else
                                    b[yy * FB_STRIDE + (xx >> 3)] &= (uint8_t)~bit;
                            }
                        CHECKF(memcmp(a, b, FB_SIZE) == 0, "fill_rect x=%d y=%d w=%d h=%d ink=%d", x, y, w, h, ink);
                    }
}

/* The SSD2677 notice (targets/sticky/main/notice.c, D48): every character has a glyph (a missing one would leave a hole in
 * the restore link), every line fits the screen with a margin, lines stay on screen and do not overlap. */
static void test_notice_layout(void) {
    int n = 0;
    const notice_line_t *l = notice_lines(&n);
    CHECK(n > 0);
    int prev_bottom = -1;
    for (int i = 0; i < n; i++) {
        CHECKF(fb_text_width(l[i].text, l[i].scale) <= FB_W - 8, "line %d too wide: %s", i, l[i].text);
        CHECKF(l[i].y > prev_bottom, "line %d overlaps the one above", i);
        prev_bottom = l[i].y + FB_GLYPH_H * l[i].scale;
        CHECKF(prev_bottom <= FB_H, "line %d below the screen", i);
        for (const char *p = l[i].text; *p; p++) {
            if (*p == ' ')
                continue;
            char one[2] = {*p, 0};
            memset(a, 0, sizeof a);
            fb_draw_text(a, 0, 0, one, 1, 1);
            CHECKF(count_ink(a) > 0, "no glyph for '%c' in: %s", *p, l[i].text);
        }
    }
    memset(a, 0xFF, sizeof a);
    notice_draw(a); /* clears first */
    CHECK(count_ink(a) > 0 && count_ink(a) < FB_W * FB_H / 4);
}

int main(void) {
    srand(1234);
    test_fill_rect_reference();
    test_line_basic();
    test_line_parts_equal_whole();
    test_line_clipping();
    test_circle_shape();
    test_circle_clipping();
    test_credit_glyphs();
    test_notice_layout();
    return test_summary("test_game_fb");
}
