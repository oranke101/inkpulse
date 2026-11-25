/* game.c — INKPULSE game core: rules and physics (drawing: game_render.c). See game.h. */
#include "game.h"

#include "bg.h"

#include <stdio.h>
#include <string.h>

/* Sub-steps move a ball or shot at most this far per axis (1/256 px). The
 * thinnest collider must be thicker, so a sub-step can never jump across one. */
#define SUBSTEP_MAX GAME_FX
_Static_assert(SUBSTEP_MAX < GAME_PADDLE_H * GAME_FX, "sub-step must be thinner than paddle");
_Static_assert(SUBSTEP_MAX < GAME_BRICK_H * GAME_FX, "sub-step must be thinner than a brick");
_Static_assert(SUBSTEP_MAX < GAME_WALL * GAME_FX, "sub-step must be thinner than a wall");
_Static_assert(GAME_BRICK_X0 + GAME_BRICK_COLS * (GAME_BRICK_W + GAME_BRICK_GAP) - GAME_BRICK_GAP <=
                   GAME_PF_RIGHT,
               "bricks must fit the playfield");
_Static_assert(GAME_BREAK_MS >= 1600, "breaks must be long enough for a device wash");
_Static_assert(GAME_PADDLE_W_WIDE <= GAME_PF_RIGHT - GAME_PF_LEFT, "wide paddle must fit");
_Static_assert(GAME_PADDLE_W_NARROW >= GAME_BALL_SIZE, "narrow paddle must still hold the ball");
_Static_assert(GAME_SHOT_W >= 4 && GAME_SHOT_W * 2 <= GAME_PADDLE_W_NARROW, "shots must fit the paddle");
_Static_assert(GAME_ITEM_H >= 12, "items must be chunky");
_Static_assert(GAME_EV_COUNT <= 32, "event_mask has 32 bits");
_Static_assert(GAME_AUTO_BREAK_MS % 1000 == 0 && GAME_AUTO_BREAK_MS / 1000 <= 255, "auto break is whole seconds, <= 255");

#define SIZE_TICKS ((uint32_t)GAME_SIZE_MS * GAME_TICK_HZ / 1000)
#define SHOOT_TICKS ((uint32_t)GAME_SHOOT_MS * GAME_TICK_HZ / 1000)
#define ITEM_VY (GAME_ITEM_SPEED * GAME_FX / GAME_TICK_HZ)
#define SHOT_VY (GAME_SHOT_SPEED * GAME_FX / GAME_TICK_HZ)
#define NO_SIZE ((uint8_t)GAME_ITEM_COUNT)

/* sin/cos of 0..60 degrees in 5 degree steps, scaled by 16384. */
static const int16_t k_sin[13] = {0,    1428,  2845,  4240,  5604,  6924, 8192,
                                  9397, 10531, 11585, 12551, 13421, 14189};
static const int16_t k_cos[13] = {16384, 16322, 16135, 15826, 15396, 14849, 14189,
                                  13421, 12551, 11585, 10531, 9397,  8192};
#define ANGLE_MIN_IDX 2  /* 10 degrees from vertical */
#define ANGLE_MAX_IDX 12 /* 60 degrees from vertical */

static uint32_t rng_next(game_t *g) {
    uint32_t x = g->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g->rng = x;
    return x;
}

static void emit(game_t *g, game_event_type_t type, int arg) {
    g->event_mask |= 1u << type;
    if (g->n_events < GAME_EVENT_MAX) {
        g->events[g->n_events].type = (uint8_t)type;
        g->events[g->n_events].arg = (uint8_t)arg;
        g->n_events++;
    }
}

int game_ball_count(const game_t *g) {
    int n = 0;
    for (int i = 0; i < GAME_BALL_MAX; i++)
        n += g->balls[i].active;
    return n;
}

bool game_shooter_active(const game_t *g) { return g->shoot_ticks > 0; }

static bool any_ball_moving(const game_t *g) {
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g->balls[i].active && (g->balls[i].vx != 0 || g->balls[i].vy != 0))
            return true;
    return false;
}

static bool all_balls_up(const game_t *g) {
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g->balls[i].active && g->balls[i].vy >= 0)
            return false;
    return true;
}

_Static_assert(GAME_BALL_SPEED_BASE <= GAME_BALL_SPEED_START_MAX && GAME_BALL_SPEED_START_MAX <= GAME_BALL_SPEED_MAX &&
                   GAME_BALL_SPEED_MAX <= 255,
               "speeds: base <= start max <= cap <= 255 (game_tuning_t holds them in bytes)");
