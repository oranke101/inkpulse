/* test_sf_core.c — STARFALL rules: determinism, firing, rings and chains, impacts, waves and bonus, caps, trail fading. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fb.h"
#include "sf_sfx.h"
#include "starfall.h"

#include "test_game_util.h"

#define SEC(s) ((s) * SF_TICK_HZ)

static sf_input_t none(void) { return (sf_input_t){0}; }

static void run(sf_game_t *g, int ticks) {
    sf_input_t in = none();
    for (int i = 0; i < ticks; i++)
        sf_step(g, &in);
}

static bool sf_has(const sf_game_t *g, int type, int *arg) {
    for (int i = 0; i < g->n_events; i++)
        if (g->events[i].type == type) {
            if (arg)
                *arg = g->events[i].arg;
            return true;
        }
    return false;
}

static void sf_play(sf_game_t *g, uint32_t seed, const sf_tuning_t *t) {
    sf_start(g, seed, t);
    CHECK(g->state == SF_ST_READY && sf_wants_quiet(g));
    sf_input_t in = {.start = true};
    sf_step(g, &in);
    CHECK(g->state == SF_ST_PLAY && !sf_wants_quiet(g) && sf_has(g, SF_EV_WAVE_START, NULL));
}

static sf_input_t random_tap(uint32_t *s) {
    sf_input_t in = none();
    uint32_t r = xs(s);
    if (r % 90 == 0) {
        in.tap = true;
        in.x = (int16_t)((r >> 8) % 420) - 10;
        in.y = (int16_t)((r >> 18) % 260) - 10;
    }
    in.start = (r >> 4) % 400 == 0;
    in.pause = (r >> 13) % 20000 == 0;
    return in;
}

static void test_deterministic(void) {
    static sf_game_t a, b;
    sf_start(&a, 42, NULL);
    sf_start(&b, 42, NULL);
    uint32_t sa = 7, sb = 7;
    for (int i = 0; i < SEC(600); i++) {
        sf_input_t ia = random_tap(&sa), ib = random_tap(&sb);
        sf_step(&a, &ia);
        sf_step(&b, &ib);
        if (i % 1000 == 0)
            CHECK(sf_hash(&a) == sf_hash(&b));
    }
    CHECK(sf_hash(&a) == sf_hash(&b));
}

/* The hash covers the state, not padding bytes: equal games hash equal whatever their padding holds (regression: it hashed
 * raw bytes, and a tuning copied from a caller's struct, or a compound-literal burst, could carry undefined padding). */
static void test_hash_ignores_padding(void) {
    static sf_game_t a, b;
    sf_tuning_t ta, tb;
    memset(&ta, 0x00, sizeof ta);
    memset(&tb, 0xA5, sizeof tb);
    const sf_tuning_t d = sf_default_tuning();
    ta.shells_per_tower = tb.shells_per_tower = d.shells_per_tower;
    ta.shell_speed = tb.shell_speed = d.shell_speed;
    ta.fade_steps_s = tb.fade_steps_s = d.fade_steps_s;
    ta.max_bursts = tb.max_bursts = d.max_bursts;
    ta.max_shells = tb.max_shells = d.max_shells;
    ta.max_falling = tb.max_falling = d.max_falling;
    ta.auto_start = tb.auto_start = d.auto_start;
    ta.shell_trail = tb.shell_trail = d.shell_trail;
    sf_play(&a, 9, &ta);
    sf_play(&b, 9, &tb);
    CHECK(sf_hash(&a) == sf_hash(&b));
    /* Padding inside the burst slots (after the last member) and between the game's own members. */
    const size_t burst_end = offsetof(sf_burst_t, active) + sizeof(bool);
    for (int i = 0; i < SF_BURST_MAX; i++)
        memset((uint8_t *)&b.bursts[i] + burst_end, 0x5A, sizeof(sf_burst_t) - burst_end);
    const size_t drifter_end = offsetof(sf_drifter_t, active) + sizeof(bool);
    memset((uint8_t *)&b.drifter + drifter_end, 0x5A, sizeof(sf_drifter_t) - drifter_end);
    CHECK(sf_hash(&a) == sf_hash(&b));
    /* A real difference still shows. */
    b.bursts[3].age++;
    CHECK(sf_hash(&a) != sf_hash(&b));
    b.bursts[3].age--;
    b.tune.max_falling++;
    CHECK(sf_hash(&a) != sf_hash(&b));
}

