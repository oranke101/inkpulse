/* sf_demo.h — a computer player for STARFALL, for the unattended demo (pure C11, no target headers).
 *
 * Call sf_demo_input() once before every sf_step() instead of reading touch. It picks the most threatening meteor that no
 * shell or ring already covers (soonest to land on a standing dome or tower), aims where that meteor will be when a shell
 * from the nearer tower gets there and its ring has grown, and taps. It is good but not perfect: it waits a human-like
 * reaction time between shots, lets each meteor come down to a height of its own (rows 70–150) before firing, aims with a
 * small error and one shot in four a big one, and leaves about one meteor in ten alone — so domes do fall and a viewer
 * sees what happens when things go bad.
 * Deterministic: its own xorshift state, seeded once. Pair with auto_start in the tuning. */
#ifndef SF_DEMO_H
#define SF_DEMO_H

#include <stdint.h>

#include "starfall.h"

typedef struct {
    uint32_t rng;
    uint32_t seed;      /* fixed per game: which meteors it lets through and how low it lets each come */
    uint32_t next_tick; /* game tick of the next possible shot */
} sf_demo_t;

void sf_demo_init(sf_demo_t *d, uint32_t seed);
void sf_demo_input(sf_demo_t *d, const sf_game_t *g, sf_input_t *in);

/* Where meteor m's head will be after dt ticks (clamped to its target). Exposed for tests. */
void sf_meteor_predict(const sf_meteor_t *m, uint32_t dt, int *x, int *y);

#endif