_Static_assert(GAME_DEMO_SPEED_BASE <= GAME_DEMO_SPEED_START_MAX && GAME_DEMO_SPEED_START_MAX <= GAME_DEMO_SPEED_MAX &&
                   GAME_DEMO_SPEED_BASE >= 1 && GAME_DEMO_SPEED_MAX <= 255,
               "demo speeds: 1 <= base <= start max <= cap <= 255");

static int32_t serve_speed(int32_t base, int32_t start_max, int level, int lap) {
    if (level < 1)
        level = 1;
    if (lap < 0)
        lap = 0;
    int32_t s = base + (level - 1) / GAME_ZONE_STAGES * GAME_BALL_SPEED_ZONE_X2 / 2;
    if (lap > start_max)
        lap = (int)start_max; /* no overflow in the product below */
    s += lap * GAME_BALL_SPEED_LAP;
    return s > start_max ? start_max : s;
}

int32_t game_lap_speed(int level, int lap) {
    return serve_speed(GAME_BALL_SPEED_BASE, GAME_BALL_SPEED_START_MAX, level, lap);
}

int32_t game_level_speed(int level) { return game_lap_speed(level, 0); }

void game_set_ball_speed(game_t *g, int32_t px_per_s) {
    int32_t old = g->ball_speed;
    g->speed_px = (int16_t)px_per_s;
    g->ball_speed = px_per_s * GAME_FX / GAME_TICK_HZ;
    if (g->ball_speed < 1)
        g->ball_speed = 1;
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        game_ball_t *b = &g->balls[i];
        if (old > 0 && b->active && (b->vx != 0 || b->vy != 0)) {
            /* Rescale the current velocity, keeping its direction. */
            b->vx = (int32_t)((int64_t)b->vx * g->ball_speed / old);
            b->vy = (int32_t)((int64_t)b->vy * g->ball_speed / old);
        }
    }
}

/* Set a ball's velocity from an angle index (degrees/5 from vertical),
 * horizontal sign and vertical sign (-1 = up). */
static void set_dir(const game_t *g, game_ball_t *b, int idx, int hsign, int vsign) {
    if (idx < 0)
        idx = 0;
    if (idx > ANGLE_MAX_IDX)
        idx = ANGLE_MAX_IDX;
    int32_t vx = g->ball_speed * k_sin[idx] / 16384;
    int32_t vy = g->ball_speed * k_cos[idx] / 16384;
    if (vy < 1)
        vy = 1;
    b->vx = hsign < 0 ? -vx : vx;
    b->vy = vsign < 0 ? -vy : vy;
}

static void load_level(game_t *g) {
    const game_stage_t *st = game_stage(g->level);
    g->bricks_left = 0;
    for (int r = 0; r < GAME_BRICK_ROWS; r++) {
        g->brick_item[r] = 0;
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            char ch = st->rows[r][c];
            uint8_t hp = 0;
            if (ch >= '1' && ch <= '0' + GAME_BRICK_HP_MAX)
                hp = (uint8_t)(ch - '0');
            else if (ch == '#')
                hp = GAME_BRICK_SOLID;
            else if (ch == '*') {
                hp = 1;
                g->brick_item[r] |= (uint16_t)(1u << c);
            }
            g->brick_hp[r][c] = hp;
            if (game_brick_breakable(hp))
                g->bricks_left++;
        }
    }
}

static int32_t paddle_min(void) { return GAME_PF_LEFT * GAME_FX; }
static int32_t paddle_max(const game_t *g) { return (GAME_PF_RIGHT - g->paddle_w) * GAME_FX; }

static void clamp_paddle(game_t *g) {
    if (g->paddle_x < paddle_min())
        g->paddle_x = paddle_min();
    if (g->paddle_x > paddle_max(g))
        g->paddle_x = paddle_max(g);
}

/* Change the paddle width, keeping its centre, then clamp to the walls. */
static void set_paddle_w(game_t *g, int w) {
    int32_t centre2 = 2 * g->paddle_x + (int32_t)g->paddle_w * GAME_FX; /* 2 x centre */
    g->paddle_w = (int16_t)w;
    g->paddle_x = (centre2 - (int32_t)w * GAME_FX) / 2;
    clamp_paddle(g);
}

static void ball_on_paddle(game_t *g) {
    game_ball_t *b = &g->balls[0];
    b->active = true;
    b->x = g->paddle_x + (g->paddle_w - GAME_BALL_SIZE) * GAME_FX / 2;
    b->y = (GAME_PADDLE_Y - GAME_BALL_SIZE) * GAME_FX;
    b->vx = 0;
    b->vy = 0;
}

