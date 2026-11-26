/* starfall.c — STARFALL rules. See starfall.h. */
#include "starfall.h"

#include <stdlib.h>
#include <string.h>

#include "fb.h"
#include "util.h"

#define MS(ms) ((uint32_t)(ms) * SF_TICK_HZ / 1000u)

#define READY_AUTO_MS 3000  /* auto start: the stop's full refresh and the slow first update fit in this */
#define FIRST_DROP_MS 800
#define BONUS_WAIT_MS 2600  /* bonus count starts after the stop's full refresh */
#define BONUS_DOME_MS 300
#define BONUS_SHELL_MS 80
#define BONUS_END_MS 1200
#define BREAK_AUTO_MS 3000  /* a requested break resumes by itself in auto-start (demo) games */
#define RING_HOLD_MS 360
#define SHELL_FADE_S 300    /* shell trails (dotted) fade fast, steps/s */
#define DRIFTER_SPEED 18    /* px/s */
#define DRIFTER_DROP_MS 2500
#define DRIFTER_W 16
#define DRIFTER_H 7
#define PTS_METEOR 25
#define PTS_DRIFTER 150
#define PTS_DOME 100
#define PTS_SHELL 5

static const int16_t k_dome_x[SF_DOMES] = {32, 76, 178, 222, 324, 368};
static const int16_t k_tower_x[SF_TOWERS] = {127, 273};

int sf_dome_x(int i) { return k_dome_x[i]; }
int sf_tower_x(int i) { return k_tower_x[i]; }

sf_tuning_t sf_default_tuning(void) {
    return (sf_tuning_t){
        .shells_per_tower = 15,
        .shell_speed = 220,
        .fade_steps_s = 60,
        .max_bursts = 6,
        .max_shells = 3,
        .max_falling = 10,
        .auto_start = false,
        .shell_trail = false, /* the dotted trail made scans ~2.7x bigger (plan §13) */
    };
}

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

sf_wave_t sf_wave(int w) {
    if (w < 1)
        w = 1;
    sf_wave_t v;
    v.count = (uint8_t)imin(8 + 2 * (w - 1), 30);
    v.speed = (uint8_t)imin(12 + 2 * (w - 1), 36);
    v.max_falling = (uint8_t)imin(4 + (w - 1) / 2, 10);
    v.split_pct = (uint8_t)(w >= 3 ? imin(10 * (w - 2), 40) : 0);
    v.drifters = (uint8_t)(w >= 9 ? 2 : w >= 5 ? 1 : 0);
    v.gap_ms = (uint16_t)imax(2200 - 150 * (w - 1), 700);
    return v;
}

static uint32_t rnd(sf_game_t *g) { return xorshift32(&g->rng); }

static int rnd_range(sf_game_t *g, int lo, int hi) { return lo + (int)(rnd(g) % (uint32_t)(hi - lo + 1)); }

static void emit(sf_game_t *g, int type, int arg) {
    if (g->n_events < SF_EVENT_MAX)
        g->events[g->n_events++] = (sf_event_t){(uint8_t)type, (uint8_t)arg};
}

static int isqrt32(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (int)r;
}

/* Steps × SF_FX per tick for a line of n steps covering (dx,dy) at v px/s. */
static int32_t line_vel(int dx, int dy, int n, int v) {
    int len = isqrt32((uint32_t)(dx * dx + dy * dy));
    if (len < 1)
        len = 1;
    int64_t num = (int64_t)v * n * SF_FX;
    int32_t vel = (int32_t)(num / ((int64_t)len * SF_TICK_HZ));
    return vel < 1 ? 1 : vel;
}

void sf_meteor_head(const sf_meteor_t *m, int *x, int *y) {
    int s = m->pos / SF_FX;
    fb_line_point(m->x0, m->y0, m->x1, m->y1, s > m->n ? m->n : s, x, y);
}

void sf_shell_head(const sf_shell_t *s, int *x, int *y) {
    int i = s->pos / SF_FX;
    fb_line_point(s->x0, s->y0, s->x1, s->y1, i > s->n ? s->n : i, x, y);
}

int sf_burst_rmax(int kind) { return kind == SF_BURST_SHELL ? 16 : 12; }

