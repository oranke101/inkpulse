#ifndef LOAD_SCENE_H
#define LOAD_SCENE_H

/* Synthetic display load for sizing a tap-only missile-defence game (STARFALL): meteors as 1-px lines growing from the top
 * towards the bottom, interceptor bursts as ring outlines growing in steps, and destroyed trails that erase from the tail.
 * Pure C (no target headers), shared by the PC scan-budget tool (targets/pc/scanload.c) and the device load test
 * (load_app.c, -DINKPULSE_APP=load), so both measure the same frames.
 *
 * - Lines: `lines` launchers each keep one line growing at `line_speed` px/s along its path, from a random x on y = 14 to a
 *   random x on y = 225. At launch 3 in 4 lines are given a random "hit" point (25..90 % of the path), mimicking play; the
 *   others reach the bottom. A line that is hit or reaches the bottom is dead and its launcher starts a new line at once.
 *   Initial launches are spread over the first 1.5 s.
 * - Dead trails: with erase_speed > 0 the tail runs after the head at erase_speed px/s until the trail is gone; with 0 the
 *   trail stays until the wave ends. A wave end is a game break with a factory full refresh, so one scene is one wave and
 *   kept trails never cost a scan.
 * - Rings: `rings` live at once, centred at random points in the upper 3/4 (y 20..180). Radius ring_r0, then + ring_step
 *   every ring_step_ms up to ring_rmax, held ring_hold_ms, then gone; a new ring starts at once elsewhere. Initial rings are
 *   staggered over one ring life.
 * - Deterministic for a seed: the state advances in fixed LOAD_SCENE_TICK_MS steps with integer math and its own PRNG, so
 *   the frame at time t does not depend on how often render is called. */

#include <stddef.h>
#include <stdint.h>

#include "fb.h"

#define LOAD_SCENE_TICK_MS 10
#define LOAD_SCENE_MAX_LINES 16 /* launchers */
#define LOAD_SCENE_MAX_RINGS 16
#define LOAD_SCENE_MAX_TRAILS 64 /* growing + erasing lines; an erasing trail that finds no slot is dropped at once */
#define LOAD_SCENE_TOP_Y 14
#define LOAD_SCENE_BOTTOM_Y 225

typedef struct {
    uint8_t lines;         /* growing lines at once (0..LOAD_SCENE_MAX_LINES) */
    uint16_t line_speed;   /* px/s along the path */
    uint8_t rings;         /* rings live at once (0..LOAD_SCENE_MAX_RINGS) */
    uint8_t ring_r0, ring_rmax, ring_step; /* radius steps (px) */
    uint16_t ring_step_ms, ring_hold_ms;
    uint16_t erase_speed;  /* px/s the tail of a dead trail follows; 0 = trails stay until the wave (scene) ends */
    uint32_t seed;
} load_scene_params_t;

typedef struct {
    int16_t x0, y0, x1, y1; /* full path */
    uint16_t len;           /* path length, px (integer sqrt) */
    uint16_t stop;          /* where the head stops (hit point or len), px */
    uint32_t born_ms, dead_ms;
    uint8_t state;          /* 0 = free, 1 = growing, 2 = erasing */
} load_scene_line_t;

typedef struct {
    load_scene_params_t p;
    uint32_t rng;
    uint32_t now_ms;                               /* simulated time (multiple of LOAD_SCENE_TICK_MS) */
    int8_t slot_line[LOAD_SCENE_MAX_LINES];        /* launcher -> growing line index, -1 = none */
    uint32_t slot_next_ms[LOAD_SCENE_MAX_LINES];   /* when a launcher without a line launches */
    load_scene_line_t ln[LOAD_SCENE_MAX_TRAILS];
    int16_t ring_x[LOAD_SCENE_MAX_RINGS], ring_y[LOAD_SCENE_MAX_RINGS];
    uint32_t ring_born[LOAD_SCENE_MAX_RINGS];
    uint32_t launched, hits, landed, rings_shown, dropped;
    uint8_t bg[FB_SIZE];                           /* kept trails (erase off) */
} load_scene_t;

/* Start a scene at time 0 (params are copied; counts above the maxima are clamped). */
void load_scene_init(load_scene_t *s, const load_scene_params_t *p);

/* Advance to t_ms (non-decreasing; an earlier t draws the current state) and draw the whole frame into fb (cleared first). */
void load_scene_render(load_scene_t *s, uint8_t *fb, uint32_t t_ms);

/* Scene number "S<n>" at the top-left corner (static text above the line starts). */
void load_scene_draw_label(uint8_t *fb, int n);

/* One-line description, e.g. "L8 v20 R4 r4-16/3/150+300 erase60". Returns snprintf's result. */
int load_scene_describe(const load_scene_params_t *p, char *buf, size_t n);

/* The scene matrix run by both tools. */
extern const load_scene_params_t load_scene_matrix[];
extern const int load_scene_matrix_n;
#define LOAD_SCENE_SECONDS 25 /* per scene, after the factory full refresh */

#endif /* LOAD_SCENE_H */
