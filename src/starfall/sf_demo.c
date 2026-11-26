/* sf_demo.c — STARFALL computer player. See sf_demo.h. */
#include "sf_demo.h"

#include <stdlib.h>

#include "fb.h"
#include "util.h"

#define REACT_MIN_MS 180
#define REACT_MAX_MS 560
#define RING_LEAD_MS 150 /* a ring reaches radius 8 about this long after the shell arrives */
#define OVER_RESTART_MS 4000
/* Not too good (user, 2026-11-22: a viewer should see what happens when things go bad): each meteor gets, from a hash of
 * its line and the demo's seed, a height its head must pass before the demo fires at it, and one in IGNORE_ONE_IN is
 * never fired at; one shot in WILD_ONE_IN aims WILD_PX off. */
#define ENGAGE_Y_MIN 70
#define ENGAGE_Y_SPAN 80
#define ENGAGE_LATE_MS 1500 /* fire anyway when it would land this soon after the shell could arrive */
#define IGNORE_ONE_IN 14
#define WILD_ONE_IN 4
#define WILD_PX 16
#define AIM_PX 5

static uint32_t rnd(sf_demo_t *d) { return xorshift32(&d->rng); }

static int rnd_range(sf_demo_t *d, int lo, int hi) { return lo + (int)(rnd(d) % (uint32_t)(hi - lo + 1)); }

void sf_demo_init(sf_demo_t *d, uint32_t seed) {
    d->rng = seed ? seed : 0xC0FFEEu;
    d->seed = d->rng;
    d->next_tick = 0;
}

static uint32_t meteor_hash(const sf_demo_t *d, const sf_meteor_t *m) {
    uint32_t h = d->seed ^ 0x9E3779B9u;
    const int16_t v[4] = {m->x0, m->y0, m->x1, m->y1};
    for (int i = 0; i < 4; i++)
        h = (h ^ (uint16_t)v[i]) * 16777619u;
    return h ^ (h >> 15);
}

void sf_meteor_predict(const sf_meteor_t *m, uint32_t dt, int *x, int *y) {
    int64_t p = (int64_t)m->pos + (int64_t)m->vel * dt;
    int s = (int)(p / SF_FX);
    fb_line_point(m->x0, m->y0, m->x1, m->y1, s > m->n ? m->n : s, x, y);
}

static int isq(int v) { return v * v; }

static uint32_t ticks_left(int32_t pos, int32_t vel, int n) {
    int32_t rest = n * SF_FX - pos;
    return rest <= 0 ? 0 : (uint32_t)(rest / (vel > 0 ? vel : 1));
}

/* Will an existing shell's ring or a live ring catch meteor m? */
static bool covered(const sf_game_t *g, const sf_meteor_t *m) {
    const uint32_t step = SF_RING_STEP_MS * SF_TICK_HZ / 1000;
    for (int i = 0; i < SF_SHELL_MAX; i++) {
        const sf_shell_t *s = &g->shellv[i];
        if (s->state != 1)
            continue;
        uint32_t t0 = ticks_left(s->pos, s->vel, s->n);
        for (int k = 1; k * SF_RING_STEP <= sf_burst_rmax(SF_BURST_SHELL); k++) { /* the ring at each radius step */
            int x, y;
            sf_meteor_predict(m, t0 + (uint32_t)(k - 1) * step, &x, &y);
            if (isq(x - s->x1) + isq(y - s->y1) <= isq(SF_RING_STEP * k + 1))
                return true;
        }
    }
    for (int i = 0; i < SF_BURST_MAX; i++) {
        const sf_burst_t *b = &g->bursts[i];
        int r = sf_burst_radius(b);
        if (!r || b->kind == SF_BURST_IMPACT)
            continue;
        for (uint32_t dt = 0; dt <= 3 * step; dt += step) {
            int x, y;
            sf_meteor_predict(m, dt, &x, &y);
            int rr = r + (int)(dt / step) * SF_RING_STEP;
            if (rr > sf_burst_rmax(b->kind))
                rr = sf_burst_rmax(b->kind);
            if (isq(x - b->x) + isq(y - b->y) <= isq(rr + 1))
                return true;
        }
    }
    return false;
}