static uint32_t burst_life(int kind) {
    return MS(SF_RING_STEP_MS) * (uint32_t)(sf_burst_rmax(kind) / SF_RING_STEP) + MS(RING_HOLD_MS);
}

int sf_burst_radius(const sf_burst_t *b) {
    if (!b->active || b->age >= burst_life(b->kind))
        return 0;
    int r = SF_RING_STEP * (1 + (int)(b->age / MS(SF_RING_STEP_MS)));
    return imin(r, sf_burst_rmax(b->kind));
}

int sf_domes_left(const sf_game_t *g) {
    int n = 0;
    for (int i = 0; i < SF_DOMES; i++)
        n += g->dome_up[i];
    return n;
}

int sf_falling(const sf_game_t *g) {
    int n = 0;
    for (int i = 0; i < SF_METEOR_MAX; i++)
        n += g->meteors[i].state == 1;
    return n;
}

int sf_live_bursts(const sf_game_t *g) {
    int n = 0;
    for (int i = 0; i < SF_BURST_MAX; i++)
        n += g->bursts[i].active;
    return n;
}

int sf_live_shells(const sf_game_t *g) {
    int n = 0;
    for (int i = 0; i < SF_SHELL_MAX; i++)
        n += g->shellv[i].state == 1;
    return n;
}

static void target_point(int t, int *x, int *y) {
    if (t < SF_DOMES)
        *x = k_dome_x[t], *y = SF_GROUND_Y - 6;
    else
        *x = k_tower_x[t - SF_DOMES], *y = SF_TOWER_TOP_Y + 2;
}

/* A standing dome or tower (towers less often); any dome if none stands (never while playing). */
static int pick_target(sf_game_t *g, int avoid) {
    int list[SF_DOMES + SF_TOWERS], n = 0;
    bool tower = rnd(g) % 4 == 0;
    for (int i = 0; i < SF_TOWERS && tower; i++)
        if (g->tower_up[i] && SF_DOMES + i != avoid)
            list[n++] = SF_DOMES + i;
    if (n == 0)
        for (int i = 0; i < SF_DOMES; i++)
            if (g->dome_up[i] && i != avoid)
                list[n++] = i;
    if (n == 0)
        return avoid >= 0 ? avoid : rnd_range(g, 0, SF_DOMES - 1);
    return list[rnd(g) % (uint32_t)n];
}

/* A free meteor slot; with none, a fading trail is dropped (it vanishes at once). -1 if every slot falls. */
static int meteor_slot(sf_game_t *g) {
    int fading = -1;
    for (int i = 0; i < SF_METEOR_MAX; i++) {
        if (g->meteors[i].state == 0)
            return i;
        if (g->meteors[i].state == 2 && fading < 0)
            fading = i;
    }
    return fading;
}

static bool spawn_meteor(sf_game_t *g, int x0, int y0, int target, int speed, int split_pct) {
    int k = meteor_slot(g);
    if (k < 0)
        return false;
    sf_meteor_t *m = &g->meteors[k];
    int x1, y1;
    target_point(target, &x1, &y1);
    memset(m, 0, sizeof *m);
    m->x0 = (int16_t)x0, m->y0 = (int16_t)y0, m->x1 = (int16_t)x1, m->y1 = (int16_t)y1;
    m->n = (int16_t)fb_line_steps(x0, y0, x1, y1);
    m->vel = line_vel(x1 - x0, y1 - y0, m->n, speed);
    m->state = 1;
    m->target = (uint8_t)target;
    if (split_pct && (int)(rnd(g) % 100) < split_pct)
        m->split_at = (int16_t)rnd_range(g, m->n * 30 / 100, m->n * 55 / 100);
    return true;
}

/* Only chain bursts are capped (max_bursts live rings); a shell's ring always appears, as the player paid for it. With no
 * free slot it replaces an impact ring (those destroy nothing), else the oldest chain ring; an impact ring with no free
 * slot is skipped. */
