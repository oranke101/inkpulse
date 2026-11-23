/* demo.h — a computer player for INKPULSE, for an unattended demo on the device (pure C11, no target headers).
 *
 * Call game_demo_input() once before every game_step() instead of reading touch/keys. It
 *  - launches a while after READY appears, restarts a while after GAME OVER and starts the next lap after ALL CLEAR,
 *  - moves the paddle to where the nearest descending ball will cross the paddle row (wall bounces included), meeting it
 *    with the paddle's left part, middle and right part in turn (a new zone at every paddle hit, small jitter), so the
 *    balls fan out in both directions; after GAME_DEMO_STALL_MS without hitting a brick it aims the bounce at one of the
 *    remaining bricks instead, a different one after each paddle hit (IMG_4104: with one fixed aim, 3 balls looped
 *    forever past the last bricks, top left),
 *  - goes for a falling item first when it can get there well before the next ball,
 *  - with the shooter active, stands with a shot lane under the nearest column that still has bricks whenever the next
 *    ball leaves time, and fires only when a shot would go up under a brick,
 *  - never aims or shoots at unbreakable bricks (a column whose lowest brick is unbreakable is shielded from shots).
 * Deterministic: its own xorshift state, seeded once. Pair with game_demo_tuning() (items at 1/2, in turn) so the
 * demo shows items often. */
#ifndef INKPULSE_DEMO_H
#define INKPULSE_DEMO_H

#include <stdint.h>

#include "game.h"

#define GAME_DEMO_LAUNCH_MS 1200  /* READY → launch */
#define GAME_DEMO_RESTART_MS 4000 /* GAME OVER → new game, ALL CLEAR → next lap */
#define GAME_DEMO_FIRE_MS 250     /* fire cadence while the shooter is active */
#define GAME_DEMO_STALL_MS 15000  /* no brick hit for this long → aim at the remaining bricks */
#define GAME_DEMO_SHOOT_MARGIN_MS 400 /* shooter: leave a lane only if it can be back under the next ball with this to spare */

typedef struct {
    uint32_t rng;
    uint32_t wait;     /* ticks spent in the current READY/OVER state, or since the last fire */
    uint32_t quiet;    /* play ticks since a brick was last hit */
    int32_t jitter;    /* small random part of the aim, 1/256 px, picked at each paddle hit */
    uint8_t zone;      /* 0 = meet with the left part, 1 = middle, 2 = right part; advances at each paddle hit */
    uint8_t pick;      /* which remaining brick a stalled demo aims at; advances at each paddle hit */
    uint8_t last_state;
} game_demo_t;

void game_demo_init(game_demo_t *d, uint32_t seed);
void game_demo_input(game_demo_t *d, const game_t *g, game_input_t *in);

#endif
