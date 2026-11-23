/* test_game_items.c — assert-based tests for the INKPULSE game core (no framework). */
#include "test_game_util.h"

static void test_life_lost_only_last_ball(void) {
    game_t g;
    start_play(&g, 4);
    catch_item(&g, GAME_ITEM_SPLIT);
    CHECK(game_ball_count(&g) == GAME_BALL_MAX);
    /* All three fall, at different heights, far from the paddle. */
    g.paddle_x = (GAME_PF_RIGHT - g.paddle_w) * GAME_FX;
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        g.balls[i].x = (20 + 30 * i) * GAME_FX;
        g.balls[i].y = (180 + 15 * i) * GAME_FX;
        g.balls[i].vx = 0;
        g.balls[i].vy = g.ball_speed;
    }
    game_input_t in = no_input();
    int lost_args[4], n_lost = 0, life = 0;
    for (int t = 0; t < 2000 && !life; t++) {
        game_step(&g, &in);
        for (int i = 0; i < g.n_events; i++)
            if (g.events[i].type == GAME_EV_BALL_LOST && n_lost < 4)
                lost_args[n_lost++] = g.events[i].arg;
        life = has_event(&g, GAME_EV_LIFE_LOST, -1);
        if (!life)
            CHECK(g.lives == GAME_LIVES && game_ball_count(&g) >= 1);
    }
    CHECK(life);
    CHECK(n_lost == 2 && lost_args[0] == 2 && lost_args[1] == 1);
    CHECK(g.lives == GAME_LIVES - 1);
}

/* Find an rng state whose next draw drops an item (test-side copy of the
 * game's xorshift), so drops can be forced. */
static uint32_t rng_that_drops(uint32_t from) {
    for (uint32_t r = from;; r++) {
        uint32_t x = r;
        if (r && xs(&x) % GAME_ITEM_DROP_ONE_IN == 0)
            return r;
    }
}