static void add_burst(sf_game_t *g, int x, int y, int kind, int depth) {
    if (kind == SF_BURST_CHAIN && sf_live_bursts(g) >= g->tune.max_bursts)
        return;
    int slot = -1;
    for (int i = 0; i < SF_BURST_MAX && slot < 0; i++)
        if (!g->bursts[i].active)
            slot = i;
    if (slot < 0 && kind == SF_BURST_SHELL) {
        for (int i = 0; i < SF_BURST_MAX && slot < 0; i++)
            if (g->bursts[i].kind == SF_BURST_IMPACT)
                slot = i;
        for (int pass = 0; pass < 2 && slot < 0; pass++) /* the oldest chain ring; if every ring is a shell's, the oldest */
            for (int i = 0; i < SF_BURST_MAX; i++)
                if ((pass == 1 || g->bursts[i].kind != SF_BURST_SHELL) &&
                    (slot < 0 || g->bursts[i].age > g->bursts[slot].age))
                    slot = i;
    }
    if (slot < 0)
        return;
    g->bursts[slot] = (sf_burst_t){(int16_t)x, (int16_t)y, 0, (uint8_t)kind, (uint8_t)depth, true};
    emit(g, SF_EV_BURST, kind);
}

static void fire(sf_game_t *g, int x, int y) {
    x = imax(2, imin(x, 397));
    y = imax(SF_HUD_H + 2, imin(y, SF_AIM_MAX_Y));
    int best = -1;
    for (int i = 0; i < SF_TOWERS; i++)
        if (g->tower_up[i] && g->shells[i] > 0 &&
            (best < 0 || abs(k_tower_x[i] - x) < abs(k_tower_x[best] - x)))
            best = i;
    int slot = -1;
    for (int i = 0; i < SF_SHELL_MAX && slot < 0; i++)
        if (g->shellv[i].state == 0)
            slot = i;
    if (best < 0 || sf_live_shells(g) >= g->tune.max_shells) {
        emit(g, SF_EV_TAP, 0);
        return;
    }
    if (slot < 0) /* a fading trail gives way */
        for (int i = 0; i < SF_SHELL_MAX && slot < 0; i++)
            if (g->shellv[i].state == 2)
                slot = i;
    if (slot < 0) {
        emit(g, SF_EV_TAP, 0);
        return;
    }
    sf_shell_t *s = &g->shellv[slot];
    memset(s, 0, sizeof *s);
    s->x0 = k_tower_x[best], s->y0 = SF_TOWER_TOP_Y - 4, s->x1 = (int16_t)x, s->y1 = (int16_t)y;
    s->n = (int16_t)fb_line_steps(s->x0, s->y0, x, y);
    s->vel = line_vel(x - s->x0, y - s->y0, s->n, g->tune.shell_speed);
    s->state = 1;
    g->shells[best]--;
    g->shots++;
    emit(g, SF_EV_TAP, 1);
}

static void enter(sf_game_t *g, sf_state_t st) {
    g->state = st;
    g->state_ticks = 0;
}

static void new_wave_setup(sf_game_t *g) {
    for (int i = 0; i < SF_TOWERS; i++)
        g->tower_up[i] = true, g->shells[i] = g->tune.shells_per_tower;
    memset(g->meteors, 0, sizeof g->meteors);
    memset(g->shellv, 0, sizeof g->shellv);
    memset(g->bursts, 0, sizeof g->bursts);
    memset(&g->drifter, 0, sizeof g->drifter);
    sf_wave_t w = sf_wave(g->wave);
    g->to_drop = w.count;
    g->drifters_left = w.drifters;
    enter(g, SF_ST_READY);
}

void sf_start(sf_game_t *g, uint32_t seed, const sf_tuning_t *tune) { sf_start_at(g, seed, 1, tune); }

void sf_start_at(sf_game_t *g, uint32_t seed, int wave, const sf_tuning_t *tune) {
    memset(g, 0, sizeof *g);
    g->tune = tune ? *tune : sf_default_tuning();
    if (g->tune.max_bursts > SF_BURST_MAX)
        g->tune.max_bursts = SF_BURST_MAX;
    if (g->tune.max_shells > SF_SHELL_MAX)
        g->tune.max_shells = SF_SHELL_MAX;
    if (g->tune.shell_speed < 1)
        g->tune.shell_speed = 1; /* the demo divides by it */
    g->rng = seed ? seed : 0x9E3779B9u;
    g->wave = (uint16_t)(wave < 1 ? 1 : wave > 999 ? 999 : wave);
    for (int i = 0; i < SF_DOMES; i++)
        g->dome_up[i] = true;
    new_wave_setup(g);
}

