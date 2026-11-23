/* test_game_core.c — assert-based tests for the INKPULSE game core (no framework). */
#include "test_game_util.h"

static void test_replay_deterministic(void) {
    game_t a, b;
    uint32_t sa = 777, sb = 777;
    game_init(&a, 12345);
    game_init(&b, 12345);
    for (int t = 0; t < 60000; t++) {
        game_input_t ia = random_input(&sa), ib = random_input(&sb);
        game_step(&a, &ia);
        game_step(&b, &ib);
        CHECKF(game_hash(&a) == game_hash(&b), "diverged at tick %d", t);
    }
    /* Same again from scratch gives the same final hash. */
    uint32_t h1 = game_hash(&a);
    game_t c;
    uint32_t sc = 777;
    game_init(&c, 12345);
    for (int t = 0; t < 60000; t++) {
        game_input_t ic = random_input(&sc);
        game_step(&c, &ic);
    }
    CHECK(game_hash(&c) == h1);
    /* A different seed gives a different game. */
    game_t d;
    uint32_t sd = 777;
    game_init(&d, 54321);
    for (int t = 0; t < 60000; t++) {
        game_input_t id = auto_input(&d, &sd);
        game_step(&d, &id);
    }
    CHECK(game_hash(&d) != h1);
}

static void test_two_instances_independent(void) {
    /* Run A alone, then A interleaved with B: A must not notice B. */
    game_t a, b;
    uint32_t s = 5;
    game_init(&a, 99);
    for (int t = 0; t < 30000; t++) {
        game_input_t in = auto_input(&a, &s);
        game_step(&a, &in);
    }
    uint32_t alone = game_hash(&a);
    uint32_t s2 = 5, s3 = 6;
    game_init(&a, 99);
    game_init(&b, 1234);
    for (int t = 0; t < 30000; t++) {
        game_input_t in = auto_input(&a, &s2);
        game_step(&a, &in);
        game_input_t inb = auto_input(&b, &s3);
        game_step(&b, &inb);
        game_step(&b, &inb);
    }
    CHECK(game_hash(&a) == alone);
}

/* Play many serves at several speeds (up to several px per tick, which forces
 * multiple sub-steps), with every serve split into GAME_BALL_MAX balls and the
 * shooter on, shots sometimes cranked to the same speed. Check independent
 * invariants for every ball and shot after every tick. */