static void test_drops_deterministic(void) {
    /* Same seed and inputs: same drops at the same ticks; drop rate ~1/8. */
    uint8_t seq[2][512];
    uint32_t when[2][512];
    int n[2] = {0, 0};
    long destroyed = 0, drops = 0;
    for (int run = 0; run < 2; run++) {
        game_t g;
        uint32_t s = 17;
        game_init(&g, 2024);
        for (int t = 0; t < 400000; t++) {
            game_input_t in = auto_input(&g, &s);
            game_step(&g, &in);
            for (int i = 0; i < g.n_events; i++) {
                if (g.events[i].type == GAME_EV_ITEM_DROP && n[run] < 512) {
                    CHECK(g.events[i].arg < GAME_ITEM_COUNT);
                    seq[run][n[run]] = g.events[i].arg;
                    when[run][n[run]++] = g.tick;
                }
                if (run == 0) {
                    destroyed += g.events[i].type == GAME_EV_BRICK_DESTROYED;
                    drops += g.events[i].type == GAME_EV_ITEM_DROP;
                }
            }
            if (g.state == GAME_ST_OVER) {
                skip_break(&g);
                in = no_input();
                in.launch = true;
                game_step(&g, &in);
            }
        }
    }
    CHECKF(n[0] == n[1] && n[0] > 8, "%d / %d drops", n[0], n[1]);
    CHECK(memcmp(seq[0], seq[1], (size_t)n[0]) == 0);
    CHECK(memcmp(when[0], when[1], (size_t)n[0] * sizeof when[0][0]) == 0);
    CHECKF(drops * 16 > destroyed && drops * 4 < destroyed, "%ld drops / %ld bricks", drops, destroyed);
    int types[GAME_ITEM_COUNT] = {0};
    for (int i = 0; i < n[0]; i++)
        types[seq[0][i]]++;
    for (int k = 0; k < GAME_ITEM_COUNT; k++)
        CHECK(types[k] > 0);

    /* Forced drop: placed centred on the destroyed brick, falls straight down
     * at GAME_ITEM_SPEED and leaves at the bottom; skipped while full. */
    game_t g;
    start_play(&g, 9);
    memset(g.brick_hp, 0, sizeof g.brick_hp); /* column 0 clear but for 0,0 */
    g.brick_hp[0][0] = 1;
    g.brick_hp[5][9] = 1; /* spare, so the level does not end */
    g.bricks_left = 2;
    g.paddle_x = (GAME_PF_RIGHT - g.paddle_w) * GAME_FX; /* away from the drop */
    g.shoot_ticks = SHOOT_TICKS_T;
    g.rng = rng_that_drops(1);
    /* A shot under brick 0,0 (the shot hits it from below). */
    g.shots[0] = (game_shot_t){(GAME_BRICK_X0 + 10) * GAME_FX,
                               (GAME_BRICK_Y0 + GAME_BRICK_H) * GAME_FX, -GAME_FX, true};
    keep_safe(&g);
    game_input_t in = no_input();
    game_step(&g, &in);
    CHECK(has_event(&g, GAME_EV_BRICK_DESTROYED, 0));
    CHECK(count_event(&g, GAME_EV_ITEM_DROP) == 1);
    CHECK(n_items(&g) == 1);
    const game_drop_t *it = &g.items[0];
    CHECK(it->x == (GAME_BRICK_X0 + (GAME_BRICK_W - GAME_ITEM_W) / 2) * GAME_FX);
    int32_t y0 = it->y;
    int ticks = 0;
    while (g.items[0].active && ticks < 10 * GAME_TICK_HZ) {
        keep_safe(&g);
        game_step(&g, &in);
        ticks++;
        if (g.items[0].active)
            CHECK(g.items[0].y == y0 + ticks * (GAME_ITEM_SPEED * GAME_FX / GAME_TICK_HZ));
        CHECK(!has_event(&g, GAME_EV_ITEM_CATCH, -1));
    }
    CHECK(!g.items[0].active);
    /* Fell off the bottom: about (240 - y0) px at 40 px/s. */
    CHECKF(ticks * (GAME_ITEM_SPEED * GAME_FX / GAME_TICK_HZ) >= FB_H * GAME_FX - y0, "%d ticks", ticks);
    /* Full: two items falling, a forced roll drops nothing. */
    g.items[0] = (game_drop_t){100 * GAME_FX, 60 * GAME_FX, GAME_ITEM_WIDE, true};
    g.items[1] = (game_drop_t){200 * GAME_FX, 60 * GAME_FX, GAME_ITEM_WIDE, true};
    g.brick_hp[1][0] = 1;
    g.bricks_left += 1;
    g.rng = rng_that_drops(1000);
    g.shots[0] = (game_shot_t){(GAME_BRICK_X0 + 10) * GAME_FX,
                               (GAME_BRICK_Y0 + 2 * GAME_BRICK_H + GAME_BRICK_GAP) * GAME_FX, -GAME_FX, true};
    keep_safe(&g);
    game_step(&g, &in);
    CHECK(has_event(&g, GAME_EV_BRICK_DESTROYED, 1));
    CHECK(!has_event(&g, GAME_EV_ITEM_DROP, -1));
    CHECK(n_items(&g) == 2);
}