static void begin_play(sf_game_t *g) {
    enter(g, SF_ST_PLAY);
    g->next_drop_tick = g->tick + MS(FIRST_DROP_MS);
    sf_wave_t w = sf_wave(g->wave);
    if (w.drifters)
        g->next_drifter_tick = g->tick + MS(rnd_range(g, 6000, 12000));
    emit(g, SF_EV_WAVE_START, g->wave);
}

/* Fades a trail's tail by this tick's share of steps_s. True when the tail has caught up with the head. */
static bool fade(uint32_t tick, int steps_s, int16_t *tail, int32_t pos) {
    int d = (int)(((uint64_t)(tick + 1) * (uint32_t)steps_s) / SF_TICK_HZ - ((uint64_t)tick * (uint32_t)steps_s) / SF_TICK_HZ);
    *tail = (int16_t)(*tail + d);
    return *tail > pos / SF_FX;
}

static void destroy_meteor(sf_game_t *g, sf_meteor_t *m, int depth) {
    int hx, hy;
    sf_meteor_head(m, &hx, &hy);
    m->state = 2;
    m->depth = (uint8_t)depth;
    m->n = (int16_t)imin(m->n, m->pos / SF_FX); /* the trail ends at the head */
    g->meteors_down++;
    g->score += PTS_METEOR * (uint32_t)(1 + imin(depth, 3));
    emit(g, SF_EV_METEOR_DOWN, imin(depth, 255));
    add_burst(g, hx, hy, SF_BURST_CHAIN, depth + 1);
}

static bool in_ring(int cx, int cy, int r, int x, int y) {
    int dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= (r + 1) * (r + 1);
}

static void step_bursts(sf_game_t *g) {
    for (int i = 0; i < SF_BURST_MAX; i++) {
        sf_burst_t *b = &g->bursts[i];
        if (!b->active)
            continue;
        int r = sf_burst_radius(b);
        if (r == 0) {
            b->active = false;
            continue;
        }
        if (b->kind != SF_BURST_IMPACT) {
            for (int k = 0; k < SF_METEOR_MAX; k++) {
                sf_meteor_t *m = &g->meteors[k];
                if (m->state != 1)
                    continue;
                int hx, hy;
                sf_meteor_head(m, &hx, &hy);
                if (in_ring(b->x, b->y, r, hx, hy))
                    destroy_meteor(g, m, b->depth);
            }
            sf_drifter_t *d = &g->drifter;
            if (d->active) {
                int dx = d->x / SF_FX, nx = imax(dx, imin(b->x, dx + DRIFTER_W - 1));
                int ny = imax(d->y, imin(b->y, d->y + DRIFTER_H - 1));
                if (in_ring(b->x, b->y, r, nx, ny)) {
                    d->active = false;
                    g->score += PTS_DRIFTER;
                    emit(g, SF_EV_DRIFTER_DOWN, 0);
                    add_burst(g, dx + DRIFTER_W / 2, d->y + DRIFTER_H / 2, SF_BURST_CHAIN, b->depth + 1);
                }
            }
        }
        b->age++;
    }
}

static void impact(sf_game_t *g, sf_meteor_t *m) {
    m->state = 2;
    m->pos = m->n * SF_FX;
    g->impacts++;
    int t = m->target;
    if (t < SF_DOMES) {
        if (g->dome_up[t]) {
            g->dome_up[t] = false;
            emit(g, SF_EV_DOME_LOST, sf_domes_left(g));
        }
    } else if (g->tower_up[t - SF_DOMES]) {
        g->tower_up[t - SF_DOMES] = false;
        g->shells[t - SF_DOMES] = 0;
        emit(g, SF_EV_TOWER_LOST, t - SF_DOMES);
    }
    add_burst(g, m->x1, m->y1, SF_BURST_IMPACT, 0);
}