static void test_no_tunneling(void) {
    static const int speeds[] = {GAME_BALL_SPEED_MAX, 400, 1000, 2400, 6000};
    for (size_t si = 0; si < sizeof speeds / sizeof speeds[0]; si++) {
        for (uint32_t seed = 1; seed <= 30; seed++) {
            game_t g;
            uint32_t s = seed * 31u;
            game_init(&g, seed);
            skip_break(&g);
            int serves = 0, split_pending = 0;
            for (int t = 0; t < 20000 && serves < 4; t++) {
                if (g.state == GAME_ST_READY) {
                    game_set_ball_speed(&g, speeds[si]);
                    serves++;
                    split_pending = 1;
                }
                game_input_t in = auto_input(&g, &s);
                /* Sometimes let the balls go to exercise ball and life loss. */
                if (seed % 7 == 0)
                    in.target_x = 30;
                if (g.state == GAME_ST_PLAY) {
                    if (split_pending && !g.items[0].active) {
                        /* Hand the player a split and a shooter. */
                        g.items[0] = (game_drop_t){g.paddle_x, (GAME_PADDLE_Y - GAME_ITEM_H + 2) * GAME_FX,
                                                   GAME_ITEM_SPLIT, true};
                        g.shoot_ticks = 100000;
                        split_pending = 0;
                    }
                    in.fire = (xs(&s) & 15) == 0;
                }
                if (seed & 1) /* shots twice as fast as the balls (up to 60 px/tick: a 24 px
                                 shot could jump a 12 px brick without sub-steps) */
                    for (int k = 0; k < GAME_SHOT_MAX; k++)
                        if (g.shots[k].active)
                            g.shots[k].vy = -(2 * speeds[si] * GAME_FX / GAME_TICK_HZ);
                game_t before = g;
                int was_play = g.state == GAME_ST_PLAY;
                game_step(&g, &in);
                if (g.state == GAME_ST_BREAK)
                    skip_break(&g);
                if (!was_play || g.state != GAME_ST_PLAY || g.break_ticks)
                    continue;
                const int32_t S = GAME_BALL_SIZE * GAME_FX;
                for (int i = 0; i < GAME_BALL_MAX; i++) {
                    const game_ball_t *b = &g.balls[i], *p = &before.balls[i];
                    if (!b->active)
                        continue;
                    /* Inside the walls. */
                    CHECKF(b->x >= GAME_PF_LEFT * GAME_FX, "x=%d", (int)b->x);
                    CHECKF(b->x + S <= GAME_PF_RIGHT * GAME_FX, "x=%d", (int)b->x);
                    CHECKF(b->y >= GAME_PF_TOP * GAME_FX, "y=%d", (int)b->y);
                    CHECKF(b->y < FB_H * GAME_FX, "y=%d", (int)b->y);
                    /* Never overlapping a live brick after a step. */
                    for (int r = 0; r < GAME_BRICK_ROWS; r++)
                        for (int c = 0; c < GAME_BRICK_COLS; c++)
                            if (g.brick_hp[r][c])
                                CHECKF(!brick_overlaps(r, c, b->x, b->y),
                                       "ball %d overlaps brick %d,%d speed %d seed %u", i, r, c,
                                       speeds[si], (unsigned)seed);
                    /* Swept test for a ball that did not bounce this tick
                     * (same velocity, was active before): its straight path
                     * must not cross a brick that was live before and after
                     * and was not hit. */
                    if (!p->active || p->vx != b->vx || p->vy != b->vy)
                        continue;
                    for (int r = 0; r < GAME_BRICK_ROWS; r++)
                        for (int c = 0; c < GAME_BRICK_COLS; c++) {
                            if (!before.brick_hp[r][c] || before.brick_hp[r][c] != g.brick_hp[r][c])
                                continue;
                            for (int k = 0; k <= 32; k++) {
                                int32_t ix = p->x + (int32_t)((int64_t)(b->x - p->x) * k / 32);
                                int32_t iy = p->y + (int32_t)((int64_t)(b->y - p->y) * k / 32);
                                /* Inset 1 px: axis-separated sub-steps may
                                 * cut a corner by less than one sub-step. */
                                CHECKF(!brick_overlaps_in(r, c, ix, iy, GAME_FX),
                                       "ball %d tunnelled brick %d,%d speed %d seed %u", i, r, c,
                                       speeds[si], (unsigned)seed);
                            }
                        }
                    /* Never passes down through the paddle top: if the ball
                     * overlapped the (already moved) paddle horizontally at
                     * both ends of the tick, it must not end below its top. */
                    const int32_t ptop = GAME_PADDLE_Y * GAME_FX;
                    const int32_t pl = g.paddle_x, pr = g.paddle_x + g.paddle_w * GAME_FX;
                    int over = p->x + S > pl && p->x < pr && b->x + S > pl && b->x < pr;
                    if (over && p->y + S <= ptop && g.paddle_w == before.paddle_w)
                        CHECKF(b->y + S <= ptop, "ball %d passed paddle speed %d", i, speeds[si]);
                }
                for (int i = 0; i < GAME_SHOT_MAX; i++) {
                    const game_shot_t *sh = &g.shots[i], *p = &before.shots[i];
                    if (p->active && !sh->active) {
                        /* A shot that vanished hit the first live brick on
                         * its way up (a ball may have taken that one first
                         * this tick), or there was none: top wall. */
                        int32_t first_bottom = INT32_MIN, first_changed = 0;
                        for (int r = 0; r < GAME_BRICK_ROWS; r++)
                            for (int c = 0; c < GAME_BRICK_COLS; c++) {
                                int32_t bt = (GAME_BRICK_Y0 + r * (GAME_BRICK_H + GAME_BRICK_GAP)) * GAME_FX;
                                int32_t bb = bt + GAME_BRICK_H * GAME_FX;
                                if (!before.brick_hp[r][c] || bt >= p->y + GAME_SHOT_H * GAME_FX ||
                                    !brick_overlaps_box(r, c, p->x, 0, GAME_SHOT_W * GAME_FX, FB_H * GAME_FX))
                                    continue;
                                int ch = before.brick_hp[r][c] != g.brick_hp[r][c];
                                if (bb > first_bottom) {
                                    first_bottom = bb;
                                    first_changed = ch;
                                } else if (bb == first_bottom) {
                                    first_changed |= ch;
                                }
                            }
                        CHECKF(first_bottom == INT32_MIN || first_changed,
                               "shot %d skipped a brick, speed %d seed %u", i, speeds[si], (unsigned)seed);
                    }
                    if (!sh->active)
                        continue;
                    CHECK(sh->x >= GAME_PF_LEFT * GAME_FX);
                    CHECK(sh->x + GAME_SHOT_W * GAME_FX <= GAME_PF_RIGHT * GAME_FX);
                    CHECKF(sh->y >= GAME_PF_TOP * GAME_FX, "shot y=%d", (int)sh->y);
                    CHECK(sh->y + GAME_SHOT_H * GAME_FX <= FB_H * GAME_FX);
                    for (int r = 0; r < GAME_BRICK_ROWS; r++)
                        for (int c = 0; c < GAME_BRICK_COLS; c++) {
                            if (g.brick_hp[r][c])
                                CHECKF(!brick_overlaps_box(r, c, sh->x, sh->y, GAME_SHOT_W * GAME_FX,
                                                           GAME_SHOT_H * GAME_FX),
                                       "shot %d inside brick %d,%d", i, r, c);
                            /* Swept: the column the shot covered this tick
                             * must not overlap a brick that stayed untouched. */
                            if (!p->active || p->x != sh->x || !before.brick_hp[r][c] ||
                                before.brick_hp[r][c] != g.brick_hp[r][c])
                                continue;
                            CHECKF(!brick_overlaps_box(r, c, sh->x, sh->y, GAME_SHOT_W * GAME_FX,
                                                       p->y + GAME_SHOT_H * GAME_FX - sh->y),
                                   "shot %d tunnelled brick %d,%d speed %d", i, r, c, speeds[si]);
                        }
                }
            }
        }
    }
}