static void test_catch_effects(void) {
    static uint8_t before[FB_SIZE], after[FB_SIZE];
    for (int type = 0; type < GAME_ITEM_COUNT; type++) {
        game_t g;
        start_play(&g, 30 + (uint32_t)type);
        g.paddle_x = 150 * GAME_FX;
        keep_safe(&g);
        game_render(&g, before);
        int32_t c2 = paddle_centre2(&g);
        catch_item(&g, type);
        CHECK(has_event(&g, GAME_EV_ITEM_CATCH, type));
        CHECK(!g.items[0].active);
        game_render(&g, after);
        /* HUD changes exactly when an effect starts (not for split). */
        int hud_changed = memcmp(before, after, FB_STRIDE * GAME_HUD_H) != 0;
        CHECK(hud_changed == (type != GAME_ITEM_SPLIT));
        switch (type) {
        case GAME_ITEM_SPLIT: {
            CHECK(game_ball_count(&g) == GAME_BALL_MAX);
            for (int i = 0; i < GAME_BALL_MAX; i++) {
                const game_ball_t *b = &g.balls[i];
                CHECK(b->active);
                /* Same speed (within rounding), 10..60 degrees from vertical. */
                int64_t v2 = (int64_t)b->vx * b->vx + (int64_t)b->vy * b->vy;
                int64_t sp2 = (int64_t)g.ball_speed * g.ball_speed;
                CHECKF(v2 * 100 > sp2 * 95 && v2 * 100 < sp2 * 105, "ball %d speed", i);
                int32_t ax = b->vx < 0 ? -b->vx : b->vx, ay = b->vy < 0 ? -b->vy : b->vy;
                CHECK(ax * 100 >= ay * 17 && ax * 100 <= ay * 174);
                for (int j = 0; j < i; j++)
                    CHECK(g.balls[j].vx != b->vx || g.balls[j].vy != b->vy);
            }
            CHECK(!game_shooter_active(&g) && g.paddle_w == GAME_PADDLE_W);
            /* A second split with the maximum already in play adds nothing. */
            catch_item(&g, GAME_ITEM_SPLIT);
            CHECK(game_ball_count(&g) == GAME_BALL_MAX);
            break;
        }
        case GAME_ITEM_WIDE:
        case GAME_ITEM_NARROW:
            CHECK(g.paddle_w == (type == GAME_ITEM_WIDE ? GAME_PADDLE_W_WIDE : GAME_PADDLE_W_NARROW));
            CHECK(paddle_centre2(&g) == c2);
            CHECK(g.size_item == type && g.size_ticks == SIZE_TICKS_T);
            CHECK(game_ball_count(&g) == 1 && !game_shooter_active(&g));
            break;
        case GAME_ITEM_SHOOT:
            CHECK(game_shooter_active(&g));
            CHECK(g.shoot_ticks == SHOOT_TICKS_T);
            CHECK(g.paddle_w == GAME_PADDLE_W && game_ball_count(&g) == 1);
            break;
        }
        /* The HUD stays put while the effect runs (no countdown, no blink). */
        memcpy(before, after, FB_SIZE);
        game_input_t in = no_input();
        for (int t = 0; t < 1000; t++) {
            keep_safe(&g);
            game_step(&g, &in);
            game_render(&g, after);
            CHECK(memcmp(before, after, FB_STRIDE * GAME_HUD_H) == 0);
        }
    }
    /* A new size item replaces the current one and restarts its timer. */
    game_t g;
    start_play(&g, 3);
    catch_item(&g, GAME_ITEM_WIDE);
    game_input_t in = no_input();
    for (int t = 0; t < 500; t++) {
        keep_safe(&g);
        game_step(&g, &in);
    }
    CHECK(g.size_ticks == SIZE_TICKS_T - 500);
    catch_item(&g, GAME_ITEM_NARROW);
    CHECK(g.size_item == GAME_ITEM_NARROW && g.paddle_w == GAME_PADDLE_W_NARROW);
    CHECK(g.size_ticks == SIZE_TICKS_T);
    /* Bounce angle uses the current width: wide paddle catches a ball 35 px
     * off centre (a normal one would miss it). */
    catch_item(&g, GAME_ITEM_WIDE);
    g.paddle_x = 150 * GAME_FX;
    g.balls[0].x = (150 + GAME_PADDLE_W_WIDE / 2 + 35 - GAME_BALL_SIZE / 2) * GAME_FX;
    g.balls[0].y = (GAME_PADDLE_Y - GAME_BALL_SIZE - 10) * GAME_FX;
    g.balls[0].vx = 0;
    g.balls[0].vy = g.ball_speed;
    int bounced = 0;
    for (int t = 0; t < 400 && !bounced; t++) {
        game_step(&g, &in);
        bounced = has_event(&g, GAME_EV_PADDLE, -1);
    }
    CHECK(bounced);
    CHECK(g.balls[0].vx > 0 && g.balls[0].vy < 0);
}

