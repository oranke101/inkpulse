/* bg.h — static background patterns for INKPULSE stages (pure C, no target headers).
 *
 * A pattern is a 16 x 16 px tile repeated over the playfield, anchored at screen (0, 0). Patterns never move, so on the
 * e-paper panel they cost no scan time; only the pattern pixels a moving object uncovers get redrawn. Keep them thin:
 * a tile may ink at most BG_MAX_INK of its 256 pixels (4 %) — denser backgrounds leave grey trails behind the ball
 * (docs/plan.md §12). */
#ifndef INKPULSE_BG_H
#define INKPULSE_BG_H

#include <stdint.h>

#define BG_TILE 16
#define BG_MAX_INK 10 /* of 256 pixels = 3.9 % */

typedef enum {
    BG_NONE,
    BG_DOTS,
    BG_CROSSES,
    BG_MASONRY,
    BG_DIAGONAL,
    BG_WAVES,
    BG_DIAMONDS,
    BG_RAIN,
    BG_CHEVRONS,
    BG_COUNT
} bg_pattern_t;

/* 1 if the pattern inks screen pixel (x, y), else 0. Unknown patterns are blank. */
int bg_pixel(int pattern, int x, int y);
/* Draw the pattern into rows y0 <= y < y1 across the whole width, replacing what was there. */
void bg_fill(uint8_t *fb, int pattern, int y0, int y1);
const char *bg_name(int pattern);

#endif