/* A shell speed of 0 (starfall_headless --shell-speed 0) is raised to 1 px/s: the demo divides by it (regression). */
static void test_shell_speed_at_least_one(void) {
    static sf_game_t g;
    sf_tuning_t t = sf_default_tuning();
    t.shell_speed = 0;
    sf_start_at(&g, 3, 2, &t);
    CHECK(g.tune.shell_speed == 1);
    t.shell_speed = 1;
    sf_start_at(&g, 3, 2, &t);
    CHECK(g.tune.shell_speed == 1);
}

/* A tap fires at once from the nearer tower: the tap event (beep) and the crosshair come in the same tick. */
static void test_tap_fires(void) {
    static sf_game_t g;
    static uint8_t fb[FB_SIZE];
    sf_play(&g, 1, NULL);
    sf_input_t in = {.tap = true, .x = 300, .y = 100};
    sf_step(&g, &in);
    int arg = -1;
    CHECK(sf_has(&g, SF_EV_TAP, &arg) && arg == 1);
    CHECK(g.shells[1] == g.tune.shells_per_tower - 1 && g.shells[0] == g.tune.shells_per_tower);
    CHECK(sf_live_shells(&g) == 1);
    sf_render(&g, fb);
    CHECK(fb_get(fb, 297, 97) && fb_get(fb, 303, 103) && fb_get(fb, 297, 103) && fb_get(fb, 303, 97));
    /* It bursts at the aim point after its flight: distance / speed. */
    int dx = 300 - sf_tower_x(1), dy = 100 - (SF_TOWER_TOP_Y - 4);
    int flight = (int)(SF_TICK_HZ * __builtin_sqrt((double)(dx * dx + dy * dy)) / g.tune.shell_speed);
    run(&g, flight - 3);
    CHECK(sf_live_bursts(&g) == 0);
    run(&g, 8);
    CHECK(sf_live_bursts(&g) == 1 && g.bursts[0].x == 300 && g.bursts[0].y == 100 && g.bursts[0].kind == SF_BURST_SHELL);
    /* Taps below the aim floor aim at it; outside the screen are clamped. */
    in = (sf_input_t){.tap = true, .x = -40, .y = 239};
    sf_step(&g, &in);
    bool found = false;
    for (int i = 0; i < SF_SHELL_MAX; i++)
        if (g.shellv[i].state == 1 && g.shellv[i].x1 == 2 && g.shellv[i].y1 == SF_AIM_MAX_Y)
            found = true;
    CHECK(found);
}

static void test_shell_caps(void) {
    static sf_game_t g;
    sf_tuning_t t = sf_default_tuning();
    t.shells_per_tower = 2;
    sf_play(&g, 3, &t);
    int fired = 0, dud = 0;
    for (int k = 0; k < 8; k++) {
        sf_input_t in = {.tap = true, .x = 60, .y = 30};
        sf_step(&g, &in);
        int arg = -1;
        CHECK(sf_has(&g, SF_EV_TAP, &arg));
        arg ? fired++ : dud++;
        CHECK(sf_live_shells(&g) <= t.max_shells);
        run(&g, SEC(2));
    }
    CHECK(fired == 4 && dud == 4); /* 2 per tower, then nothing */
    CHECK(g.shells[0] == 0 && g.shells[1] == 0);
    /* In-flight cap: rapid taps never put more than max_shells up. */
    sf_play(&g, 3, NULL);
    for (int k = 0; k < 10; k++) {
        sf_input_t in = {.tap = true, .x = 10 + 30 * k, .y = 20};
        sf_step(&g, &in);
        CHECK(sf_live_shells(&g) <= g.tune.max_shells);
    }
    CHECK(sf_live_shells(&g) == g.tune.max_shells);
}