static void step_meteors(sf_game_t *g) {
    const sf_wave_t w = sf_wave(g->wave);
    for (int i = 0; i < SF_METEOR_MAX; i++) {
        sf_meteor_t *m = &g->meteors[i];
        if (m->state == 2) {
            if (g->tune.fade_steps_s && fade(g->tick, g->tune.fade_steps_s, &m->tail, m->pos))
                m->state = 0;
            continue;
        }
        if (m->state != 1)
            continue;
        m->pos += m->vel;
        int s = m->pos / SF_FX;
        if (m->split_at && s >= m->split_at) {
            int hx, hy;
            sf_meteor_head(m, &hx, &hy);
            m->state = 2;
            m->n = (int16_t)imin(m->n, s);
            int kids = rnd(g) % 3 == 0 ? 3 : 2, made = 0, avoid = m->target;
            for (int c = 0; c < kids; c++) {
                int t = pick_target(g, c == 0 ? -1 : avoid);
                if (spawn_meteor(g, hx, hy, t, w.speed, 0))
                    made++, avoid = t;
            }
            emit(g, SF_EV_SPLIT, made);
            continue;
        }
        if (s >= m->n)
            impact(g, m);
    }
}

static void step_shells(sf_game_t *g) {
    for (int i = 0; i < SF_SHELL_MAX; i++) {
        sf_shell_t *s = &g->shellv[i];
        if (s->state == 2) {
            if (fade(g->tick, SHELL_FADE_S, &s->tail, s->pos))
                s->state = 0;
        } else if (s->state == 1) {
            s->pos += s->vel;
            if (s->pos / SF_FX >= s->n) {
                s->pos = s->n * SF_FX;
                s->state = 2;
                add_burst(g, s->x1, s->y1, SF_BURST_SHELL, 0);
            }
        }
    }
}

static void step_spawns(sf_game_t *g) {
    const sf_wave_t w = sf_wave(g->wave);
    const int cap = imin(w.max_falling, g->tune.max_falling);
    if (g->to_drop && g->tick >= g->next_drop_tick && sf_falling(g) < cap) {
        const int x = rnd_range(g, 8, 391); /* two draws: in this order (argument order would be unspecified) */
        const int target = pick_target(g, -1);
        if (spawn_meteor(g, x, SF_SPAWN_Y, target, w.speed, w.split_pct))
            g->to_drop--;
        g->next_drop_tick = g->tick + MS(rnd_range(g, w.gap_ms / 2, w.gap_ms * 3 / 2));
    }
    sf_drifter_t *d = &g->drifter;
    if (!d->active && g->drifters_left && g->tick >= g->next_drifter_tick) {
        g->drifters_left--;
        d->active = true;
        d->dir = rnd(g) & 1 ? 1 : -1;
        d->x = (d->dir > 0 ? -DRIFTER_W : FB_W) * SF_FX;
        d->y = (int16_t)rnd_range(g, 26, 46);
        d->drop_ticks = (uint16_t)MS(DRIFTER_DROP_MS / 2);
        g->next_drifter_tick = g->tick + MS(rnd_range(g, 15000, 25000));
        emit(g, SF_EV_DRIFTER_IN, 0);
    }
    if (d->active) {
        d->x += d->dir * (DRIFTER_SPEED * SF_FX / SF_TICK_HZ);
        int x = d->x / SF_FX;
        if (x < -DRIFTER_W || x > FB_W) {
            d->active = false;
        } else if (d->drop_ticks && --d->drop_ticks == 0) {
            d->drop_ticks = (uint16_t)MS(DRIFTER_DROP_MS);
            if (x > 4 && x < FB_W - DRIFTER_W - 4 && sf_falling(g) < g->tune.max_falling)
                spawn_meteor(g, x + DRIFTER_W / 2, d->y + DRIFTER_H, pick_target(g, -1), w.speed, 0);
        }
    }
}

static bool wave_done(const sf_game_t *g) {
    return g->to_drop == 0 && g->drifters_left == 0 && !g->drifter.active && sf_falling(g) == 0 &&
           sf_live_shells(g) == 0 && sf_live_bursts(g) == 0;
}