/* One ball, normal paddle, nothing falling or flying, no effects. */
static void reset_objects(game_t *g) {
    memset(g->balls, 0, sizeof g->balls);
    memset(g->items, 0, sizeof g->items);
    memset(g->shots, 0, sizeof g->shots);
    g->size_item = NO_SIZE;
    g->size_ticks = 0;
    g->shoot_ticks = 0;
    set_paddle_w(g, GAME_PADDLE_W);
}

static void freeze(game_t *g) {
    g->break_ticks = GAME_BREAK_TICKS;
    g->play_ticks = 0;
    g->break_requested = false;
    g->break_wait = 0;
}

static void start_break(game_t *g, game_state_t state, const char *msg) {
    g->state = (uint8_t)state;
    freeze(g);
    snprintf(g->msg, sizeof g->msg, "%s", msg);
}

/* Set up a serve for the current level: ball on the paddle, then a break. */
static void begin_serve(game_t *g, const char *msg) {
    reset_objects(g);
    g->ball_speed = 0;
    g->speed_hits = 0; /* the speed creep starts over from the level speed */
    game_set_ball_speed(g, serve_speed(g->tune.speed_base, g->tune.speed_start_max, g->level, g->lap));
    ball_on_paddle(g);
    start_break(g, GAME_ST_BREAK, msg);
}

game_tuning_t game_default_tuning(void) {
    return (game_tuning_t){GAME_ITEM_DROP_ONE_IN,     GAME_ITEM_ROUND_ROBIN != 0, GAME_SPEEDUP_HITS,
                           GAME_SPEEDUP_STEP,         GAME_AUTO_BREAK_MS / 1000,  GAME_BALL_SPEED_BASE,
                           GAME_BALL_SPEED_START_MAX, GAME_BALL_SPEED_MAX};
}

game_tuning_t game_demo_tuning(void) {
    game_tuning_t t = {2,
                       true,
                       GAME_DEMO_SPEEDUP_HITS,
                       GAME_DEMO_SPEEDUP_STEP,
                       GAME_AUTO_BREAK_MS / 1000,
                       GAME_DEMO_SPEED_BASE,
                       GAME_DEMO_SPEED_START_MAX,
                       GAME_DEMO_SPEED_MAX};
    return t;
}

void game_start_at(game_t *g, uint32_t seed, int stage) { game_start_tuned(g, seed, stage, NULL); }

void game_start_tuned(game_t *g, uint32_t seed, int stage, const game_tuning_t *tune) {
    char msg[16];
    game_tuning_t t = tune ? *tune : game_default_tuning(); /* copy first: tune may point into *g */
    if (t.item_one_in < 1)
        t.item_one_in = game_default_tuning().item_one_in;
    if (t.speedup_hits < 1)
        t.speedup_hits = game_default_tuning().speedup_hits;
    if (t.speed_base < 1 || t.speed_base > t.speed_start_max || t.speed_start_max > t.speed_max) {
        const game_tuning_t d = game_default_tuning(); /* missing or out of order: the default speeds */
        t.speed_base = d.speed_base;
        t.speed_start_max = d.speed_start_max;
        t.speed_max = d.speed_max;
    }
    memset(g, 0, sizeof *g);
    g->tune = t;
    g->rng = seed ? seed : 0x9E3779B9u;
    g->level = (uint8_t)(stage >= 1 && stage <= game_level_count() ? stage : 1);
    g->lives = GAME_LIVES;
    g->paddle_w = GAME_PADDLE_W;
    g->paddle_x = ((FB_W - GAME_PADDLE_W) / 2) * GAME_FX;
    load_level(g);
    snprintf(msg, sizeof msg, "LEVEL %d", g->level);
    begin_serve(g, msg);
}

void game_init(game_t *g, uint32_t seed) { game_start_at(g, seed, 1); }

/* ---- Physics ------------------------------------------------------------------- */


/* A destroyed brick may drop an item (not the last brick: the level ends). An item brick always tries to (no chance
 * draw, so normal bricks keep their rng sequence); like any drop it needs a free item slot. */