static void test_effects_expire(void) {
    game_t g;
    start_play(&g, 12);
    g.paddle_x = 200 * GAME_FX;
    catch_item(&g, GAME_ITEM_WIDE);
    catch_item(&g, GAME_ITEM_SHOOT);
    CHECK(g.size_ticks == SIZE_TICKS_T - 1 && g.shoot_ticks == SHOOT_TICKS_T);
    int32_t c2 = paddle_centre2(&g);
    game_input_t in = no_input();
    uint32_t played = 1; /* ticks of the size effect so far */
    for (int t = 0; t < 1000; t++, played++) {
        keep_safe(&g);
        game_step(&g, &in);
    }
    CHECK(g.size_ticks == SIZE_TICKS_T - played);
    /* A break does not count. */
    game_request_break(&g);
    keep_safe(&g);
    game_step(&g, &in);
    played++;
    CHECK(g.break_ticks == GAME_BREAK_TICKS);
    uint32_t st = g.size_ticks, sh = g.shoot_ticks;
    skip_break(&g);
    CHECK(g.size_ticks == st && g.shoot_ticks == sh && g.state == GAME_ST_PLAY);
    /* Pause does not count either (held well past the pause break). */
    in.pause = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PAUSED);
    in = no_input();
    for (int t = 0; t < GAME_BREAK_TICKS + 3000; t++)
        game_step(&g, &in);
    CHECK(g.size_ticks == st && g.shoot_ticks == sh);
    in.pause = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PLAY);
    in = no_input();
    /* Shooter ends first (10 s), exactly on time. */
    int shoot_end = 0, size_end = 0;
    for (uint32_t t = 0; t < sh; t++) {
        keep_safe(&g);
        game_step(&g, &in);
        shoot_end += has_event(&g, GAME_EV_EFFECT_END, GAME_ITEM_SHOOT);
        if (t + 1 < sh)
            CHECK(game_shooter_active(&g));
    }
    CHECK(shoot_end == 1 && !game_shooter_active(&g));
    CHECK(g.paddle_w == GAME_PADDLE_W_WIDE);
    st = g.size_ticks;
    for (uint32_t t = 0; t < st; t++) {
        keep_safe(&g);
        game_step(&g, &in);
        size_end += has_event(&g, GAME_EV_EFFECT_END, GAME_ITEM_WIDE);
        if (t + 1 < st)
            CHECK(g.paddle_w == GAME_PADDLE_W_WIDE);
    }
    CHECK(size_end == 1);
    CHECK(g.paddle_w == GAME_PADDLE_W && g.size_item == GAME_ITEM_COUNT);
    CHECK(paddle_centre2(&g) == c2);
    /* Fire after the shooter ended does nothing. */
    in.fire = true;
    keep_safe(&g);
    game_step(&g, &in);
    CHECK(n_shots(&g) == 0 && !has_event(&g, GAME_EV_SHOT, -1));
}

static void test_paddle_width_clamp(void) {
    static const int types[] = {GAME_ITEM_WIDE, GAME_ITEM_NARROW};
    for (size_t k = 0; k < 2; k++) {
        int w = types[k] == GAME_ITEM_WIDE ? GAME_PADDLE_W_WIDE : GAME_PADDLE_W_NARROW;
        /* Left wall. */
        game_t g;
        start_play(&g, 5);
        g.paddle_x = GAME_PF_LEFT * GAME_FX;
        catch_item(&g, types[k]);
        CHECK(g.paddle_w == w);
        CHECK(g.paddle_x >= GAME_PF_LEFT * GAME_FX);
        if (w > GAME_PADDLE_W)
            CHECK(g.paddle_x == GAME_PF_LEFT * GAME_FX);
        else
            CHECK(paddle_centre2(&g) == 2 * GAME_PF_LEFT * GAME_FX + GAME_PADDLE_W * GAME_FX);
        /* Holding left keeps it at the wall with the new width. */
        game_input_t in = no_input();
        in.left = true;
        for (int t = 0; t < 400; t++) {
            keep_safe(&g);
            game_step(&g, &in);
        }
        CHECK(g.paddle_x == GAME_PF_LEFT * GAME_FX);
        /* Right wall. */
        start_play(&g, 6);
        g.paddle_x = (GAME_PF_RIGHT - GAME_PADDLE_W) * GAME_FX;
        catch_item(&g, types[k]);
        CHECK(g.paddle_x + g.paddle_w * GAME_FX <= GAME_PF_RIGHT * GAME_FX);
        if (w > GAME_PADDLE_W)
            CHECK(g.paddle_x + g.paddle_w * GAME_FX == GAME_PF_RIGHT * GAME_FX);
        in = no_input();
        in.right = true;
        for (int t = 0; t < 400; t++) {
            keep_safe(&g);
            game_step(&g, &in);
        }
        CHECK(g.paddle_x + w * GAME_FX == GAME_PF_RIGHT * GAME_FX);
        /* Touch target far outside: still clamped. */
        in = no_input();
        in.target_x = FB_W + 100;
        for (int t = 0; t < 100; t++) {
            keep_safe(&g);
            game_step(&g, &in);
        }
        CHECK(g.paddle_x + w * GAME_FX == GAME_PF_RIGHT * GAME_FX);
        /* Expiry at the right wall: back to normal, clamped and inside. */
        for (uint32_t t = 0; t < SIZE_TICKS_T + 5; t++) {
            keep_safe(&g);
            game_step(&g, &in);
        }
        CHECK(g.paddle_w == GAME_PADDLE_W);
        CHECK(g.paddle_x + GAME_PADDLE_W * GAME_FX == GAME_PF_RIGHT * GAME_FX);
        /* Middle: centre kept exactly. */
        start_play(&g, 7);
        g.paddle_x = 171 * GAME_FX + 77;
        int32_t c2 = paddle_centre2(&g);
        catch_item(&g, types[k]);
        CHECK(paddle_centre2(&g) == c2);
    }
}