static void step_play(sf_game_t *g) {
    step_spawns(g);
    step_shells(g);
    step_meteors(g);
    step_bursts(g);
    int f = sf_falling(g), b = sf_live_bursts(g), s = sf_live_shells(g);
    if (f > g->peak_falling) g->peak_falling = (uint16_t)f;
    if (b > g->peak_bursts) g->peak_bursts = (uint16_t)b;
    if (s > g->peak_shells) g->peak_shells = (uint16_t)s;
    if (sf_domes_left(g) == 0) {
        enter(g, SF_ST_OVER);
        emit(g, SF_EV_GAME_OVER, 0);
    } else if (wave_done(g)) {
        g->waves_cleared++;
        memset(g->meteors, 0, sizeof g->meteors); /* the stop's full refresh shows a clean sky */
        memset(g->shellv, 0, sizeof g->shellv);
        g->bonus_domes = g->bonus_shells = 0;
        g->rebuilt = false;
        enter(g, SF_ST_BONUS);
        emit(g, SF_EV_WAVE_CLEAR, g->wave);
    }
}

static void step_bonus(sf_game_t *g) {
    uint32_t t = g->state_ticks;
    if (t < MS(BONUS_WAIT_MS))
        return;
    t -= MS(BONUS_WAIT_MS);
    /* Domes standing when the wave was cleared: a dome rebuilt below is not counted. */
    const int domes = sf_domes_left(g) - (g->rebuilt ? 1 : 0), shells = g->shells[0] + g->shells[1];
    if (g->bonus_domes < domes) {
        if (t >= MS(BONUS_DOME_MS) * (g->bonus_domes + 1u)) {
            g->bonus_domes++;
            g->score += PTS_DOME;
            emit(g, SF_EV_BONUS_TICK, 0);
        }
        return;
    }
    t -= MS(BONUS_DOME_MS) * (uint32_t)domes;
    if (g->bonus_shells < shells) {
        if (t >= MS(BONUS_SHELL_MS) * (g->bonus_shells + 1u)) {
            g->bonus_shells++;
            g->score += PTS_SHELL;
            emit(g, SF_EV_BONUS_TICK, 1);
        }
        return;
    }
    t -= MS(BONUS_SHELL_MS) * (uint32_t)shells;
    if (!g->rebuilt && g->waves_cleared % 3 == 0 && domes < SF_DOMES && t >= MS(400)) {
        g->rebuilt = true;
        for (int i = 0; i < SF_DOMES; i++)
            if (!g->dome_up[i]) {
                g->dome_up[i] = true;
                break;
            }
        emit(g, SF_EV_DOME_REBUILT, 0);
    }
    if (t >= MS(BONUS_END_MS)) {
        g->wave++;
        new_wave_setup(g);
    }
}

void sf_step(sf_game_t *g, const sf_input_t *in) {
    g->n_events = 0;
    const bool go = in->tap || in->start;
    switch (g->state) {
    case SF_ST_READY:
        if (go || (g->tune.auto_start && g->state_ticks >= MS(READY_AUTO_MS)))
            begin_play(g);
        break;
    case SF_ST_PLAY:
        if (in->pause || g->break_asked) {
            g->break_asked = false;
            enter(g, SF_ST_PAUSED);
            emit(g, SF_EV_PAUSE, 1);
            break;
        }
        if (in->tap)
            fire(g, in->x, in->y);
        step_play(g);
        break;
    case SF_ST_BONUS:
        step_bonus(g);
        break;
    case SF_ST_PAUSED:
        if (go || in->pause || (g->tune.auto_start && g->state_ticks >= MS(BREAK_AUTO_MS))) {
            enter(g, SF_ST_PLAY);
            emit(g, SF_EV_PAUSE, 0);
        }
        break;
    case SF_ST_OVER:
        if (go && g->state_ticks >= MS(1000)) {
            sf_tuning_t tune = g->tune;
            uint32_t seed = rnd(g);
            sf_start(g, seed, &tune);
        }
        break;
    }
    g->state_ticks++;
    if (g->state != SF_ST_PAUSED) /* a pause stops the game clock, so spawn times stay as far away */
        g->tick++;
}

bool sf_wants_quiet(const sf_game_t *g) { return g->state != SF_ST_PLAY; }

void sf_request_break(sf_game_t *g) {
    if (g->state == SF_ST_PLAY)
        g->break_asked = true; /* paused in sf_step, so the pause event reaches the caller (a step clears the list) */
}

/* FNV-1a over the state's fields, member by member: raw bytes would include padding, which struct copies and compound
 * literals leave undefined. Everything up to the event list (statistics excluded). */