static void maybe_drop(game_t *g, int r, int c) {
    bool item_brick = (g->brick_item[r] >> c) & 1u;
    g->brick_item[r] &= (uint16_t)~(1u << c);
    if (item_brick) {
        if (g->bricks_left == 0)
            return;
    } else if (rng_next(g) % g->tune.item_one_in != 0 || g->bricks_left == 0) {
        return;
    }
    uint8_t type;
    if (g->tune.item_round_robin)
        type = (uint8_t)(g->drop_seq++ % GAME_ITEM_COUNT);
    else
        type = (uint8_t)((rng_next(g) >> 8) % GAME_ITEM_COUNT);
    for (int i = 0; i < GAME_ITEM_MAX; i++) {
        game_drop_t *it = &g->items[i];
        if (it->active)
            continue;
        it->active = true;
        it->type = type;
        it->x = (game_brick_x(c) + (GAME_BRICK_W - GAME_ITEM_W) / 2) * GAME_FX;
        it->y = (game_brick_y(r) + (GAME_BRICK_H - GAME_ITEM_H) / 2) * GAME_FX;
        emit(g, GAME_EV_ITEM_DROP, type);
        return;
    }
    /* Full: no drop. */
}

/* Hit every live brick overlapping the box (x, y, w, h in 1/256 px). Returns
 * the number hit and the union of their extents along the requested axis. */
static int hit_bricks(game_t *g, int32_t x, int32_t y, int32_t w, int32_t h, int axis_x,
                      int32_t *lo, int32_t *hi) {
    int n = 0;
    for (int r = 0; r < GAME_BRICK_ROWS; r++) {
        int32_t t = game_brick_y(r) * GAME_FX, b = t + GAME_BRICK_H * GAME_FX;
        if (y >= b || y + h <= t)
            continue;
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            if (!g->brick_hp[r][c])
                continue;
            int32_t l = game_brick_x(c) * GAME_FX, rr = l + GAME_BRICK_W * GAME_FX;
            if (x >= rr || x + w <= l)
                continue;
            int32_t a0 = axis_x ? l : t, a1 = axis_x ? rr : b;
            if (n == 0 || a0 < *lo)
                *lo = a0;
            if (n == 0 || a1 > *hi)
                *hi = a1;
            n++;
            if (g->brick_hp[r][c] == GAME_BRICK_SOLID) {
                emit(g, GAME_EV_BRICK_SOLID, r); /* bounces (or stops a shot); nothing else changes */
                continue;
            }
            g->brick_hp[r][c]--;
            if (g->brick_hp[r][c]) {
                g->score += 5;
                emit(g, GAME_EV_BRICK_HIT, r);
            } else {
                g->score += 10;
                g->bricks_left--;
                emit(g, GAME_EV_BRICK_DESTROYED, r);
                maybe_drop(g, r, c);
            }
        }
    }
    return n;
}

static void paddle_bounce(game_t *g, game_ball_t *b) {
    const int32_t half = (g->paddle_w + GAME_BALL_SIZE) * GAME_FX / 2;
    int32_t off = (b->x + GAME_BALL_SIZE * GAME_FX / 2) - (g->paddle_x + g->paddle_w * GAME_FX / 2);
    int32_t mag = off < 0 ? -off : off;
    int idx = ANGLE_MIN_IDX + (int)(mag * (ANGLE_MAX_IDX - ANGLE_MIN_IDX) / half);
    int hsign = off > 0 ? 1 : off < 0 ? -1 : (b->vx < 0 ? -1 : 1);
    set_dir(g, b, idx, hsign, -1);
    emit(g, GAME_EV_PADDLE, 0);
    if (++g->speed_hits >= g->tune.speedup_hits) { /* speed creep (rescales every moving ball, this one included) */
        g->speed_hits = 0;
        if (g->speed_px < g->tune.speed_max) {
            int32_t sp = g->speed_px + g->tune.speedup_step;
            game_set_ball_speed(g, sp > g->tune.speed_max ? g->tune.speed_max : sp);
        }
    }
}

/* Portion i of n equal parts of v (exact: the parts sum to v). */
static int32_t part(int32_t v, int i, int n) {
    return (int32_t)((int64_t)v * (i + 1) / n - (int64_t)v * i / n);
}

static int substeps(int32_t ax, int32_t ay) {
    int32_t amax = ax > ay ? ax : ay;
    int n = (int)((amax + SUBSTEP_MAX - 1) / SUBSTEP_MAX);
    return n < 1 ? 1 : n;
}

static void lose_life(game_t *g) {
    g->lives--;
    emit(g, GAME_EV_LIFE_LOST, g->lives);
    if (g->lives == 0) {
        emit(g, GAME_EV_GAME_OVER, 0);
        reset_objects(g); /* clean frozen frame; game_init follows on restart */
        start_break(g, GAME_ST_OVER, "GAME OVER");
    } else {
        begin_serve(g, "READY");
    }
}