/* Put one falling meteor with its head at (hx,hy), heading for dome 0. */
static sf_meteor_t *place_meteor(sf_game_t *g, int slot, int x0, int y0, int target_dome) {
    sf_meteor_t *m = &g->meteors[slot];
    memset(m, 0, sizeof *m);
    m->x0 = (int16_t)x0, m->y0 = (int16_t)y0;
    m->x1 = (int16_t)sf_dome_x(target_dome), m->y1 = SF_GROUND_Y - 6;
    m->n = (int16_t)fb_line_steps(m->x0, m->y0, m->x1, m->y1);
    m->vel = 1;
    m->pos = 0;
    m->state = 1;
    m->target = (uint8_t)target_dome;
    return m;
}

static void quiet_wave(sf_game_t *g) { /* nothing else drops during the test */
    g->to_drop = 0;
    g->drifters_left = 0;
}

static void test_ring_and_chain(void) {
    static sf_game_t g;
    sf_play(&g, 5, NULL);
    quiet_wave(&g);
    place_meteor(&g, 0, 100, 60, 0);
    place_meteor(&g, 1, 113, 60, 1);  /* 18 px from the shell's ring, 13 from the first meteor: only the chain gets it */
    place_meteor(&g, 2, 200, 60, 2);  /* far: survives */
    g.bursts[0] = (sf_burst_t){95, 60, 0, SF_BURST_SHELL, 0, true};
    uint32_t score0 = g.score;
    sf_input_t in = none();
    int downs = 0, max_depth = -1;
    for (int i = 0; i < SEC(2); i++) {
        sf_step(&g, &in);
        for (int k = 0; k < g.n_events; k++)
            if (g.events[k].type == SF_EV_METEOR_DOWN)
                downs++, max_depth = g.events[k].arg > max_depth ? g.events[k].arg : max_depth;
    }
    CHECKF(downs == 2 && max_depth == 1, "downs %d depth %d\n", downs, max_depth);
    CHECK(g.meteors[0].state != 1 && g.meteors[1].state != 1 && g.meteors[2].state == 1);
    CHECK(g.score == score0 + 25 + 50);
    CHECK(g.meteors_down == 2);
    /* Burst radius steps and ends. */
    sf_burst_t b = {0, 0, 0, SF_BURST_SHELL, 0, true};
    int last = 0, steps = 0;
    for (int age = 0; age < SEC(2); age++) {
        b.age = (uint16_t)age;
        int r = sf_burst_radius(&b);
        if (r != last && r) {
            steps++;
            CHECK(r == last + SF_RING_STEP);
        }
        if (r == 0 && last)
            break;
        last = r;
    }
    CHECK(steps == 4 && last == 16);
    /* Impact rings destroy nothing. */
    sf_play(&g, 6, NULL);
    quiet_wave(&g);
    place_meteor(&g, 0, 100, 60, 0);
    g.bursts[0] = (sf_burst_t){100, 60, 0, SF_BURST_IMPACT, 0, true};
    run(&g, SEC(1));
    CHECK(g.meteors[0].state == 1);
}

/* The chain-burst cap: a destroyed meteor beyond max_bursts gives no new ring, but is still destroyed. */
static void test_burst_cap(void) {
    static sf_game_t g;
    sf_tuning_t t = sf_default_tuning();
    t.max_bursts = 2;
    sf_play(&g, 9, &t);
    quiet_wave(&g);
    for (int k = 0; k < 6; k++)
        place_meteor(&g, k, 100 + 3 * k, 60, k);
    g.bursts[0] = (sf_burst_t){105, 61, 0, SF_BURST_SHELL, 0, true};
    sf_input_t in = none();
    for (int i = 0; i < SEC(2); i++) {
        sf_step(&g, &in);
        CHECK(sf_live_bursts(&g) <= 2);
    }
    for (int k = 0; k < 6; k++)
        CHECK(g.meteors[k].state != 1);
}