static void test_shots(void) {
    game_t g;
    start_play(&g, 8);
    /* Brick 3,2 (two hits) above the left shot; nothing above the right one;
     * a spare brick far right so the level does not end. */
    static const int bricks[][3] = {{3, 2, 2}, {0, 9, 1}};
    only_bricks(&g, bricks, 2);
    catch_item(&g, GAME_ITEM_SHOOT);
    g.paddle_x = 90 * GAME_FX;
    uint32_t score0 = g.score;
    game_input_t in = no_input();
    in.fire = true;
    keep_safe(&g);
    game_step(&g, &in);
    CHECK(count_event(&g, GAME_EV_SHOT) == 1 && has_event(&g, GAME_EV_SHOT, 0));
    CHECK(n_shots(&g) == 2);
    /* One from each paddle end, a bar of GAME_SHOT_W x GAME_SHOT_H. */
    int left = g.shots[0].x < g.shots[1].x ? 0 : 1;
    CHECK(g.shots[left].x == (90 + 2) * GAME_FX);
    CHECK(g.shots[1 - left].x == (90 + GAME_PADDLE_W - 2 - GAME_SHOT_W) * GAME_FX);
    in = no_input();
    int hit = 0, top = 0;
    for (int t = 0; t < 5 * GAME_TICK_HZ && n_shots(&g); t++) {
        keep_safe(&g);
        int before = n_shots(&g);
        game_step(&g, &in);
        if (has_event(&g, GAME_EV_BRICK_HIT, 3)) {
            hit++;
            CHECK(!g.shots[left].active);
            CHECK(g.brick_hp[3][2] == 1 && g.score == score0 + 5);
        }
        if (n_shots(&g) < before && !has_event(&g, GAME_EV_BRICK_HIT, -1))
            top++;
        for (int i = 0; i < GAME_SHOT_MAX; i++)
            if (g.shots[i].active)
                CHECK(g.shots[i].y >= GAME_PF_TOP * GAME_FX);
    }
    CHECK(hit == 1 && top == 1 && n_shots(&g) == 0);
    CHECK(g.brick_hp[0][9] == 1);
    /* Second pair destroys it. */
    in.fire = true;
    keep_safe(&g);
    game_step(&g, &in);
    in = no_input();
    int destroyed = 0;
    for (int t = 0; t < 5 * GAME_TICK_HZ && n_shots(&g); t++) {
        keep_safe(&g);
        game_step(&g, &in);
        destroyed += has_event(&g, GAME_EV_BRICK_DESTROYED, 3);
    }
    CHECK(destroyed == 1 && g.brick_hp[3][2] == 0 && g.bricks_left == 1);
    CHECK(g.score == score0 + 15);

    /* Cap: pairs only while two slots are free; never more than four. */
    in = no_input();
    in.fire = true;
    keep_safe(&g);
    game_step(&g, &in);
    keep_safe(&g);
    game_step(&g, &in);
    CHECK(n_shots(&g) == 4);
    keep_safe(&g);
    game_step(&g, &in);
    CHECK(n_shots(&g) == 4 && !has_event(&g, GAME_EV_SHOT, -1));
    g.shots[0].active = false; /* three left: still no room for a pair */
    keep_safe(&g);
    game_step(&g, &in);
    CHECK(n_shots(&g) == 3 && !has_event(&g, GAME_EV_SHOT, -1));
}