static void level_clear(game_t *g) {
    char msg[16];
    emit(g, GAME_EV_LEVEL_CLEAR, g->level);
    if (g->level >= game_level_count()) { /* the last stage: all clear; the next lap starts on launch (game_step) */
        emit(g, GAME_EV_GAME_WON, g->lap);
        reset_objects(g); /* clean frozen frame, like game over */
        start_break(g, GAME_ST_WON, "ALL CLEAR");
        return;
    }
    g->level++;
    load_level(g);
    snprintf(msg, sizeof msg, "LEVEL %d", g->level);
    begin_serve(g, msg);
}

typedef enum { MOVE_OK, MOVE_GONE, MOVE_ENDED } move_result_t;

/* Move ball i one tick. MOVE_GONE: the ball left the screen but others remain;
 * MOVE_ENDED: the tick ended the play state (life lost or level clear). */
static move_result_t move_ball(game_t *g, int i) {
    game_ball_t *b = &g->balls[i];
    const int32_t S = GAME_BALL_SIZE * GAME_FX;
    int32_t ax = b->vx < 0 ? -b->vx : b->vx;
    int32_t ay = b->vy < 0 ? -b->vy : b->vy;
    int n = substeps(ax, ay);
    for (int k = 0; k < n; k++) {
        int32_t lo = 0, hi = 0;
        /* X axis. */
        b->x += part(b->vx, k, n);
        if (b->x < GAME_PF_LEFT * GAME_FX) {
            b->x = GAME_PF_LEFT * GAME_FX;
            b->vx = ax;
            emit(g, GAME_EV_WALL, 0);
        } else if (b->x + S > GAME_PF_RIGHT * GAME_FX) {
            b->x = GAME_PF_RIGHT * GAME_FX - S;
            b->vx = -ax;
            emit(g, GAME_EV_WALL, 0);
        }
        if (hit_bricks(g, b->x, b->y, S, S, 1, &lo, &hi)) {
            if (b->vx > 0)
                b->x = lo - S;
            else
                b->x = hi;
            b->vx = -b->vx;
        }
        /* Y axis. */
        int32_t dy = part(b->vy, k, n);
        int32_t prev_bottom = b->y + S;
        b->y += dy;
        if (b->y < GAME_PF_TOP * GAME_FX) {
            b->y = GAME_PF_TOP * GAME_FX;
            b->vy = ay;
            emit(g, GAME_EV_WALL, 0);
        }
        if (hit_bricks(g, b->x, b->y, S, S, 0, &lo, &hi)) {
            if (b->vy > 0)
                b->y = lo - S;
            else
                b->y = hi;
            b->vy = -b->vy;
        }
        if (g->bricks_left == 0) {
            level_clear(g);
            return MOVE_ENDED;
        }
        const int32_t ptop = GAME_PADDLE_Y * GAME_FX;
        if (b->vy > 0 && prev_bottom <= ptop && b->y + S > ptop && b->x + S > g->paddle_x &&
            b->x < g->paddle_x + g->paddle_w * GAME_FX) {
            b->y = ptop - S;
            paddle_bounce(g, b);
        }
        if (b->y >= FB_H * GAME_FX) {
            if (game_ball_count(g) > 1) {
                b->active = false;
                emit(g, GAME_EV_BALL_LOST, game_ball_count(g));
                return MOVE_GONE;
            }
            lose_life(g);
            return MOVE_ENDED;
        }
        /* Directions may have flipped; keep magnitudes for the wall code. */
        ax = b->vx < 0 ? -b->vx : b->vx;
        ay = b->vy < 0 ? -b->vy : b->vy;
    }
    return MOVE_OK;
}

/* Move every shot one tick. Returns false if a shot cleared the level. */
static bool move_shots(game_t *g) {
    const int32_t W = GAME_SHOT_W * GAME_FX, H = GAME_SHOT_H * GAME_FX;
    for (int i = 0; i < GAME_SHOT_MAX; i++) {
        game_shot_t *s = &g->shots[i];
        if (!s->active)
            continue;
        int n = substeps(0, s->vy < 0 ? -s->vy : s->vy);
        for (int k = 0; k < n && s->active; k++) {
            int32_t lo = 0, hi = 0;
            s->y += part(s->vy, k, n);
            if (hit_bricks(g, s->x, s->y, W, H, 0, &lo, &hi)) {
                s->active = false;
                if (g->bricks_left == 0) {
                    level_clear(g);
                    return false;
                }
            } else if (s->y < GAME_PF_TOP * GAME_FX || s->y >= FB_H * GAME_FX) {
                s->active = false; /* top wall (or off screen, if ever aimed down) */
            }
        }
    }
    return true;
}