/* Drop the ball straight onto a stationary paddle at very high speed. */
static void test_paddle_catch_fast(void) {
    static const int speeds[] = {60, GAME_BALL_SPEED_MAX, 1000, 2400, 5000};
    for (size_t si = 0; si < sizeof speeds / sizeof speeds[0]; si++) {
        for (int off = -30; off <= 30; off += 3) {
            game_t g;
            game_init(&g, 3);
            skip_break(&g);
            game_input_t in = no_input();
            in.launch = true;
            game_step(&g, &in);
            CHECK(g.state == GAME_ST_PLAY);
            game_set_ball_speed(&g, speeds[si]);
            game_ball_t *b = &g.balls[0];
            b->vx = 0;
            b->vy = g.ball_speed;
            b->x = g.paddle_x + (g.paddle_w - GAME_BALL_SIZE) * GAME_FX / 2 + off * GAME_FX;
            b->y = (GAME_PADDLE_Y - GAME_BALL_SIZE - 40) * GAME_FX;
            int bounced = 0;
            in = no_input();
            for (int t = 0; t < 2000 && !bounced; t++) {
                game_step(&g, &in);
                bounced = (g.event_mask >> GAME_EV_PADDLE) & 1;
                CHECK(g.state == GAME_ST_PLAY);
            }
            CHECKF(bounced, "speed %d off %d", speeds[si], off);
            CHECK(b->vy < 0);
            CHECK(b->y + GAME_BALL_SIZE * GAME_FX <= GAME_PADDLE_Y * GAME_FX);
        }
    }
}

static void test_bookkeeping(void) {
    for (uint32_t seed = 1; seed <= 20; seed++) {
        game_t g;
        uint32_t s = seed;
        game_init(&g, seed);
        uint32_t hits = 0, destroyed = 0, score_base = 0;
        int level = g.level;
        int initial = count_live(&g);
        CHECK(initial == g.bricks_left);
        for (int t = 0; t < 100000; t++) {
            game_input_t in = auto_input(&g, &s);
            game_step(&g, &in);
            for (int i = 0; i < g.n_events; i++) {
                if (g.events[i].type == GAME_EV_BRICK_HIT)
                    hits++;
                if (g.events[i].type == GAME_EV_BRICK_DESTROYED)
                    destroyed++;
                if (g.events[i].type == GAME_EV_BRICK_HIT || g.events[i].type == GAME_EV_BRICK_DESTROYED)
                    CHECK(g.events[i].arg < GAME_BRICK_ROWS);
            }
            CHECK(g.n_events < GAME_EVENT_MAX);
            if (g.state == GAME_ST_OVER)
                break;
            if (g.level != level) {
                /* Level changed: everything destroyed on the old level. */
                CHECKF(destroyed == (uint32_t)initial, "destroyed %u of %d", destroyed, initial);
                score_base = g.score;
                hits = destroyed = 0;
                level = g.level;
                initial = count_live(&g);
            }
            CHECK(g.score == score_base + 5 * hits + 10 * destroyed);
            CHECK(count_live(&g) == g.bricks_left);
            CHECK(g.bricks_left == (uint32_t)initial - destroyed);
        }
    }
}