static void hold_rings(sf_game_t *g) {
    for (int i = 0; i < SF_BURST_MAX; i++)
        if (g->bursts[i].active && g->bursts[i].kind != SF_BURST_SHELL) g->bursts[i].age = 0;
}

/* A shell always bursts, even with the cap reached and every slot taken: the player paid for it (the cap skips chain
 * bursts only). With free slots it takes one; with none, it replaces an impact ring, else the oldest ring. */
static void test_shell_burst_beyond_cap(void) {
    static sf_game_t g;
    sf_tuning_t t = sf_default_tuning();
    t.max_bursts = 2;
    sf_play(&g, 9, &t);
    quiet_wave(&g);
    g.bursts[0] = (sf_burst_t){50, 60, 0, SF_BURST_CHAIN, 1, true};
    g.bursts[1] = (sf_burst_t){150, 60, 0, SF_BURST_CHAIN, 1, true};
    sf_input_t in = none();
    in.tap = true, in.x = 300, in.y = 80;
    sf_step(&g, &in);
    in = none();
    for (int i = 0; i < SEC(3) && sf_live_shells(&g) > 0; i++) {
        hold_rings(&g); /* the preset rings stay up until the shell bursts */
        sf_step(&g, &in);
    }
    int shells = 0;
    for (int i = 0; i < SF_BURST_MAX; i++) shells += g.bursts[i].active && g.bursts[i].kind == SF_BURST_SHELL;
    CHECK(shells == 1);
    /* Every slot taken: an impact ring gives way first. */
    sf_play(&g, 9, &t);
    quiet_wave(&g);
    for (int i = 0; i < SF_BURST_MAX; i++)
        g.bursts[i] = (sf_burst_t){(int16_t)(20 + 40 * i), 60, (uint16_t)i, i == 5 ? SF_BURST_IMPACT : SF_BURST_CHAIN, 1, true};
    in = none();
    in.tap = true, in.x = 300, in.y = 80;
    sf_step(&g, &in);
    in = none();
    for (int i = 0; i < SEC(3) && sf_live_shells(&g) > 0; i++) {
        hold_rings(&g); /* the preset rings stay up until the shell bursts */
        sf_step(&g, &in);
    }
    int impacts = 0;
    shells = 0;
    for (int i = 0; i < SF_BURST_MAX; i++) {
        shells += g.bursts[i].active && g.bursts[i].kind == SF_BURST_SHELL;
        impacts += g.bursts[i].active && g.bursts[i].kind == SF_BURST_IMPACT;
    }
    CHECK(shells == 1 && impacts == 0);
}

static void test_impact_and_game_over(void) {
    static sf_game_t g;
    sf_play(&g, 11, NULL);
    quiet_wave(&g);
    for (int d = 0; d < SF_DOMES; d++) {
        sf_meteor_t *m = place_meteor(&g, d, sf_dome_x(d), 100, d);
        m->vel = SF_FX * 2;
    }
    int lost = 0, over = 0;
    sf_input_t in = none();
    for (int i = 0; i < SEC(3) && g.state == SF_ST_PLAY; i++) {
        sf_step(&g, &in);
        for (int k = 0; k < g.n_events; k++)
            lost += g.events[k].type == SF_EV_DOME_LOST;
        over += sf_has(&g, SF_EV_GAME_OVER, NULL);
    }
    CHECKF(lost == SF_DOMES && over == 1, "lost %d over %d st %d\n", lost, over, g.state);
    CHECK(1 && g.state == SF_ST_OVER && sf_domes_left(&g) == 0 && sf_wants_quiet(&g));
    CHECK(g.impacts == SF_DOMES);
    /* A tap restarts only after a second (so the tap that lost is not taken as a restart). */
    sf_input_t tap = {.tap = true, .x = 10, .y = 10};
    sf_step(&g, &tap);
    CHECK(g.state == SF_ST_OVER);
    run(&g, SEC(1));
    sf_step(&g, &tap);
    CHECK(g.state == SF_ST_READY && g.wave == 1 && sf_domes_left(&g) == SF_DOMES && g.score == 0);
    /* A tower hit loses its shells for the rest of the wave; the next wave rebuilds it. */
    sf_play(&g, 12, NULL);
    quiet_wave(&g);
    sf_meteor_t *m = place_meteor(&g, 0, sf_tower_x(0), 100, 0);
    m->target = SF_DOMES + 0;
    m->x1 = (int16_t)sf_tower_x(0), m->y1 = SF_TOWER_TOP_Y + 2;
    m->n = (int16_t)fb_line_steps(m->x0, m->y0, m->x1, m->y1);
    m->vel = SF_FX * 2;
    run(&g, SEC(2));
    CHECK(!g.tower_up[0] && g.shells[0] == 0 && sf_domes_left(&g) == SF_DOMES);
}