static void fire_shots(game_t *g) {
    int free_slots = 0;
    for (int i = 0; i < GAME_SHOT_MAX; i++)
        free_slots += !g->shots[i].active;
    if (free_slots < 2)
        return; /* shots come in pairs; never exceed GAME_SHOT_MAX */
    const int32_t xs[2] = {g->paddle_x + 2 * GAME_FX,
                           g->paddle_x + (g->paddle_w - 2 - GAME_SHOT_W) * GAME_FX};
    int k = 0;
    for (int i = 0; i < GAME_SHOT_MAX && k < 2; i++) {
        game_shot_t *s = &g->shots[i];
        if (s->active)
            continue;
        s->active = true;
        s->x = xs[k++];
        s->y = (GAME_PADDLE_Y - GAME_SHOT_H) * GAME_FX;
        s->vy = -SHOT_VY;
    }
    emit(g, GAME_EV_SHOT, 0);
}

/* Signed angle index of a ball (degrees/5 from vertical, negative = left). */
static int ball_angle(const game_t *g, const game_ball_t *b) {
    int32_t ax = b->vx < 0 ? -b->vx : b->vx;
    int best = 0;
    int32_t best_d = INT32_MAX;
    for (int idx = 0; idx <= ANGLE_MAX_IDX; idx++) {
        int32_t d = g->ball_speed * k_sin[idx] / 16384 - ax;
        if (d < 0)
            d = -d;
        if (d < best_d) {
            best_d = d;
            best = idx;
        }
    }
    return b->vx < 0 ? -best : best;
}

/* Every active ball spawns copies at fanned-out angles (same speed, same
 * vertical direction) until GAME_BALL_MAX balls are in play. */
static void split_balls(game_t *g) {
    static const int8_t k_fan[] = {4, -4, 8, -8, 2, -2, 6, -6};
    bool was_active[GAME_BALL_MAX]; /* copies don't spawn copies */
    for (int i = 0; i < GAME_BALL_MAX; i++)
        was_active[i] = g->balls[i].active;
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        const game_ball_t src = g->balls[i];
        if (!was_active[i])
            continue;
        int a = ball_angle(g, &src);
        for (size_t f = 0; f < sizeof k_fan / sizeof k_fan[0] && game_ball_count(g) < GAME_BALL_MAX;
             f++) {
            int cand = a + k_fan[f];
            int mag = cand < 0 ? -cand : cand;
            if (mag < ANGLE_MIN_IDX || mag > ANGLE_MAX_IDX)
                continue;
            game_ball_t nb = src;
            set_dir(g, &nb, mag, cand < 0 ? -1 : 1, src.vy < 0 ? -1 : 1);
            bool dup = false; /* never two balls glued together */
            for (int j = 0; j < GAME_BALL_MAX; j++)
                if (g->balls[j].active && g->balls[j].x == nb.x && g->balls[j].y == nb.y &&
                    g->balls[j].vx == nb.vx && g->balls[j].vy == nb.vy)
                    dup = true;
            if (dup)
                continue;
            for (int j = 0; j < GAME_BALL_MAX; j++)
                if (!g->balls[j].active) {
                    g->balls[j] = nb;
                    break;
                }
        }
    }
}

static void apply_item(game_t *g, game_item_t type) {
    switch (type) {
    case GAME_ITEM_SPLIT:
        split_balls(g);
        break;
    case GAME_ITEM_WIDE:
    case GAME_ITEM_NARROW:
        g->size_item = (uint8_t)type;
        g->size_ticks = SIZE_TICKS;
        set_paddle_w(g, type == GAME_ITEM_WIDE ? GAME_PADDLE_W_WIDE : GAME_PADDLE_W_NARROW);
        break;
    case GAME_ITEM_SHOOT:
        g->shoot_ticks = SHOOT_TICKS;
        break;
    case GAME_ITEM_COUNT:
        break;
    }
}

static void move_items(game_t *g) {
    for (int i = 0; i < GAME_ITEM_MAX; i++) {
        game_drop_t *it = &g->items[i];
        if (!it->active)
            continue;
        it->y += ITEM_VY;
        int32_t pt = GAME_PADDLE_Y * GAME_FX, pb = pt + GAME_PADDLE_H * GAME_FX;
        if (it->y < pb && it->y + GAME_ITEM_H * GAME_FX > pt && it->x < g->paddle_x + g->paddle_w * GAME_FX &&
            it->x + GAME_ITEM_W * GAME_FX > g->paddle_x) {
            it->active = false;
            emit(g, GAME_EV_ITEM_CATCH, it->type);
            apply_item(g, (game_item_t)it->type);
        } else if (it->y >= FB_H * GAME_FX) {
            it->active = false;
        }
    }
}