static void test_level_clear_advances(void) {
    game_t g;
    game_init(&g, 42);
    skip_break(&g);
    int32_t speed1 = g.ball_speed;
    /* Leave only one brick, in row 4 column 5, and aim straight up at it. */
    memset(g.brick_hp, 0, sizeof g.brick_hp);
    g.brick_hp[4][5] = 1;
    g.bricks_left = 1;
    game_input_t in = no_input();
    in.target_x = (int16_t)(GAME_BRICK_X0 + 5 * (GAME_BRICK_W + GAME_BRICK_GAP) + GAME_BRICK_W / 2);
    for (int t = 0; t < 400; t++)
        game_step(&g, &in); /* move paddle under it */
    in.launch = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PLAY);
    g.balls[0].vx = 0;
    g.balls[0].vy = -g.ball_speed;
    in = no_input();
    int cleared = 0;
    for (int t = 0; t < 4000 && !cleared; t++) {
        game_step(&g, &in);
        cleared = (g.event_mask >> GAME_EV_LEVEL_CLEAR) & 1;
    }
    CHECK(cleared);
    CHECK(g.level == 2);
    CHECK(g.state == GAME_ST_BREAK);
    CHECK(g.break_ticks == GAME_BREAK_TICKS);
    CHECK(g.bricks_left == count_live(&g));
    CHECK(g.bricks_left > 0);
    CHECK(g.ball_speed >= speed1); /* the start speed rises per zone of 10 stages now, not per level (plan §12) */
    CHECK(strcmp(g.msg, "LEVEL 2") == 0);
    /* Speed curve: never falls from stage to stage, zone 5 starts at 60, laps add 5, the start speed stops at 70. */
    CHECK(game_level_speed(1) == GAME_BALL_SPEED_BASE);
    for (int lap = 0; lap <= 300; lap++)
        for (int lv = 1; lv <= game_level_count(); lv++) {
            int32_t v = game_lap_speed(lv, lap);
            CHECK(v >= GAME_BALL_SPEED_BASE && v <= GAME_BALL_SPEED_START_MAX && v <= GAME_BALL_SPEED_MAX);
            if (lv > 1) CHECK(v >= game_lap_speed(lv - 1, lap));
            if (lap > 0) CHECK(v >= game_lap_speed(lv, lap - 1));
            if (lap == 0) CHECK(v == game_level_speed(lv) && v == 50 + (lv - 1) / 10 * 5 / 2);
        }
    CHECK(game_level_speed(10) == 50 && game_level_speed(11) == 52 && game_level_speed(21) == 55);
    CHECK(game_level_speed(31) == 57 && game_level_speed(50) == 60);
    CHECK(game_lap_speed(1, 1) == 55 && game_lap_speed(50, 1) == 65 && game_lap_speed(50, 2) == 70);
    CHECK(game_lap_speed(1, 4) == 70 && game_lap_speed(0, -1) == 50);
}

static int render_same(const game_t *g, const uint8_t *ref) {
    static uint8_t fb[FB_SIZE];
    game_render(g, fb);
    return memcmp(fb, ref, FB_SIZE) == 0;
}

