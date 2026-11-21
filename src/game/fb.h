/* fb.h — 400x240 1bpp framebuffer helpers for BREAKER (pure C, no target headers).
 *
 * Layout: row-major, stride FB_STRIDE bytes, bit value 1 = ink (black),
 * MSB of each byte = leftmost pixel.
 */
#ifndef BREAKER_FB_H
#define BREAKER_FB_H

#include <stdint.h>

#define FB_W 400
#define FB_H 240
#define FB_STRIDE (FB_W / 8)
#define FB_SIZE (FB_STRIDE * FB_H)

typedef struct {
    int16_t x, y, w, h;
} fb_rect_t;

void fb_clear(uint8_t *fb);
int fb_get(const uint8_t *fb, int x, int y);
/* Fill a rectangle, clipped to the screen. ink: 1 = black, 0 = white. */
void fb_fill_rect(uint8_t *fb, int x, int y, int w, int h, int ink);
/* Rectangle outline of thickness t (drawn inside x,y,w,h). */
void fb_frame_rect(uint8_t *fb, int x, int y, int w, int h, int t, int ink);

/* Built-in 5x7 font: digits, A-Z, space and - : ! . (others draw as blank).
 * Each glyph cell is 5*scale wide, 7*scale tall, advance 6*scale. */
#define FB_GLYPH_W 5
#define FB_GLYPH_H 7
#define FB_GLYPH_ADV 6
int fb_text_width(const char *s, int scale);
void fb_draw_text(uint8_t *fb, int x, int y, const char *s, int scale, int ink);

/* Compare two framebuffers and describe what changed as at most `max`
 * rectangles (max >= 1). Rows that differ are grouped into runs; runs are
 * merged across the smallest gaps until they fit. x extents are byte aligned
 * (multiples of 8 px), which is what a panel driver can use directly.
 * Every pixel outside the returned rectangles is identical in both buffers.
 * Returns the number of rectangles (0 = no change). */
int fb_dirty_rects(const uint8_t *prev, const uint8_t *cur, fb_rect_t *out, int max);

#endif