static void tick_effects(game_t *g) {
    if (g->size_ticks > 0 && --g->size_ticks == 0) {
        emit(g, GAME_EV_EFFECT_END, g->size_item);
        g->size_item = NO_SIZE;
        set_paddle_w(g, GAME_PADDLE_W);
    }
    if (g->shoot_ticks > 0 && --g->shoot_ticks == 0)
        emit(g, GAME_EV_EFFECT_END, GAME_ITEM_SHOOT);
}

static void move_paddle(game_t *g, const game_input_t *in) {
    if (in->target_x != GAME_NO_TARGET) {
        int32_t want = (int32_t)in->target_x * GAME_FX - g->paddle_w * GAME_FX / 2;
        int32_t maxd = GAME_PADDLE_TOUCH_SPEED * GAME_FX / GAME_TICK_HZ;
        int32_t d = want - g->paddle_x;
        if (d > maxd)
            d = maxd;
        if (d < -maxd)
            d = -maxd;
        g->paddle_x += d;
    } else {
        int32_t sp = GAME_PADDLE_KEY_SPEED * GAME_FX / GAME_TICK_HZ;
        if (in->left && !in->right)
            g->paddle_x -= sp;
        if (in->right && !in->left)
            g->paddle_x += sp;
        int32_t t = in->tilt > 1000 ? 1000 : in->tilt < -1000 ? -1000 : in->tilt;
        g->paddle_x += t * GAME_PADDLE_TILT_SPEED * GAME_FX / (1000 * GAME_TICK_HZ);
    }
    clamp_paddle(g);
}

static void serve(game_t *g) {
    uint32_t r = rng_next(g);
    int idx = 3 + (int)(r % 6); /* 15..40 degrees */
    int hsign = (r >> 8) & 1 ? 1 : -1;
    set_dir(g, &g->balls[0], idx, hsign, -1);
    g->msg[0] = '\0';
    g->state = GAME_ST_PLAY;
    emit(g, GAME_EV_LAUNCH, 0);
}

/* One play tick after the paddle moved. Returns false if it ended the play state. */
static bool play_tick(game_t *g, const game_input_t *in) {
    if (in->fire && game_shooter_active(g))
        fire_shots(g);
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g->balls[i].active && move_ball(g, i) == MOVE_ENDED)
            return false;
    if (!move_shots(g))
        return false;
    tick_effects(g); /* before catching: a fresh effect lasts its full time */
    move_items(g);
    return true;
}

static void pause_game(game_t *g) {
    g->state = GAME_ST_PAUSED;
    freeze(g);
    emit(g, GAME_EV_PAUSE, 1);
}

void game_step(game_t *g, const game_input_t *in) {
    g->n_events = 0;
    g->event_mask = 0;
    g->tick++;

    if (g->break_ticks > 0) {
        /* Quiet: nothing moves, input ignored. */
        g->break_ticks--;
        if (g->break_ticks == 0 && g->state == GAME_ST_BREAK)
            g->state = GAME_ST_READY;
        return;
    }

    switch ((game_state_t)g->state) {
    case GAME_ST_BREAK: /* break_ticks == 0 */
        g->state = GAME_ST_READY;
        /* fall through */
    case GAME_ST_READY:
        if (in->pause) {
            pause_game(g);
            break;
        }
        move_paddle(g, in);
        ball_on_paddle(g);
        if (in->launch)
            serve(g);
        break;
    case GAME_ST_PLAY:
        if (in->pause) {
            pause_game(g);
            break;
        }
        move_paddle(g, in);
        if (g->tune.auto_break_s && ++g->play_ticks >= (uint32_t)g->tune.auto_break_s * GAME_TICK_HZ)
            g->break_requested = true;
        if (g->break_requested)
            g->break_wait++;
        if (play_tick(g, in) && g->break_requested &&
            (all_balls_up(g) || g->break_wait >= GAME_BREAK_WAIT_MAX_TICKS))
            freeze(g); /* every ball heading away from the player (safe to stop), or waited long enough */
        break;
    case GAME_ST_PAUSED:
        if (in->pause || in->launch) {
            /* Resume: back to READY if the ball was resting on the paddle. */
            g->state = any_ball_moving(g) ? GAME_ST_PLAY : GAME_ST_READY;
            emit(g, GAME_EV_PAUSE, 0);
        }
        break;
    case GAME_ST_OVER:
        if (in->launch) { /* a new game with the same tuning */
            uint32_t seed = rng_next(g);
            game_start_tuned(g, seed, 1, &g->tune);
        }
        break;
    case GAME_ST_WON:
        if (in->launch) { /* next lap: stage 1 again, a little faster; score and lives stay */
            if (g->lap < 255)
                g->lap++;
            g->level = 1;
            load_level(g);
            begin_serve(g, "LEVEL 1");
        }
        break;
    }
}