static void test_fire_ignored_without_shooter(void) {
    game_t a, b;
    uint32_t sa = 3, sb = 3;
    start_play(&a, 66);
    start_play(&b, 66);
    for (int t = 0; t < 20000; t++) {
        game_input_t ia = auto_input(&a, &sa), ib = auto_input(&b, &sb);
        ia.fire = true;
        ib.fire = false;
        /* Keep both free of shooter items so the comparison is fair. */
        for (int i = 0; i < GAME_ITEM_MAX; i++) {
            if (a.items[i].type == GAME_ITEM_SHOOT)
                a.items[i].type = GAME_ITEM_WIDE;
            if (b.items[i].type == GAME_ITEM_SHOOT)
                b.items[i].type = GAME_ITEM_WIDE;
        }
        game_step(&a, &ia);
        game_step(&b, &ib);
        CHECK(n_shots(&a) == 0 && !has_event(&a, GAME_EV_SHOT, -1));
        CHECKF(game_hash(&a) == game_hash(&b), "fire changed the game at tick %d", t);
    }
    /* Also ignored in READY and while paused. */
    game_init(&a, 1);
    skip_break(&a);
    a.shoot_ticks = 10; /* even with the shooter on, READY does not fire */
    game_input_t in = no_input();
    in.fire = true;
    game_step(&a, &in);
    CHECK(n_shots(&a) == 0 && a.state == GAME_ST_READY);
}

static void test_object_caps(void) {
    long drops = 0, catches = 0, shots = 0, lost = 0;
    for (uint32_t seed = 1; seed <= 12; seed++) {
        game_t g;
        uint32_t s = seed * 7;
        game_init(&g, seed);
        for (int t = 0; t < 120000; t++) {
            game_input_t in = (t % 5) ? auto_input(&g, &s) : random_input(&s);
            in.fire = game_shooter_active(&g) && (xs(&s) & 7) == 0;
            game_step(&g, &in);
            drops += count_event(&g, GAME_EV_ITEM_DROP);
            catches += count_event(&g, GAME_EV_ITEM_CATCH);
            shots += count_event(&g, GAME_EV_SHOT);
            lost += count_event(&g, GAME_EV_BALL_LOST);
            CHECK(game_ball_count(&g) <= GAME_BALL_MAX && n_items(&g) <= GAME_ITEM_MAX &&
                  n_shots(&g) <= GAME_SHOT_MAX);
            CHECK(g.n_events < GAME_EVENT_MAX);
            if (g.state == GAME_ST_PLAY || g.state == GAME_ST_READY)
                CHECK(game_ball_count(&g) >= 1);
            /* Everything stays inside the playfield. */
            CHECK(g.paddle_x >= GAME_PF_LEFT * GAME_FX &&
                  g.paddle_x + g.paddle_w * GAME_FX <= GAME_PF_RIGHT * GAME_FX);
            for (int i = 0; i < GAME_ITEM_MAX; i++)
                if (g.items[i].active)
                    CHECK(g.items[i].x >= GAME_PF_LEFT * GAME_FX &&
                          g.items[i].x + GAME_ITEM_W * GAME_FX <= GAME_PF_RIGHT * GAME_FX &&
                          g.items[i].y >= GAME_PF_TOP * GAME_FX && g.items[i].y < FB_H * GAME_FX);
            for (int i = 0; i < GAME_BALL_MAX; i++)
                if (g.balls[i].active)
                    CHECK(g.balls[i].x >= GAME_PF_LEFT * GAME_FX &&
                          g.balls[i].x + GAME_BALL_SIZE * GAME_FX <= GAME_PF_RIGHT * GAME_FX &&
                          g.balls[i].y >= GAME_PF_TOP * GAME_FX && g.balls[i].y < FB_H * GAME_FX);
            for (int i = 0; i < GAME_SHOT_MAX; i++)
                if (g.shots[i].active)
                    CHECK(g.shots[i].y >= GAME_PF_TOP * GAME_FX && g.shots[i].x >= GAME_PF_LEFT * GAME_FX &&
                          g.shots[i].x + GAME_SHOT_W * GAME_FX <= GAME_PF_RIGHT * GAME_FX);
            if (g.state == GAME_ST_OVER) {
                skip_break(&g);
                in = no_input();
                in.launch = true;
                game_step(&g, &in);
            }
        }
    }
    CHECKF(drops > 10 && catches > 3 && shots > 0 && lost > 0, "drops %ld catches %ld shots %ld lost %ld",
           drops, catches, shots, lost);
}

int main(void) {
    test_life_lost_only_last_ball();
    test_drops_deterministic();
    test_catch_effects();
    test_effects_expire();
    test_paddle_width_clamp();
    test_shots();
    test_fire_ignored_without_shooter();
    test_object_caps();
    return test_summary("test_game_items");
}