uint32_t sf_hash(const sf_game_t *g) {
    uint32_t h = 2166136261u;
    const sf_tuning_t *t = &g->tune;
    h = fnv_mix(h, (uint32_t)g->state);
    h = fnv_mix(h, t->shells_per_tower);
    h = fnv_mix(h, t->shell_speed);
    h = fnv_mix(h, t->fade_steps_s);
    h = fnv_mix(h, t->max_bursts);
    h = fnv_mix(h, t->max_shells);
    h = fnv_mix(h, t->max_falling);
    h = fnv_mix(h, t->auto_start);
    h = fnv_mix(h, t->shell_trail);
    h = fnv_mix(h, g->rng);
    h = fnv_mix(h, g->tick);
    h = fnv_mix(h, g->score);
    h = fnv_mix(h, g->wave);
    h = fnv_mix(h, g->waves_cleared);
    for (int i = 0; i < SF_DOMES; i++)
        h = fnv_mix(h, g->dome_up[i]);
    for (int i = 0; i < SF_TOWERS; i++)
        h = fnv_mix(h, (uint32_t)g->tower_up[i] | (uint32_t)g->shells[i] << 8);
    h = fnv_mix(h, (uint32_t)g->to_drop | (uint32_t)g->drifters_left << 8);
    h = fnv_mix(h, g->next_drop_tick);
    h = fnv_mix(h, g->next_drifter_tick);
    h = fnv_mix(h, g->state_ticks);
    h = fnv_mix(h, (uint32_t)g->bonus_domes | (uint32_t)g->bonus_shells << 8 | (uint32_t)g->rebuilt << 16 |
                   (uint32_t)g->break_asked << 24);
    for (int i = 0; i < SF_METEOR_MAX; i++) {
        const sf_meteor_t *m = &g->meteors[i];
        h = fnv_mix(h, (uint16_t)m->x0 | (uint32_t)(uint16_t)m->y0 << 16);
        h = fnv_mix(h, (uint16_t)m->x1 | (uint32_t)(uint16_t)m->y1 << 16);
        h = fnv_mix(h, (uint16_t)m->n | (uint32_t)(uint16_t)m->tail << 16);
        h = fnv_mix(h, (uint32_t)m->pos);
        h = fnv_mix(h, (uint32_t)m->vel);
        h = fnv_mix(h, (uint16_t)m->split_at | (uint32_t)m->state << 16 | (uint32_t)m->target << 24);
        h = fnv_mix(h, m->depth);
    }
    for (int i = 0; i < SF_SHELL_MAX; i++) {
        const sf_shell_t *s = &g->shellv[i];
        h = fnv_mix(h, (uint16_t)s->x0 | (uint32_t)(uint16_t)s->y0 << 16);
        h = fnv_mix(h, (uint16_t)s->x1 | (uint32_t)(uint16_t)s->y1 << 16);
        h = fnv_mix(h, (uint16_t)s->n | (uint32_t)(uint16_t)s->tail << 16);
        h = fnv_mix(h, (uint32_t)s->pos);
        h = fnv_mix(h, (uint32_t)s->vel);
        h = fnv_mix(h, s->state);
    }
    for (int i = 0; i < SF_BURST_MAX; i++) {
        const sf_burst_t *b = &g->bursts[i];
        h = fnv_mix(h, (uint16_t)b->x | (uint32_t)(uint16_t)b->y << 16);
        h = fnv_mix(h, b->age | (uint32_t)b->kind << 16 | (uint32_t)b->depth << 24);
        h = fnv_mix(h, b->active);
    }
    const sf_drifter_t *d = &g->drifter;
    h = fnv_mix(h, (uint32_t)d->x);
    h = fnv_mix(h, (uint16_t)d->y | (uint32_t)(uint8_t)d->dir << 16 | (uint32_t)d->active << 24);
    h = fnv_mix(h, d->drop_ticks);
    return h;
}

const char *sf_event_name(int type) {
    static const char *const k[SF_EV_COUNT] = {"tap", "burst", "meteor_down", "split", "drifter_in", "drifter_down",
                                               "dome_lost", "tower_lost", "wave_start", "wave_clear", "bonus_tick",
                                               "dome_rebuilt", "game_over", "pause"};
    return type >= 0 && type < SF_EV_COUNT ? k[type] : "?";
}