void game_request_break(game_t *g) {
    if (g->break_ticks > 0)
        return;
    if (g->state == GAME_ST_PLAY)
        g->break_requested = true;
    else if (g->state == GAME_ST_READY)
        freeze(g);
    /* BREAK / PAUSED / OVER / WON are quiet already. */
}

bool game_wants_quiet(const game_t *g) {
    return g->break_ticks > 0 || g->state == GAME_ST_BREAK || g->state == GAME_ST_PAUSED ||
           g->state == GAME_ST_OVER || g->state == GAME_ST_WON;
}

uint32_t game_quiet_ticks_left(const game_t *g) { return g->break_ticks; }

bool game_restart_step(uint8_t before, uint8_t after) {
    return (before == GAME_ST_OVER || before == GAME_ST_WON) && after != before;
}

/* ---- Misc ------------------------------------------------------------------------- */

static uint32_t fnv(uint32_t h, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        h ^= (v >> (8 * i)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

uint32_t game_hash(const game_t *g) {
    uint32_t h = 2166136261u;
    h = fnv(h, g->state);
    h = fnv(h, g->level);
    h = fnv(h, g->lives);
    h = fnv(h, g->lap);
    h = fnv(h, g->tune.item_one_in);
    h = fnv(h, g->tune.item_round_robin);
    h = fnv(h, g->tune.speedup_hits);
    h = fnv(h, g->tune.speedup_step);
    h = fnv(h, g->tune.auto_break_s);
    h = fnv(h, g->tune.speed_base);
    h = fnv(h, g->tune.speed_start_max);
    h = fnv(h, g->tune.speed_max);
    h = fnv(h, g->score);
    h = fnv(h, g->rng);
    h = fnv(h, g->tick);
    h = fnv(h, g->break_ticks);
    h = fnv(h, g->play_ticks);
    h = fnv(h, g->break_requested);
    h = fnv(h, (uint8_t)g->speed_px);
    h = fnv(h, g->speed_hits);
    h = fnv(h, g->drop_seq);
    h = fnv(h, (uint8_t)g->break_wait);
    h = fnv(h, (uint8_t)(g->break_wait >> 8));
    h = fnv(h, (uint8_t)(g->break_wait >> 16));
    h = fnv(h, (uint32_t)g->paddle_x);
    h = fnv(h, (uint32_t)g->paddle_w);
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        const game_ball_t *b = &g->balls[i];
        h = fnv(h, b->active);
        h = fnv(h, (uint32_t)b->x);
        h = fnv(h, (uint32_t)b->y);
        h = fnv(h, (uint32_t)b->vx);
        h = fnv(h, (uint32_t)b->vy);
    }
    h = fnv(h, (uint32_t)g->ball_speed);
    for (int i = 0; i < GAME_ITEM_MAX; i++) {
        const game_drop_t *it = &g->items[i];
        h = fnv(h, it->active);
        h = fnv(h, it->type);
        h = fnv(h, (uint32_t)it->x);
        h = fnv(h, (uint32_t)it->y);
    }
    for (int i = 0; i < GAME_SHOT_MAX; i++) {
        const game_shot_t *s = &g->shots[i];
        h = fnv(h, s->active);
        h = fnv(h, (uint32_t)s->x);
        h = fnv(h, (uint32_t)s->y);
        h = fnv(h, (uint32_t)s->vy);
    }
    h = fnv(h, g->size_item);
    h = fnv(h, g->size_ticks);
    h = fnv(h, g->shoot_ticks);
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++)
            h = fnv(h, g->brick_hp[r][c]);
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        h = fnv(h, g->brick_item[r]);
    h = fnv(h, g->bricks_left);
    for (size_t i = 0; i < sizeof g->msg && g->msg[i]; i++)
        h = fnv(h, (uint8_t)g->msg[i]);
    return h;
}

const char *game_event_name(int type) {
    static const char *const names[GAME_EV_COUNT] = {
        "paddle",    "wall",       "brick_hit", "brick_destroyed", "life_lost",
        "level_clear", "game_over", "launch",   "pause",           "item_drop",
        "item_catch", "shot",      "ball_lost", "effect_end",      "brick_solid",
        "game_won"};
    _Static_assert(sizeof names / sizeof names[0] == GAME_EV_COUNT, "one name per event");
    return (type >= 0 && type < GAME_EV_COUNT) ? names[type] : "?";
}