/* During a break the framebuffer must not change, whatever the input. */
static void test_quiet_breaks(void) {
    static uint8_t ref[FB_SIZE];
    uint32_t s = 1;
    game_t g;

    /* 1. Game start. */
    game_init(&g, 8);
    CHECK(game_wants_quiet(&g));
    game_render(&g, ref);
    int quiet = 0;
    while (game_wants_quiet(&g) && g.state == GAME_ST_BREAK) {
        CHECK(game_quiet_ticks_left(&g) > 0);
        game_input_t in = random_input(&s);
        in.pause = (xs(&s) & 7) == 0;
        game_step(&g, &in);
        if (g.state == GAME_ST_BREAK)
            CHECK(render_same(&g, ref));
        quiet++;
    }
    CHECK(quiet >= 16 * GAME_TICK_HZ / 10);

    /* 2. Life lost: let the ball fall. */
    game_input_t in = no_input();
    in.launch = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PLAY);
    in = no_input();
    in.target_x = 30;
    int lost = 0;
    for (int t = 0; t < 20000 && !lost; t++) {
        game_step(&g, &in);
        lost = (g.event_mask >> GAME_EV_LIFE_LOST) & 1;
        if (g.state == GAME_ST_READY) { /* caught by chance: relaunch */
            game_input_t l = no_input();
            l.launch = true;
            game_step(&g, &l);
        }
    }
    CHECK(lost);
    CHECK(g.lives == GAME_LIVES - 1);
    CHECK(game_wants_quiet(&g));
    game_render(&g, ref);
    for (int t = 0; t < GAME_BREAK_TICKS - 1; t++) {
        game_input_t r = random_input(&s);
        r.launch = true;
        game_step(&g, &r);
        CHECK(render_same(&g, ref));
        CHECK(g.state == GAME_ST_BREAK);
    }

    /* 3. Pause holds the frame for at least a break, even if unpaused early. */
    skip_break(&g);
    CHECK(g.state == GAME_ST_READY);
    in = no_input();
    in.launch = true;
    game_step(&g, &in);
    for (int t = 0; t < 50; t++)
        game_step(&g, &(game_input_t){.target_x = GAME_NO_TARGET});
    in = no_input();
    in.pause = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PAUSED);
    CHECK(game_wants_quiet(&g));
    game_render(&g, ref);
    for (int t = 0; t < GAME_BREAK_TICKS; t++) {
        game_input_t r = random_input(&s);
        r.pause = true;
        game_step(&g, &r);
        CHECK(g.state == GAME_ST_PAUSED);
        CHECK(render_same(&g, ref));
    }
    in = no_input();
    in.pause = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PLAY);
    CHECK(!game_wants_quiet(&g));
}

/* A player who never misses still gets breaks: the frame freezes while the
 * ball moves up, at least every GAME_AUTO_BREAK_MS (plus one paddle trip). */
static void test_auto_and_requested_breaks(void) {
    static uint8_t ref[FB_SIZE];
    game_t g;
    uint32_t s = 11;
    game_init(&g, 21);
    uint32_t last_break_end = 0, play_breaks = 0;
    for (int t = 0; t < 400 * GAME_TICK_HZ; t++) {
        game_input_t in = auto_input(&g, &s);
        game_step(&g, &in);
        if (g.state == GAME_ST_PLAY && g.break_ticks == GAME_BREAK_TICKS) {
            /* A play break just began, with the ball moving away. */
            CHECK(game_wants_quiet(&g));
            CHECK(all_up(&g));
            CHECKF(g.tick - last_break_end <= (GAME_AUTO_BREAK_MS / 1000 + 10) * GAME_TICK_HZ,
                   "gap %u ticks, tick %u, lb %u", (unsigned)(g.tick - last_break_end), (unsigned)g.tick, (unsigned)last_break_end);
            game_render(&g, ref);
            for (int k = 0; k < GAME_BREAK_TICKS; k++) {
                game_input_t r = random_input(&s);
                r.pause = false;
                game_step(&g, &r);
                CHECK(render_same(&g, ref));
            }
            CHECK(g.state == GAME_ST_PLAY);
            CHECK(!game_wants_quiet(&g));
            last_break_end = g.tick;
            play_breaks++;
        }
        if (g.break_ticks > 0)
            last_break_end = g.tick + g.break_ticks;
        if (g.state == GAME_ST_OVER)
            break;
    }
    CHECK(play_breaks >= 5);

    /* Requested break: taken once the ball moves up. */
    game_init(&g, 5);
    skip_break(&g);
    game_input_t in = auto_input(&g, &s);
    game_step(&g, &in); /* launch */
    CHECK(g.state == GAME_ST_PLAY);
    game_request_break(&g);
    int got = 0;
    for (int t = 0; t < 30 * GAME_TICK_HZ && !got; t++) {
        in = auto_input(&g, &s);
        game_step(&g, &in);
        got = g.break_ticks == GAME_BREAK_TICKS && g.state == GAME_ST_PLAY;
        if (got)
            CHECK(all_up(&g));
    }
    CHECK(got);
    /* In READY it starts at once. */
    game_init(&g, 5);
    skip_break(&g);
    game_request_break(&g);
    CHECK(g.break_ticks == GAME_BREAK_TICKS && game_wants_quiet(&g));
}

