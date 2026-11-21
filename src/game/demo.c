/* demo.c — computer player. See demo.h. */
#include "demo.h"

#include <string.h>

#define MS_TICKS(ms) ((uint32_t)(ms) * GAME_TICK_HZ / 1000u)

static uint32_t xs(game_demo_t *d) {
    uint32_t x = d->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    d->rng = x;
    return x;
}

void game_demo_init(game_demo_t *d, uint32_t seed) {
    memset(d, 0, sizeof *d);
    d->rng = seed ? seed : 0x2545F491u;
    d->last_state = 0xFF;
}

/* Fold x into [lo, hi] as a ball bouncing between two walls would (all 1/256 px). */
static int64_t fold(int64_t x, int64_t lo, int64_t hi) {
    int64_t span = hi - lo;
    if (span <= 0) return lo;
    int64_t p = (x - lo) % (2 * span);
    if (p < 0) p += 2 * span;
    return lo + (p <= span ? p : 2 * span - p);
}

static int32_t col_center(int c) { return game_brick_x(c) + GAME_BRICK_W / 2; }

/* Would a shot going up column c hit a breakable brick? (The lowest brick takes the shot; an unbreakable one shields
 * the column.) */
static bool col_shootable(const game_t *g, int c) {
    for (int r = GAME_BRICK_ROWS - 1; r >= 0; r--)
        if (g->brick_hp[r][c]) return game_brick_breakable(g->brick_hp[r][c]);
    return false;
}

/* Is there a brick above a shot fired at centre x (px)? */
static bool brick_above(const game_t *g, int32_t x) {
    for (int c = 0; c < GAME_BRICK_COLS; c++) {
        int32_t l = game_brick_x(c);
        if (x + GAME_SHOT_W / 2 > l && x - GAME_SHOT_W / 2 < l + GAME_BRICK_W) return col_shootable(g, c);
    }
    return false;
}

/* Shot centres for a paddle whose left edge is at px (px), as game.c fires them: 2 px in from each end. */
static int32_t shot_left(int32_t px) { return px + 2 + GAME_SHOT_W / 2; }
static int32_t shot_right(int32_t px, int w) { return px + w - 2 - GAME_SHOT_W + GAME_SHOT_W / 2; }

/* The paddle centre (px) nearest to `from` that puts one of its shot lanes under a column with bricks; false if none. */
static bool shoot_spot(const game_t *g, int32_t from, int32_t *spot) {
    const int w = g->paddle_w;
    const int32_t lo = GAME_PF_LEFT + w / 2, hi = GAME_PF_RIGHT - w / 2;
    bool found = false;
    for (int c = 0; c < GAME_BRICK_COLS; c++) {
        if (!col_shootable(g, c)) continue;
        int32_t cand[2] = {col_center(c) - (shot_left(0) - w / 2), col_center(c) + (w / 2 - shot_right(0, w))};
        for (int k = 0; k < 2; k++) {
            int32_t pc = cand[k] < lo ? lo : cand[k] > hi ? hi : cand[k];
            int32_t px = pc - w / 2; /* clamped: still under the column? */
            if (!brick_above(g, shot_left(px)) && !brick_above(g, shot_right(px, w))) continue;
            if (!found || (pc > from ? pc - from : from - pc) < (*spot > from ? *spot - from : from - *spot)) *spot = pc;
            found = true;
        }
    }
    return found;
}

/* Ticks until the ball's bottom reaches the paddle row, and the ball centre x there; false if it is not descending. */
static bool landing(const game_ball_t *b, int64_t *ticks, int64_t *cx) {
    if (!b->active || b->vy <= 0) return false;
    const int64_t S = (int64_t)GAME_BALL_SIZE * GAME_FX;
    int64_t dy = (int64_t)GAME_PADDLE_Y * GAME_FX - (b->y + S);
    if (dy < 0) dy = 0;
    int64_t t = dy / b->vy;
    int64_t lo = (int64_t)GAME_PF_LEFT * GAME_FX, hi = (int64_t)GAME_PF_RIGHT * GAME_FX - S;
    *ticks = t;
    *cx = fold(b->x + (int64_t)b->vx * t, lo, hi) + S / 2;
    return true;
}

/* Where the paddle centre must be, relative to the ball centre, to bounce the ball towards a point dx to the side and
 * dy up (1/256 px). Positive = paddle to the right of the ball = the ball leaves to the left. */