/* Wave end → BONUS (quiet: the panel cleans once) → READY for the next wave; the bonus adds 100 per dome, 5 per shell. */
static void test_wave_cycle_and_bonus(void) {
    static sf_game_t g;
    sf_tuning_t t = sf_default_tuning();
    t.auto_start = true;
    sf_play(&g, 13, &t);
    quiet_wave(&g);
    g.dome_up[2] = false;
    g.shells[0] = 3, g.shells[1] = 4;
    uint32_t score0 = g.score;
    sf_input_t in = none();
    sf_step(&g, &in);
    CHECK(g.state == SF_ST_BONUS && sf_has(&g, SF_EV_WAVE_CLEAR, NULL));
    int quiet_edges = 0, ticks = 0;
    bool was_quiet = true;
    while (g.state != SF_ST_PLAY && ticks < SEC(20)) {
        sf_step(&g, &in);
        ticks++;
        bool q = sf_wants_quiet(&g);
        quiet_edges += q && !was_quiet;
        was_quiet = q;
    }
    CHECK(quiet_edges == 0); /* BONUS → READY → PLAY stays quiet until play: one clean per stop */
    CHECK(g.state == SF_ST_PLAY && g.wave == 2);
    CHECK(g.score == score0 + 5 * 100 + 7 * 5);
    CHECK(g.shells[0] == t.shells_per_tower && g.tower_up[0] && g.tower_up[1]);
    CHECK(sf_domes_left(&g) == 5); /* rebuilt only every third wave */
    /* Every third cleared wave rebuilds one dome. */
    g.waves_cleared = 2;
    quiet_wave(&g);
    memset(g.meteors, 0, sizeof g.meteors);
    const uint32_t score1 = g.score;
    const int shells1 = g.shells[0] + g.shells[1];
    int dome_ticks = 0, last_sound = -1;
    for (int i = 0; i < SEC(20) && g.state != SF_ST_READY; i++) {
        sf_step(&g, &in);
        for (int e = 0; e < g.n_events; e++) {
            dome_ticks += g.events[e].type == SF_EV_BONUS_TICK && g.events[e].arg == 0;
            last_sound = g.events[e].type;
        }
    }
    CHECK(sf_domes_left(&g) == 6 && g.wave == 3);
    /* The rebuilt dome is not counted: five dome ticks, and the rebuilt jingle is the last sound (not cut by a tick). */
    CHECK(dome_ticks == 5);
    CHECK(g.score == score1 + 5 * 100 + (uint32_t)shells1 * 5);
    CHECK(last_sound == SF_EV_DOME_REBUILT);
}

