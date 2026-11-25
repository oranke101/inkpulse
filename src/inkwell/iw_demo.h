/* iw_demo.h — INKWELL computer player (plan §15): follows the shortest tile path to the goal (keeping off holes and
 * walls) by steering the tilt towards the next tile's centre, with a wobble; now and then it slips towards a hole next to
 * its path, so it sometimes falls in (deliberately fallible, as STARFALL's, D34).
 * Pure C11; its own RNG, so a seed gives the same game. */
#ifndef IW_DEMO_H
#define IW_DEMO_H

#include <stdint.h>

#include "inkwell.h"

typedef struct {
    uint32_t rng;
    uint16_t stage;                   /* stage the distance map belongs to */
    uint8_t dist[IW_ROWS][IW_COLS];   /* tiles to the goal (255 = no way) */
    int16_t wob_x, wob_y;             /* current wobble, permille */
    uint32_t wob_until, tap_at;       /* game ticks */
    int8_t last_c, last_r;            /* tile the ball was in last tick */
    int8_t slip_c, slip_r;            /* hole aimed at during a slip */
    uint32_t slip_until;              /* game tick */
} iw_demo_t;

void iw_demo_init(iw_demo_t *d, uint32_t seed);
/* Sets in->tx, in->ty and in->tap for this tick (other fields left as they are). */
void iw_demo_input(iw_demo_t *d, const iw_game_t *g, iw_input_t *in);

#endif