/* The auto break is a run-time choice: the PC game and the device turn it off (regression: the PC froze 2.2 s after every
 * 20 s of play with no message, because only the device build defined GAME_AUTO_BREAK_MS=0). */
static void test_auto_break_off(void) {
    game_tuning_t t = game_default_tuning();
    CHECK(t.auto_break_s == GAME_AUTO_BREAK_MS / 1000);
    t.auto_break_s = 0;
    game_t g;
    uint32_t s = 5;
    game_start_tuned(&g, 33, 1, &t);
    unsigned play_breaks = 0;
    for (int k = 0; k < 200 * GAME_TICK_HZ; k++) {
        game_input_t in = auto_input(&g, &s);
        game_step(&g, &in);
        if (g.state == GAME_ST_PLAY && g.break_ticks == GAME_BREAK_TICKS) play_breaks++;
    }
    CHECKF(play_breaks == 0, "%u play breaks with the auto break off", play_breaks);
}

static void test_game_over_and_restart(void) {
    game_t g;
    game_init(&g, 77);
    game_input_t in = no_input();
    in.target_x = 30;
    int over = 0;
    for (int t = 0; t < 200000 && !over; t++) {
        in.launch = g.state == GAME_ST_READY;
        game_step(&g, &in);
        over = (g.event_mask >> GAME_EV_GAME_OVER) & 1;
    }
    CHECK(over);
    CHECK(g.state == GAME_ST_OVER);
    CHECK(g.lives == 0);
    CHECK(game_wants_quiet(&g));
    /* Launch is ignored during the break, then restarts. */
    in = no_input();
    in.launch = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_OVER);
    skip_break(&g);
    game_step(&g, &in);
    CHECK(g.lives == GAME_LIVES);
    CHECK(g.level == 1);
    CHECK(g.score == 0);
    CHECK(g.state == GAME_ST_BREAK);
}

/* A new game from GAME OVER is a new stop for the device although both screens are quiet: game_restart_step() tells the
 * device loop (regression: INKPULSE's restart had no full refresh, the game-over picture became stage 1 through ordinary
 * scans). It lands in a break, so nothing moves before the FULL and the driver's slow first update are over (D12) — with
 * launch held on every tick, and with the demo player. */
static void test_restart_is_a_new_stop(void) {
    CHECK(!game_restart_step(GAME_ST_BREAK, GAME_ST_READY));
    CHECK(!game_restart_step(GAME_ST_PLAY, GAME_ST_OVER));
    CHECK(!game_restart_step(GAME_ST_OVER, GAME_ST_OVER));
    CHECK(!game_restart_step(GAME_ST_PAUSED, GAME_ST_PLAY));
    CHECK(!game_restart_step(GAME_ST_WON, GAME_ST_WON));
    for (int demo = 0; demo < 2; demo++) {
        game_t g;
        game_init(&g, 91);
        skip_break(&g);
        game_input_t in = no_input();
        in.launch = true;
        game_step(&g, &in);
        g.lives = 1;
        in = no_input();
        in.target_x = 30; /* miss */
        for (int t = 0; t < 60 * GAME_TICK_HZ && g.state != GAME_ST_OVER; t++)
            game_step(&g, &in);
        CHECK(g.state == GAME_ST_OVER);
        game_demo_t d;
        game_demo_init(&d, 5);
        int restart_tick = -1, launch_tick = -1;
        for (int t = 0; t < 20 * GAME_TICK_HZ && launch_tick < 0; t++) {
            const uint8_t before = g.state;
            if (demo) {
                game_demo_input(&d, &g, &in);
            } else {
                in = no_input();
                in.launch = true;
            }
            game_step(&g, &in);
            if (game_restart_step(before, g.state)) {
                CHECK(restart_tick < 0); /* once */
                CHECK(game_wants_quiet(&g) && g.state == GAME_ST_BREAK && g.break_ticks == GAME_BREAK_TICKS);
                restart_tick = t;
            }
            if (g.event_mask & (1u << GAME_EV_LAUNCH)) launch_tick = t;
        }
        CHECK(restart_tick >= 0 && launch_tick > restart_tick);
        const int min_ticks = demo ? (int)(GAME_BREAK_TICKS + GAME_DEMO_LAUNCH_MS * GAME_TICK_HZ / 1000) : (int)GAME_BREAK_TICKS;
        CHECKF(launch_tick - restart_tick >= min_ticks, "demo %d: launch %d ticks after the restart", demo,
               launch_tick - restart_tick);
    }
}

