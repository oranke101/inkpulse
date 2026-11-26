/* iw_demo.c — INKWELL computer player. See iw_demo.h. */
#include "iw_demo.h"
#include "util.h"

#include <string.h>

#define CRUISE 60     /* px/s along the path */
#define GAIN 60       /* permille of tilt per px/s of speed error */
#define TAP_DELAY 500 /* ms before it taps at READY / OVER (the device shows its hint after ~2.3 s anyway) */
#ifndef IW_DEMO_SLIP_ONE_IN
#define IW_DEMO_SLIP_ONE_IN 40 /* entering a tile next to a hole: one in this many aims at the hole for a moment */
#endif
#define SLIP_MS 700
#define WOBBLE 300    /* permille, the size of the wobble */

static const int k_dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

static uint32_t rnd(iw_demo_t *d) { return xorshift32(&d->rng); }

void iw_demo_init(iw_demo_t *d, uint32_t seed) {
    memset(d, 0, sizeof *d);
    d->rng = seed | 1u;
}

static bool passable(int stage, int c, int r) {
    const char t = iw_tile(stage, c, r);
    return t != '#' && t != 'O';
}

static void map_stage(iw_demo_t *d, int stage) {
    memset(d->dist, 255, sizeof d->dist);
    _Static_assert(IW_ROWS * IW_COLS <= 256, "tile index must fit the byte queue");
    uint8_t q[IW_ROWS * IW_COLS]; /* tile r * IW_COLS + c; each tile is queued at most once */
    int head = 0, tail = 0;
    for (int r = 0; r < IW_ROWS; r++)
        for (int c = 0; c < IW_COLS; c++)
            if (iw_tile(stage, c, r) == 'G') {
                d->dist[r][c] = 0;
                q[tail++] = (uint8_t)(r * IW_COLS + c);
            }
    while (head < tail) {
        const int c = q[head] % IW_COLS, r = q[head] / IW_COLS;
        head++;
        for (int k = 0; k < 4; k++) {
            const int c2 = c + k_dirs[k][0], r2 = r + k_dirs[k][1];
            if (!passable(stage, c2, r2) || d->dist[r2][c2] != 255) continue;
            d->dist[r2][c2] = (uint8_t)(d->dist[r][c] + 1);
            q[tail++] = (uint8_t)(r2 * IW_COLS + c2);
        }
    }
    d->stage = (uint16_t)stage;
}

void iw_demo_input(iw_demo_t *d, const iw_game_t *g, iw_input_t *in) {
    in->tx = in->ty = 0;
    in->tap = false;
    if (g->state == IW_ST_OVER) /* the tap restarts the game with ticks from 0: drop the old game's tick deadlines */
        d->slip_until = d->wob_until = 0;
    if (g->state == IW_ST_READY || g->state == IW_ST_OVER || g->state == IW_ST_PAUSED) {
        if (d->tap_at == 0) d->tap_at = g->tick + (uint32_t)TAP_DELAY * IW_TICK_HZ / 1000;
        if (g->tick >= d->tap_at) {
            in->tap = true;
            d->tap_at = 0;
        }
        return;
    }
    d->tap_at = 0;
    if (g->state != IW_ST_PLAY) return;
    if (d->stage != g->stage) map_stage(d, g->stage);

    /* Next tile: the neighbour nearer the goal (the goal itself once there). */
    const int px = iw_ball_px(g), py = iw_ball_py(g);
    const int c = px / IW_TILE, r = (py - IW_PF_Y) / IW_TILE;
    int tc = c, tr = r;
    if (c >= 0 && c < IW_COLS && r >= 0 && r < IW_ROWS && d->dist[r][c] != 255 && d->dist[r][c] > 0) {
        for (int k = 0; k < 4; k++) {
            const int c2 = c + k_dirs[k][0], r2 = r + k_dirs[k][1];
            if (c2 < 0 || r2 < 0 || c2 >= IW_COLS || r2 >= IW_ROWS) continue;
            if (d->dist[r2][c2] < d->dist[tr][tc]) tc = c2, tr = r2;
        }
    }
    int ax = tc * IW_TILE + IW_TILE / 2 - px;
    int ay = IW_PF_Y + tr * IW_TILE + IW_TILE / 2 - py;

    /* A slip: now and then, on entering a tile next to a hole, aim at the hole for a moment (deliberately fallible). */
    if (c != d->last_c || r != d->last_r) {
        d->last_c = (int8_t)c;
        d->last_r = (int8_t)r;
        for (int k = 0; k < 4; k++)
            if (iw_tile(g->stage, c + k_dirs[k][0], r + k_dirs[k][1]) == 'O' && rnd(d) % IW_DEMO_SLIP_ONE_IN == 0) {
                d->slip_c = (int8_t)(c + k_dirs[k][0]);
                d->slip_r = (int8_t)(r + k_dirs[k][1]);
                d->slip_until = g->tick + (uint32_t)SLIP_MS * IW_TICK_HZ / 1000;
                break;
            }
    }
    if (g->tick < d->slip_until) {
        ax = d->slip_c * IW_TILE + IW_TILE / 2 - px;
        ay = IW_PF_Y + d->slip_r * IW_TILE + IW_TILE / 2 - py;
    }

    /* Wanted velocity: towards the aim at cruise speed, slower close to it; the tilt corrects the velocity error. */
    const int dist = (ax < 0 ? -ax : ax) + (ay < 0 ? -ay : ay);
    const int speed = dist > 12 ? CRUISE : CRUISE * dist / 12;
    const int wx = dist ? ax * speed / dist : 0, wy = dist ? ay * speed / dist : 0;
    const int vx = (int)((int64_t)g->vx * IW_TICK_HZ / IW_FX), vy = (int)((int64_t)g->vy * IW_TICK_HZ / IW_FX);
    if (g->tick >= d->wob_until) {
        const bool big = rnd(d) % 6 == 0; /* now and then a clumsy moment */
        const int amp = big ? WOBBLE * 3 : WOBBLE;
        d->wob_x = (int16_t)((int)(rnd(d) % (uint32_t)(2 * amp + 1)) - amp);
        d->wob_y = (int16_t)((int)(rnd(d) % (uint32_t)(2 * amp + 1)) - amp);
        d->wob_until = g->tick + (uint32_t)(IW_TICK_HZ / 4 + rnd(d) % (IW_TICK_HZ / 2));
    }
    in->tx = (int16_t)clamp1000((wx - vx) * GAIN + d->wob_x);
    in->ty = (int16_t)clamp1000((wy - vy) * GAIN + d->wob_y);
}
