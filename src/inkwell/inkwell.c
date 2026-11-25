/* inkwell.c — INKWELL rules and ball physics. See inkwell.h. */
#include "inkwell.h"

#include <stddef.h>
#include <string.h>

#define TICKS(ms) ((uint32_t)(ms) * IW_TICK_HZ / 1000)
#define PER_TICK(px_s) ((int32_t)((int64_t)(px_s) * IW_FX / IW_TICK_HZ))
#define PER_TICK2(px_s2) ((int32_t)((int64_t)(px_s2) * IW_FX / (IW_TICK_HZ * IW_TICK_HZ)))

static const int32_t k_accel = PER_TICK2(IW_ACCEL_PX_S2);
static const int32_t k_pull = PER_TICK2(IW_PULL_PX_S2);
static const int32_t k_vmax = PER_TICK(IW_SPEED_MAX);
static const int32_t k_rest = PER_TICK(IW_REST_SPEED);
static const int32_t k_click = PER_TICK(IW_CLICK_MIN);

static uint32_t isqrt64(uint64_t v) {
    uint64_t r = 0, bit = 1ull << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

static void emit(iw_game_t *g, int type, int arg) {
    if (g->n_events >= IW_EVENT_MAX) return;
    g->events[g->n_events++] = (iw_event_t){(uint8_t)type, (uint8_t)(arg < 0 ? 0 : arg > 255 ? 255 : arg)};
}

char iw_tile(int stage, int c, int r) {
    const iw_stage_t *s = iw_stage(stage);
    if (s == NULL || c < 0 || r < 0 || c >= IW_COLS || r >= IW_ROWS) return '#';
    return s->rows[r][c];
}

int iw_time_limit_s(int stage, int lap) {
    const iw_stage_t *s = iw_stage(stage);
    if (s == NULL) return 0;
    int pct = 100 - 10 * (lap - 1);
    if (pct < 50) pct = 50;
    return s->time_s * pct / 100;
}

static int32_t tile_cx(int c) { return (c * IW_TILE + IW_TILE / 2) * IW_FX; }
static int32_t tile_cy(int r) { return (IW_PF_Y + r * IW_TILE + IW_TILE / 2) * IW_FX; }

static void load_stage(iw_game_t *g) {
    g->state = IW_ST_READY;
    g->state_ticks = 0;
    g->vx = g->vy = 0;
    g->visible = true;
    g->time_left = (uint32_t)iw_time_limit_s(g->stage, g->lap) * IW_TICK_HZ;
    for (int r = 0; r < IW_ROWS; r++)
        for (int c = 0; c < IW_COLS; c++)
            if (iw_tile(g->stage, c, r) == 'S') {
                g->x = tile_cx(c);
                g->y = tile_cy(r);
            }
}

void iw_start_at(iw_game_t *g, int stage) {
    memset(g, 0, sizeof *g);
    g->stage = (uint16_t)(stage >= 1 && stage <= iw_stage_count() ? stage : 1);
    g->lap = 1;
    g->balls = IW_BALLS;
    load_stage(g);
}

void iw_start(iw_game_t *g) { iw_start_at(g, 1); }

bool iw_wants_quiet(const iw_game_t *g) { return g->state != IW_ST_PLAY; }
void iw_request_break(iw_game_t *g) { g->break_asked = true; }
int iw_ball_px(const iw_game_t *g) { return g->x / IW_FX; }
int iw_ball_py(const iw_game_t *g) { return g->y / IW_FX; }

static void set_state(iw_game_t *g, iw_state_t s) {
    g->state = s;
    g->state_ticks = 0;
}

static void lose_ball(iw_game_t *g, int ev) {
    g->balls--;
    emit(g, ev, g->balls);
    if (g->balls == 0) {
        set_state(g, IW_ST_OVER);
        emit(g, IW_EV_GAME_OVER, 0);
        return;
    }
    g->next_stage = false;
    set_state(g, IW_ST_BREAK);
}

/* Push the ball out of the walls around it, deepest overlap first; bounce the normal speed. Returns the largest impact
 * speed (px × IW_FX per tick) of this tick. */
static int32_t collide(iw_game_t *g) {
    const int64_t R = (int64_t)IW_BALL_R * IW_FX;
    int32_t impact = 0;
    for (int pass = 0; pass < 4; pass++) {
        const int px = g->x / IW_FX, py = g->y / IW_FX;
        const int c0 = (px - IW_BALL_R - 1) / IW_TILE - (px - IW_BALL_R - 1 < 0), c1 = (px + IW_BALL_R + 1) / IW_TILE;
        const int ry0 = py - IW_PF_Y - IW_BALL_R - 1, ry1 = py - IW_PF_Y + IW_BALL_R + 1;
        const int r0 = ry0 / IW_TILE - (ry0 < 0), r1 = ry1 / IW_TILE;
        int64_t best_d2 = R * R, bdx = 0, bdy = 0;
        bool found = false;
        for (int r = r0; r <= r1; r++)
            for (int c = c0; c <= c1; c++) {
                if (iw_tile(g->stage, c, r) != '#') continue;
                const int64_t x0 = (int64_t)c * IW_TILE * IW_FX, x1 = x0 + (int64_t)IW_TILE * IW_FX;
                const int64_t y0 = (int64_t)(IW_PF_Y + r * IW_TILE) * IW_FX, y1 = y0 + (int64_t)IW_TILE * IW_FX;
                const int64_t qx = g->x < x0 ? x0 : g->x > x1 ? x1 : g->x;
                const int64_t qy = g->y < y0 ? y0 : g->y > y1 ? y1 : g->y;
                const int64_t dx = g->x - qx, dy = g->y - qy, d2 = dx * dx + dy * dy;
                if (d2 < best_d2 && d2 > 0) {
                    best_d2 = d2;
                    bdx = dx;
                    bdy = dy;
                    found = true;
                }
            }
        if (!found) break;
        const int64_t d = isqrt64((uint64_t)best_d2);
        if (d == 0) break;
        const int64_t pen = R - d;
        g->x += (int32_t)(bdx * pen / d);
        g->y += (int32_t)(bdy * pen / d);
        const int64_t vn = ((int64_t)g->vx * bdx + (int64_t)g->vy * bdy) / d; /* < 0: moving into the wall */
        if (vn < 0) {
            /* A slow push (resting against a wall while tilted into it) stops dead instead of bouncing, so the ball
             * settles on one pixel; a real impact bounces. */
            const int64_t k = -vn < k_click / 2 ? 100 : 100 + IW_BOUNCE_PCT;
            g->vx -= (int32_t)(k * vn * bdx / (d * 100));
            g->vy -= (int32_t)(k * vn * bdy / (d * 100));
            if (-vn > impact) impact = (int32_t)-vn;
        }
    }
    return impact;
}

/* The hole whose pull the ball is in (centre distance < IW_HOLE_PULL_R), or false. */
static bool near_hole(const iw_game_t *g, int64_t *dx, int64_t *dy, int64_t *d2) {
    const int c = g->x / IW_FX / IW_TILE, r = (g->y / IW_FX - IW_PF_Y) / IW_TILE;
    const int64_t lim = (int64_t)IW_HOLE_PULL_R * IW_FX;
    for (int rr = r - 1; rr <= r + 1; rr++)
        for (int cc = c - 1; cc <= c + 1; cc++) {
            if (iw_tile(g->stage, cc, rr) != 'O') continue;
            const int64_t ex = tile_cx(cc) - (int64_t)g->x, ey = tile_cy(rr) - (int64_t)g->y;
            if (ex * ex + ey * ey < lim * lim) {
                *dx = ex;
                *dy = ey;
                *d2 = ex * ex + ey * ey;
                return true;
            }
        }
    return false;
}

static bool near_goal(const iw_game_t *g) {
    const int c = g->x / IW_FX / IW_TILE, r = (g->y / IW_FX - IW_PF_Y) / IW_TILE;
    if (iw_tile(g->stage, c, r) != 'G') return false;
    const int64_t ex = tile_cx(c) - (int64_t)g->x, ey = tile_cy(r) - (int64_t)g->y, lim = (int64_t)IW_GOAL_R * IW_FX;
    return ex * ex + ey * ey < lim * lim;
}

static int clamp1000(int v) { return v > 1000 ? 1000 : v < -1000 ? -1000 : v; }

static void play_step(iw_game_t *g, const iw_input_t *in) {
    /* Timer. */
    if (g->time_left > 0) g->time_left--;
    if (g->time_left == 0) {
        lose_ball(g, IW_EV_TIME_UP);
        return;
    }
    if (g->time_left % IW_TICK_HZ == 0 && g->time_left / IW_TICK_HZ <= IW_TICK_LAST_S)
        emit(g, IW_EV_TIME_TICK, (int)(g->time_left / IW_TICK_HZ));

    /* Forces. */
    const int tx = clamp1000(in->tx), ty = clamp1000(in->ty);
    g->vx += tx * k_accel / 1000;
    g->vy += ty * k_accel / 1000;
    int64_t hx, hy, h2;
    const bool pulled = near_hole(g, &hx, &hy, &h2);
    if (pulled && h2 > 0) {
        const int64_t hd = isqrt64((uint64_t)h2);
        g->vx += (int32_t)(k_pull * hx / hd);
        g->vy += (int32_t)(k_pull * hy / hd);
    }
    g->vx -= g->vx / (1 << IW_DAMP_SHIFT);
    g->vy -= g->vy / (1 << IW_DAMP_SHIFT);
    const int64_t v2 = (int64_t)g->vx * g->vx + (int64_t)g->vy * g->vy;
    if (v2 > (int64_t)k_vmax * k_vmax) {
        const int64_t v = isqrt64((uint64_t)v2);
        g->vx = (int32_t)((int64_t)g->vx * k_vmax / v);
        g->vy = (int32_t)((int64_t)g->vy * k_vmax / v);
    }
    if (tx == 0 && ty == 0 && !pulled && v2 < (int64_t)k_rest * k_rest) g->vx = g->vy = 0; /* at rest: exactly still */

    /* Move (under half a pixel per tick at the cap: no tunnelling), then walls. */
    g->x += g->vx;
    g->y += g->vy;
    const int32_t impact = collide(g);
    if (impact >= k_click) {
        g->walls++;
        emit(g, IW_EV_WALL, (int)((int64_t)impact * IW_TICK_HZ / IW_FX));
    }

    /* Hole, goal. */
    if (pulled) {
        int64_t dx, dy, d2;
        const int64_t fall = (int64_t)IW_HOLE_FALL_R * IW_FX;
        if (near_hole(g, &dx, &dy, &d2) && d2 < fall * fall) {
            g->visible = false;
            g->holes++;
            lose_ball(g, IW_EV_HOLE);
            return;
        }
    }
    if (near_goal(g)) {
        g->goals++;
        g->score += 100 + 10 * (g->time_left / IW_TICK_HZ);
        emit(g, IW_EV_GOAL, g->stage);
        /* Load the next stage now, so the stop's frame — the one sent with the full refresh — draws its maze. */
        if (g->stage >= iw_stage_count()) {
            g->stage = 1;
            g->lap++;
            emit(g, IW_EV_LAP, g->lap);
        } else {
            g->stage++;
        }
        load_stage(g);
        g->next_stage = true;
        set_state(g, IW_ST_BREAK);
    }
}

void iw_step(iw_game_t *g, const iw_input_t *in) {
    g->n_events = 0;
    g->tick++;
    g->state_ticks++;
    switch (g->state) {
    case IW_ST_READY:
        if (in->tap) {
            set_state(g, IW_ST_PLAY);
            emit(g, IW_EV_START, g->stage);
        }
        break;
    case IW_ST_PLAY:
        if (in->pause || g->break_asked) {
            g->break_asked = false;
            set_state(g, IW_ST_PAUSED);
            emit(g, IW_EV_PAUSE, 1);
            break;
        }
        play_step(g, in);
        break;
    case IW_ST_PAUSED:
        if (in->tap || in->pause) {
            set_state(g, IW_ST_PLAY);
            emit(g, IW_EV_PAUSE, 0);
        }
        break;
    case IW_ST_BREAK:
        if (g->state_ticks >= TICKS(IW_BREAK_MS)) {
            if (g->next_stage) set_state(g, IW_ST_READY); /* loaded at the goal */
            else load_stage(g);
        }
        break;
    case IW_ST_OVER:
        if (in->tap) iw_start(g);
        break;
    }
}

static uint32_t mix(uint32_t h, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        h ^= (v >> (8 * i)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

uint32_t iw_hash(const iw_game_t *g) {
    uint32_t h = 2166136261u;
    h = mix(h, (uint32_t)g->state);
    h = mix(h, g->stage);
    h = mix(h, g->lap);
    h = mix(h, g->balls);
    h = mix(h, g->score);
    h = mix(h, g->tick);
    h = mix(h, g->state_ticks);
    h = mix(h, g->time_left);
    h = mix(h, (uint32_t)g->x);
    h = mix(h, (uint32_t)g->y);
    h = mix(h, (uint32_t)g->vx);
    h = mix(h, (uint32_t)g->vy);
    h = mix(h, g->visible);
    h = mix(h, g->next_stage);
    h = mix(h, g->break_asked);
    return h;
}

const char *iw_event_name(int type) {
    static const char *const names[IW_EV_COUNT] = {"start", "wall", "hole", "time_up", "time_tick",
                                                   "goal",  "lap",  "game_over", "pause"};
    return type >= 0 && type < IW_EV_COUNT ? names[type] : "?";
}