static int32_t aim_for(const game_t *g, int64_t dx, int64_t dy) {
    int64_t ratio = (dx < 0 ? -dx : dx) * 100 / dy;                               /* tan of the angle from vertical, x 100 */
    int32_t deg = (int32_t)(ratio <= 100 ? 45 * ratio / 100 : 90 - 4500 / ratio); /* atan, good to a few degrees */
    /* game.c paddle_bounce: 10 degrees at the paddle centre to 60 at half = (paddle + ball) / 2 off centre. */
    const int32_t half = (int32_t)(g->paddle_w + GAME_BALL_SIZE) * GAME_FX / 2;
    int32_t mag = deg <= 10 ? 0 : (deg - 10) * (half / 50);
    if (mag > half - 10 * GAME_FX) mag = half - 10 * GAME_FX; /* keep the ball well on the paddle */
    return dx < 0 ? mag : -mag;
}

void game_demo_input(game_demo_t *d, const game_t *g, game_input_t *in) {
    memset(in, 0, sizeof *in);
    in->target_x = GAME_NO_TARGET;
    if (g->state != d->last_state) {
        d->wait = 0;
        d->last_state = g->state;
    }
    d->wait++;

    switch ((game_state_t)g->state) {
    case GAME_ST_READY:
        if (g->break_ticks == 0 && d->wait >= MS_TICKS(GAME_DEMO_LAUNCH_MS)) in->launch = true;
        return;
    case GAME_ST_OVER:
    case GAME_ST_WON: /* all clear: go on with the next lap */
        if (g->break_ticks == 0 && d->wait >= MS_TICKS(GAME_DEMO_RESTART_MS)) in->launch = true;
        return;
    case GAME_ST_PLAY:
        break;
    default:
        return;
    }
    if (g->break_ticks > 0) return;

    /* Events of the previous step: a paddle hit moves to the next zone, a brick hit resets the stall clock. */
    const int32_t span = (int32_t)g->paddle_w * GAME_FX / 3; /* left/right zone = this far from the paddle centre */
    if (g->event_mask & (1u << GAME_EV_PADDLE)) {
        d->zone = (uint8_t)((d->zone + 1) % 3);
        d->pick++;
        d->jitter = (int32_t)(xs(d) % (uint32_t)(span / 2 + 1)) - span / 4;
    }
    if (g->event_mask & ((1u << GAME_EV_BRICK_HIT) | (1u << GAME_EV_BRICK_DESTROYED))) d->quiet = 0;
    else d->quiet++;

    /* Nearest descending ball. */
    int64_t best_t = -1, best_x = 0;
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        int64_t t, x;
        if (landing(&g->balls[i], &t, &x) && (best_t < 0 || t < best_t)) {
            best_t = t;
            best_x = x;
        }
    }

    /* Aim = where the paddle centre sits relative to the ball. Ball left of centre (aim > 0) bounces left. */
    int32_t aim;
    if (d->quiet >= MS_TICKS(GAME_DEMO_STALL_MS) && best_t >= 0) {
        /* Stalled: aim the bounce at one remaining brick — a different one after every paddle hit (the centre of all of
         * them is no target: with one brick left in each top corner it lies in the empty middle, and the fixed aims
         * made the ball repeat one orbit for ever; stage "Vault", 2026-11-21). */
        int n = 0, tr = 0, tc = 0;
        for (int r = 0; r < GAME_BRICK_ROWS; r++)
            for (int c = 0; c < GAME_BRICK_COLS; c++) n += game_brick_breakable(g->brick_hp[r][c]);
        /* Scramble the pick: taken in plain turn, the target can alternate in step with a ball that lands on two sides by
         * turns, and then it is always the brick out of reach (two top corners stalled for good). */
        int want_i = n ? (int)(((uint32_t)d->pick * 2654435761u >> 16) % (uint32_t)n) : 0;
        for (int r = 0, i = 0; r < GAME_BRICK_ROWS; r++)
            for (int c = 0; c < GAME_BRICK_COLS; c++)
                if (game_brick_breakable(g->brick_hp[r][c]) && i++ == want_i) {
                    tr = r;
                    tc = c;
                }
        /* (Stage layouts never put a brick above an unbreakable one, so a straight line from below is open.) */
        const int64_t dy = (int64_t)(GAME_PADDLE_Y - (game_brick_y(tr) + GAME_BRICK_H)) * GAME_FX;
        const int64_t tx = (int64_t)col_center(tc) * GAME_FX;
        aim = n ? aim_for(g, tx - best_x, dy) : 0;
        /* Near a side wall the paddle cannot get to the far side of the ball. Then play it off that wall: aim at the
         * brick's mirror image behind the wall. (Stage "Lantern": the ball landed by the right wall, the clamped paddle
         * sent it the same wrong way every time.) */
        const int64_t lo = (int64_t)(GAME_PF_LEFT + g->paddle_w / 2) * GAME_FX, hi = (int64_t)(GAME_PF_RIGHT - g->paddle_w / 2) * GAME_FX;
        const int64_t wl = (int64_t)(GAME_PF_LEFT + GAME_BALL_SIZE / 2) * GAME_FX, wr = (int64_t)(GAME_PF_RIGHT - GAME_BALL_SIZE / 2) * GAME_FX;
        if (n && best_x + aim > hi + 2 * GAME_FX) aim = aim_for(g, 2 * wr - tx - best_x, dy);
        else if (n && best_x + aim < lo - 2 * GAME_FX) aim = aim_for(g, 2 * wl - tx - best_x, dy);
        aim += d->jitter / 2;
    } else {
        aim = (int32_t)(d->zone - 1) * -span + d->jitter; /* zone 0: ball on the left part, 1: middle, 2: right part */
    }

    /* A falling item we can catch well before the next ball arrives (travel at the touch speed + margin). */
    int64_t item_x = -1;
    for (int i = 0; i < GAME_ITEM_MAX; i++) {
        const game_drop_t *it = &g->items[i];
        if (!it->active) continue;
        int64_t dy = (int64_t)GAME_PADDLE_Y * GAME_FX - (it->y + (int64_t)GAME_ITEM_H * GAME_FX);
        int64_t t_item = dy > 0 ? dy * GAME_TICK_HZ / ((int64_t)GAME_ITEM_SPEED * GAME_FX) : 0;
        int64_t cx = it->x + (int64_t)GAME_ITEM_W * GAME_FX / 2;
        int64_t far = (cx > best_x ? cx - best_x : best_x - cx) * GAME_TICK_HZ / ((int64_t)GAME_PADDLE_TOUCH_SPEED * GAME_FX);
        if (best_t < 0 || t_item + far + MS_TICKS(300) < best_t) {
            item_x = cx;
            break;
        }
    }

    /* Shooter: when the next ball leaves time, go and stand with a shot lane under the nearest column with bricks. */
    const int32_t pc_now = g->paddle_x / GAME_FX + g->paddle_w / 2;
    int64_t shoot_x = -1;
    int32_t spot;
    if (item_x < 0 && game_shooter_active(g) && shoot_spot(g, pc_now, &spot)) {
        int64_t back = best_t < 0 ? 0 : (spot * (int64_t)GAME_FX > best_x ? spot * (int64_t)GAME_FX - best_x : best_x - spot * (int64_t)GAME_FX);
        int64_t there = spot > pc_now ? spot - pc_now : pc_now - spot;
        int64_t travel = (there * GAME_FX + back) * GAME_TICK_HZ / ((int64_t)GAME_PADDLE_TOUCH_SPEED * GAME_FX);
        if (best_t < 0 || travel + MS_TICKS(GAME_DEMO_SHOOT_MARGIN_MS) < best_t) shoot_x = (int64_t)spot * GAME_FX;
    }

    int64_t want;
    if (item_x >= 0) want = item_x;
    else if (shoot_x >= 0) want = shoot_x;
    else if (best_t >= 0) want = best_x + aim;
    else want = (int64_t)FB_W / 2 * GAME_FX; /* everything is going up: drift back to the middle */
    in->target_x = (int16_t)(want / GAME_FX);

    /* Fire only when a shot would go up under a brick (no wasted shots into empty columns). */
    const int32_t px = g->paddle_x / GAME_FX;
    if (game_shooter_active(g) && d->wait >= MS_TICKS(GAME_DEMO_FIRE_MS) &&
        (brick_above(g, shot_left(px)) || brick_above(g, shot_right(px, g->paddle_w)))) {
        in->fire = true;
        d->wait = 0;
    }
}