/* Long random play: caps hold, trails stay on their lines, nothing leaves the screen, sounds are valid. */
static void test_invariants(void) {
    static sf_game_t g;
    sf_tuning_t t = sf_default_tuning();
    t.auto_start = true;
    for (uint32_t seed = 1; seed <= 6; seed++) {
        sf_start_at(&g, seed, (int)(1 + 3 * (seed - 1)), &t); /* later waves too */
        CHECK(g.to_drop == sf_wave(g.wave).count);
        uint32_t s = seed * 77;
        for (int i = 0; i < SEC(400); i++) {
            sf_input_t in = random_tap(&s);
            in.pause = false;
            sf_step(&g, &in);
            CHECK(sf_falling(&g) <= t.max_falling + 2 * 3); /* splits may add children over the drop cap */
            CHECK(sf_live_shells(&g) <= t.max_shells && sf_live_bursts(&g) <= SF_BURST_MAX);
            for (int k = 0; k < SF_METEOR_MAX; k++) {
                const sf_meteor_t *m = &g.meteors[k];
                if (!m->state)
                    continue;
                CHECK(m->tail >= 0 && m->pos >= 0);
                CHECK(m->state == 2 || m->tail <= m->pos / SF_FX + 1);
                int x, y;
                sf_meteor_head(m, &x, &y);
                CHECK(x >= 0 && x < FB_W && y >= SF_SPAWN_Y && y < SF_GROUND_Y);
            }
            for (int k = 0; k < g.n_events; k++) {
                game_sfx_t sfx;
                if (sf_sfx(&g, &g.events[k], &sfx)) {
                    CHECK(sfx.n >= 1 && sfx.n <= GAME_SFX_NOTES_MAX && sfx.duty_pct >= 1 && sfx.duty_pct <= 50);
                    CHECK(sfx.jingle || sfx.n <= 3);
                }
            }
            if (g.state == SF_ST_OVER)
                break;
        }
    }
}

static int ink(const uint8_t *fb) {
    int n = 0;
    for (int i = SF_HUD_H * FB_STRIDE; i < FB_SIZE; i++) /* below the HUD (the score changes) */
        n += __builtin_popcount(fb[i]);
    return n;
}

/* A destroyed trail fades from the tail (each frame erases a few pixels, never all at once); with fading off it stays
 * until the wave ends. */
static void test_trail_fade(void) {
    static sf_game_t g;
    static uint8_t a[FB_SIZE], b[FB_SIZE];
    for (int mode = 0; mode < 2; mode++) {
        sf_tuning_t t = sf_default_tuning();
        t.fade_steps_s = mode ? 0 : 60;
        sf_play(&g, 21, &t);
        quiet_wave(&g);
        sf_meteor_t *m = place_meteor(&g, 0, 60, 20, 0);
        m->pos = 150 * SF_FX;
        place_meteor(&g, 1, 390, 20, 5)->vel = 0; /* keeps the wave going */
        g.meteors[1].vel = 0;
        sf_render(&g, a);
        int full = ink(a);
        int hx, hy;
        sf_meteor_head(m, &hx, &hy);
        g.bursts[0] = (sf_burst_t){(int16_t)hx, (int16_t)hy, 0, SF_BURST_SHELL, 0, true};
        run(&g, 1);
        CHECK(g.meteors[0].state == 2);
        g.bursts[0].active = false;
        memset(&g.bursts[1], 0, sizeof g.bursts[1] * (SF_BURST_MAX - 1));
        sf_render(&g, a);
        int prev = ink(a);
        CHECK(prev < full);
        int max_drop = 0;
        for (int f = 0; f < 200; f++) { /* 20 ms frames, 4 s */
            run(&g, 4);
            sf_render(&g, b);
            int now = ink(b);
            CHECK(now <= prev);
            if (prev - now > max_drop)
                max_drop = prev - now;
            prev = now;
        }
        if (mode == 0) {
            CHECK(g.meteors[0].state == 0); /* 150 steps at 60/s: gone after 2.5 s */
            CHECK(max_drop <= 3);            /* ~1.2 px per 20 ms frame */
        } else {
            CHECK(g.meteors[0].state == 2 && max_drop == 0); /* still all there */
        }
    }
}

static void test_wave_table(void) {
    sf_wave_t p = sf_wave(1);
    CHECK(p.count == 8 && p.speed == 12 && p.split_pct == 0 && p.drifters == 0);
    for (int w = 2; w <= 60; w++) {
        sf_wave_t v = sf_wave(w);
        CHECK(v.count >= p.count && v.speed >= p.speed && v.max_falling >= p.max_falling && v.gap_ms <= p.gap_ms);
        CHECK(v.speed <= 36 && v.max_falling <= 10 && v.split_pct <= 40 && v.count <= 30);
        p = v;
    }
    CHECK(sf_wave(5).drifters == 1 && sf_wave(3).split_pct > 0);
    CHECK(sf_wave(0).count == sf_wave(1).count);
}