static int pick_tower(const sf_game_t *g, int x) {
    int best = -1;
    for (int i = 0; i < SF_TOWERS; i++)
        if (g->tower_up[i] && g->shells[i] > 0 && (best < 0 || abs(sf_tower_x(i) - x) < abs(sf_tower_x(best) - x)))
            best = i;
    return best;
}

static bool target_standing(const sf_game_t *g, int t) {
    return t < SF_DOMES ? g->dome_up[t] : g->tower_up[t - SF_DOMES];
}

void sf_demo_input(sf_demo_t *d, const sf_game_t *g, sf_input_t *in) {
    /* A restarted game counts ticks from 0 again: a next-shot tick further ahead than one reaction belongs to the old
     * game (device, 2026-11-22: the demo did not fire after a game over). */
    if (d->next_tick > g->tick + (uint32_t)REACT_MAX_MS * SF_TICK_HZ / 1000)
        d->next_tick = g->tick;
    if (g->state == SF_ST_OVER) {
        in->start = g->state_ticks >= OVER_RESTART_MS * SF_TICK_HZ / 1000;
        return;
    }
    if (g->state != SF_ST_PLAY || g->tick < d->next_tick || sf_live_shells(g) >= g->tune.max_shells)
        return;
    /* The most threatening uncovered meteor: soonest to land, standing targets first. */
    int best = -1;
    uint32_t best_t = UINT32_MAX;
    for (int i = 0; i < SF_METEOR_MAX; i++) {
        const sf_meteor_t *m = &g->meteors[i];
        if (m->state != 1)
            continue;
        const uint32_t h = meteor_hash(d, m);
        if (h % IGNORE_ONE_IN == 0)
            continue; /* this one gets through */
        uint32_t t = ticks_left(m->pos, m->vel, m->n) + (target_standing(g, m->target) ? 0 : 100000u);
        int hx, hy;
        sf_meteor_head(m, &hx, &hy);
        if (hy < ENGAGE_Y_MIN + (int)((h >> 8) % ENGAGE_Y_SPAN) && t > (uint32_t)ENGAGE_LATE_MS * SF_TICK_HZ / 1000 * 2)
            continue; /* not low enough yet */
        if (t < best_t && !covered(g, m)) /* last: covered() predicts the meteor's path, the costly test */
            best_t = t, best = i;
    }
    if (best < 0)
        return;
    const sf_meteor_t *m = &g->meteors[best];
    const uint32_t lead = RING_LEAD_MS * SF_TICK_HZ / 1000;
    int x = 0, y = 0, tower = -1;
    uint32_t t = 0;
    for (int it = 0; it < 4; it++) { /* fixed-point iteration: aim point ↔ flight time */
        sf_meteor_predict(m, t + lead, &x, &y);
        tower = pick_tower(g, x);
        if (tower < 0)
            return;
        int dx = x - sf_tower_x(tower), dy = y - (SF_TOWER_TOP_Y - 4);
        const uint32_t dist = isqrt64((uint64_t)((int64_t)dx * dx + (int64_t)dy * dy));
        t = dist * SF_TICK_HZ / g->tune.shell_speed;
    }
    if (y > SF_AIM_MAX_Y || t + lead > ticks_left(m->pos, m->vel, m->n) + 20)
        return; /* too late for this one */
    /* Human-ish error: usually a few px, sometimes a clear miss. */
    int err = rnd(d) % WILD_ONE_IN == 0 ? WILD_PX : AIM_PX;
    in->tap = true;
    in->x = (int16_t)(x + rnd_range(d, -err, err));
    in->y = (int16_t)(y + rnd_range(d, -err, err));
    d->next_tick = g->tick + (uint32_t)rnd_range(d, REACT_MIN_MS, REACT_MAX_MS) * SF_TICK_HZ / 1000;
}