static void test_dirty_rects(void) {
    static uint8_t prev[FB_SIZE], cur[FB_SIZE];
    fb_rect_t rects[8];
    game_t g;
    uint32_t s = 3;
    game_init(&g, 5);
    game_render(&g, prev);
    /* Identical frames: no rects. */
    CHECK(fb_dirty_rects(prev, prev, rects, 8) == 0);
    for (int t = 0; t < 40000; t++) {
        game_input_t in = (t % 3) ? auto_input(&g, &s) : random_input(&s);
        game_step(&g, &in);
        if (t % 23)
            continue;
        game_render(&g, cur);
        for (int max = 1; max <= 8; max++) {
            int n = fb_dirty_rects(prev, cur, rects, max);
            CHECK(n >= 0 && n <= max);
            /* Every pixel outside the rects is identical. */
            static uint8_t mask[FB_H][FB_W];
            memset(mask, 0, sizeof mask);
            for (int i = 0; i < n; i++) {
                CHECK(rects[i].x % 8 == 0 && rects[i].w % 8 == 0);
                CHECK(rects[i].x >= 0 && rects[i].y >= 0 && rects[i].w > 0 && rects[i].h > 0);
                CHECK(rects[i].x + rects[i].w <= FB_W && rects[i].y + rects[i].h <= FB_H);
                if (i > 0)
                    CHECK(rects[i].y >= rects[i - 1].y + rects[i - 1].h);
                for (int y = rects[i].y; y < rects[i].y + rects[i].h; y++)
                    for (int x = rects[i].x; x < rects[i].x + rects[i].w; x++)
                        mask[y][x] = 1;
            }
            int bad = 0;
            for (int y = 0; y < FB_H; y++)
                for (int x = 0; x < FB_W; x++)
                    if (!mask[y][x] && fb_get(prev, x, y) != fb_get(cur, x, y))
                        bad++;
            CHECKF(bad == 0, "%d changed pixels outside rects, max %d", bad, max);
        }
        memcpy(prev, cur, FB_SIZE);
    }
    /* Edge rows and columns. */
    memset(prev, 0, FB_SIZE);
    memset(cur, 0, FB_SIZE);
    fb_fill_rect(cur, FB_W - 1, 0, 1, 1, 1);
    fb_fill_rect(cur, 0, FB_H - 1, 1, 1, 1);
    int n = fb_dirty_rects(prev, cur, rects, 8);
    CHECK(n == 2);
    CHECK(rects[0].y == 0 && rects[0].h == 1 && rects[0].x == FB_W - 8 && rects[0].w == 8);
    CHECK(rects[1].y == FB_H - 1 && rects[1].x == 0 && rects[1].w == 8);
    n = fb_dirty_rects(prev, cur, rects, 1);
    CHECK(n == 1 && rects[0].y == 0 && rects[0].h == FB_H && rects[0].w == FB_W);
}

static void test_fb_clipping(void) {
    static uint8_t fb[FB_SIZE];
    fb_clear(fb);
    fb_fill_rect(fb, -10, -10, 20, 20, 1);
    fb_fill_rect(fb, FB_W - 5, FB_H - 5, 50, 50, 1);
    fb_fill_rect(fb, FB_W, 0, 10, 10, 1);
    CHECK(fb_get(fb, 0, 0) == 1 && fb_get(fb, 9, 9) == 1 && fb_get(fb, 10, 10) == 0);
    CHECK(fb_get(fb, FB_W - 1, FB_H - 1) == 1);
    CHECK(fb_get(fb, FB_W, 0) == 0);
    CHECK(fb_text_width("READY", 2) == (5 * 6 - 1) * 2);
}

int main(void) {
    test_fb_clipping();
    test_replay_deterministic();
    test_two_instances_independent();
    test_no_tunneling();
    test_paddle_catch_fast();
    test_bookkeeping();
    test_level_clear_advances();
    test_quiet_breaks();
    test_auto_and_requested_breaks();
    test_auto_break_off();
    test_game_over_and_restart();
    test_restart_is_a_new_stop();
    test_dirty_rects();
    return test_summary("test_game_core");
}