static void test_pause_and_break(void) {
    static sf_game_t g;
    sf_play(&g, 31, NULL);
    sf_input_t p = {.pause = true};
    sf_step(&g, &p);
    CHECK(g.state == SF_ST_PAUSED && sf_wants_quiet(&g));
    run(&g, SEC(10));
    CHECK(g.state == SF_ST_PAUSED); /* a normal game waits */
    sf_input_t tap = {.tap = true, .x = 100, .y = 100};
    sf_step(&g, &tap);
    CHECK(g.state == SF_ST_PLAY && sf_live_shells(&g) == 0); /* the resuming tap does not fire */
    /* The break pauses on the next step, with the pause event in that step's list, so the device plays its beep
     * (regression: the event was emitted outside a step and the next step cleared it unheard). */
    sf_request_break(&g);
    sf_step(&g, &(sf_input_t){0});
    int arg = -1;
    CHECK(g.state == SF_ST_PAUSED && sf_has(&g, SF_EV_PAUSE, &arg) && arg == 1);
    game_sfx_t fx;
    CHECK(sf_sfx(&g, &(sf_event_t){SF_EV_PAUSE, 1}, &fx) && fx.n >= 1); /* and it has a sound */
    run(&g, SEC(10));
    CHECK(g.state == SF_ST_PAUSED); /* a normal game waits */
    sf_request_break(&g);              /* already stopped: nothing */
    sf_step(&g, &tap);
    CHECK(g.state == SF_ST_PLAY);
    sf_step(&g, &(sf_input_t){0});
    CHECK(g.state == SF_ST_PLAY); /* no break left over */
    sf_tuning_t t = sf_default_tuning();
    t.auto_start = true;
    sf_play(&g, 32, &t);
    sf_request_break(&g);
    run(&g, SEC(4));
    CHECK(g.state == SF_ST_PLAY); /* demo resumes by itself */
}

/* A pause freezes the spawn clock: the next meteor and the drifter are as far away after a 30 s pause as before it. */
static void test_pause_keeps_spawn_timers(void) {
    static sf_game_t g;
    sf_start_at(&g, 41, 6, NULL);
    sf_input_t start = {.start = true};
    sf_step(&g, &start);
    run(&g, SEC(1)); /* before the first drop and the drifter */
    CHECK(g.state == SF_ST_PLAY && g.drifters_left == 1 && g.to_drop > 0);
    const int32_t drop0 = (int32_t)(g.next_drop_tick - g.tick), drift0 = (int32_t)(g.next_drifter_tick - g.tick);
    CHECK(drop0 > 1 && drift0 > 1);
    const int falling0 = sf_falling(&g);
    sf_input_t p = {.pause = true};
    sf_step(&g, &p);
    run(&g, SEC(30));
    sf_step(&g, &p); /* resume */
    CHECK(g.state == SF_ST_PLAY);
    /* The pause and resume steps together advance the clock by one tick, as one played tick would. */
    CHECK((int32_t)(g.next_drop_tick - g.tick) == drop0 - 1);
    CHECK((int32_t)(g.next_drifter_tick - g.tick) == drift0 - 1);
    sf_input_t in = none();
    sf_step(&g, &in);
    CHECK(sf_falling(&g) == falling0 && !g.drifter.active); /* nothing arrives on the first tick after resuming */
}

int main(void) {
    test_deterministic();
    test_hash_ignores_padding();
    test_shell_speed_at_least_one();
    test_tap_fires();
    test_shell_caps();
    test_ring_and_chain();
    test_burst_cap();
    test_shell_burst_beyond_cap();
    test_impact_and_game_over();
    test_wave_cycle_and_bonus();
    test_invariants();
    test_trail_fade();
    test_wave_table();
    test_pause_and_break();
    test_pause_keeps_spawn_timers();
    return test_summary("test_sf_core");
}
