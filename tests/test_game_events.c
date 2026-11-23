/* test_game_events.c — assert-based tests for the INKPULSE game core (no framework). */
#include "test_game_util.h"

static void rich_state(game_t *g) {
    catch_item(g, GAME_ITEM_SPLIT);
    catch_item(g, GAME_ITEM_WIDE);
    catch_item(g, GAME_ITEM_SHOOT);
    game_input_t in = no_input();
    in.fire = true;
    keep_safe(g);
    game_step(g, &in);
    g->items[0] = (game_drop_t){100 * GAME_FX, 100 * GAME_FX, GAME_ITEM_NARROW, true};
    g->items[1] = (game_drop_t){200 * GAME_FX, 120 * GAME_FX, GAME_ITEM_SPLIT, true};
}

static void test_full_reset(void) {
    /* Life lost. */
    game_t g;
    start_play(&g, 13);
    rich_state(&g);
    CHECK(game_ball_count(&g) == 3 && n_shots(&g) == 2 && n_items(&g) == 2 && g.paddle_w == GAME_PADDLE_W_WIDE);
    g.paddle_x = GAME_PF_LEFT * GAME_FX;
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        g.balls[i].x = (250 + 30 * i) * GAME_FX;
        g.balls[i].y = 200 * GAME_FX;
        g.balls[i].vx = 0;
        g.balls[i].vy = g.ball_speed;
    }
    game_input_t in = no_input();
    int lost = 0;
    for (int t = 0; t < 2000 && !lost; t++) {
        game_step(&g, &in);
        lost = has_event(&g, GAME_EV_LIFE_LOST, -1);
    }
    CHECK(lost && fully_reset(&g) && g.state == GAME_ST_BREAK);
    skip_break(&g);
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_READY && fully_reset(&g));

    /* Level clear (by a shot hitting the last brick). */
    start_play(&g, 14);
    rich_state(&g);
    static const int last[][3] = {{2, 2, 1}};
    only_bricks(&g, last, 1);
    g.paddle_x = 90 * GAME_FX;
    in = no_input();
    in.fire = true;
    memset(g.shots, 0, sizeof g.shots);
    int cleared = 0;
    for (int t = 0; t < 5 * GAME_TICK_HZ && !cleared; t++) {
        keep_safe(&g);
        game_step(&g, &in);
        in.fire = false;
        cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, 1);
    }
    CHECK(cleared && g.level == 2 && fully_reset(&g));

    /* Game over: nothing left on the frozen frame either. */
    start_play(&g, 15);
    rich_state(&g);
    g.lives = 1;
    g.paddle_x = GAME_PF_LEFT * GAME_FX;
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g.balls[i].active) {
            g.balls[i].x = 300 * GAME_FX;
            g.balls[i].y = 230 * GAME_FX;
            g.balls[i].vx = 0;
            g.balls[i].vy = g.ball_speed;
        }
    in = no_input();
    for (int t = 0; t < 1000 && g.state != GAME_ST_OVER; t++)
        game_step(&g, &in);
    CHECK(g.state == GAME_ST_OVER && n_items(&g) == 0 && n_shots(&g) == 0 && !game_shooter_active(&g));
    CHECK(g.paddle_w == GAME_PADDLE_W);
}

static void test_level_clear_by_shots(void) {
    game_t g;
    start_play(&g, 21);
    int cleared = 0, ball_events = 0;
    game_input_t in = no_input();
    for (int t = 0; t < 600 * GAME_TICK_HZ && !cleared; t++) {
        g.shoot_ticks = SHOOT_TICKS_T; /* keep the shooter on */
        /* Sweep the paddle across the columns, 1.5 s each. */
        int col = (t / (3 * GAME_TICK_HZ / 2)) % GAME_BRICK_COLS;
        in = no_input();
        in.target_x = (int16_t)(GAME_BRICK_X0 + col * (GAME_BRICK_W + GAME_BRICK_GAP) + GAME_BRICK_W / 2);
        in.fire = t % 20 == 0;
        keep_safe(&g);
        int32_t bx[GAME_BALL_MAX];
        bool was_active[GAME_BALL_MAX];
        for (int i = 0; i < GAME_BALL_MAX; i++) {
            bx[i] = g.balls[i].vx;
            was_active[i] = g.balls[i].active;
        }
        game_step(&g, &in);
        cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, 1);
        /* Balls never touched a brick: only shots did the work. (Balls a split item spawns this tick start with a new
         * velocity — only balls that existed before the step are compared.) */
        if (!cleared)
            for (int i = 0; i < GAME_BALL_MAX; i++)
                if (was_active[i] && g.balls[i].active && (g.balls[i].vy > 0 || g.balls[i].vx != bx[i]))
                    ball_events++;
    }
    CHECK(cleared);
    CHECK(ball_events == 0);
    CHECK(g.level == 2 && g.state == GAME_ST_BREAK && fully_reset(&g));
}

static void test_replay_with_items(void) {
    game_t a, b;
    uint32_t sa = 99, sb = 99;
    game_init(&a, 4242);
    game_init(&b, 4242);
    long catches = 0, shots = 0, lost = 0, ends = 0;
    for (int t = 0; t < 400000; t++) { /* long enough that items, shots and effect ends all occur (speed creep changed the paths) */
        game_input_t ia = auto_input(&a, &sa), ib = auto_input(&b, &sb);
        game_step(&a, &ia);
        game_step(&b, &ib);
        CHECKF(game_hash(&a) == game_hash(&b), "diverged at tick %d", t);
        catches += count_event(&a, GAME_EV_ITEM_CATCH);
        shots += count_event(&a, GAME_EV_SHOT);
        lost += count_event(&a, GAME_EV_BALL_LOST);
        ends += count_event(&a, GAME_EV_EFFECT_END);
        if (a.state == GAME_ST_OVER) {
            skip_break(&a);
            skip_break(&b);
        }
    }
    CHECKF(catches > 3 && shots > 0 && ends > 0, "catches %ld shots %ld ends %ld", catches, shots, ends);
    /* The hash sees item state: moving one item changes it. */
    game_t c = a;
    c.items[0].active = !c.items[0].active;
    CHECK(game_hash(&c) != game_hash(&a));
    c = a;
    c.shots[3].y += 1;
    CHECK(game_hash(&c) != game_hash(&a));
    c = a;
    c.balls[2].vx += 1;
    CHECK(game_hash(&c) != game_hash(&a));
    c = a;
    c.shoot_ticks += 1;
    CHECK(game_hash(&c) != game_hash(&a));
    c = a;
    c.paddle_w += 1;
    CHECK(game_hash(&c) != game_hash(&a));
    (void)lost;
}

static void test_event_spec(void) {
    /* Numbering: new events appended after PAUSE. */
    CHECK(GAME_EV_PAUSE == 8 && GAME_EV_ITEM_DROP == 9 && GAME_EV_ITEM_CATCH == 10 &&
          GAME_EV_SHOT == 11 && GAME_EV_BALL_LOST == 12 && GAME_EV_EFFECT_END == 13 &&
          GAME_EV_BRICK_SOLID == 14 && GAME_EV_GAME_WON == 15 && GAME_EV_COUNT == 16); /* appended with the stages */
    for (int i = 0; i < GAME_EV_COUNT; i++)
        CHECK(strcmp(game_event_name(i), "?") != 0);
    CHECK(strcmp(game_event_name(GAME_EV_COUNT), "?") == 0);
    CHECK(strcmp(game_event_name(GAME_EV_ITEM_DROP), "item_drop") == 0);
    CHECK(strcmp(game_event_name(GAME_EV_EFFECT_END), "effect_end") == 0);
    /* Args, from a long autoplay. */
    game_t g;
    uint32_t s = 5;
    game_init(&g, 777);
    int seen[GAME_EV_COUNT] = {0};
    for (int t = 0; t < 300000; t++) {
        int balls_before = game_ball_count(&g);
        game_input_t in = auto_input(&g, &s);
        if (balls_before > 1 && (t / 1000) % 3 == 0)
            in.target_x = 30; /* let some extra balls go */
        if (g.state == GAME_ST_PLAY && !g.break_ticks && t % 3000 == 0 && !g.items[0].active)
            g.items[0] = (game_drop_t){(40 + (t / 3000) % 300) * GAME_FX, 120 * GAME_FX,
                                       (uint8_t)((t / 3000) % GAME_ITEM_COUNT), true}; /* more items */
        game_step(&g, &in);
        int n_lost = 0;
        for (int i = 0; i < g.n_events; i++) {
            const game_event_t *e = &g.events[i];
            seen[e->type]++;
            switch (e->type) {
            case GAME_EV_ITEM_DROP:
            case GAME_EV_ITEM_CATCH:
            case GAME_EV_EFFECT_END:
                CHECK(e->arg < GAME_ITEM_COUNT);
                if (e->type == GAME_EV_EFFECT_END)
                    CHECK(e->arg != GAME_ITEM_SPLIT);
                break;
            case GAME_EV_SHOT:
                CHECK(e->arg == 0);
                break;
            case GAME_EV_BALL_LOST:
                n_lost++;
                CHECK(e->arg >= 1 && e->arg == balls_before - n_lost);
                CHECK(!has_event(&g, GAME_EV_LIFE_LOST, -1) || e->arg >= 1);
                break;
            default:
                break;
            }
        }
        if (g.state == GAME_ST_OVER) {
            skip_break(&g);
            game_input_t l = no_input();
            l.launch = true;
            game_step(&g, &l);
        }
    }
    CHECKF(seen[GAME_EV_ITEM_DROP] && seen[GAME_EV_ITEM_CATCH] && seen[GAME_EV_SHOT] &&
               seen[GAME_EV_BALL_LOST] && seen[GAME_EV_EFFECT_END],
           "drop %d catch %d shot %d lost %d end %d", seen[GAME_EV_ITEM_DROP], seen[GAME_EV_ITEM_CATCH],
           seen[GAME_EV_SHOT], seen[GAME_EV_BALL_LOST], seen[GAME_EV_EFFECT_END]);
}

/* With three balls, a requested break waits for all of them to move up, but never longer than
 * GAME_BREAK_WAIT_MAX_TICKS (the device's safety refresh depends on getting this break). Also prints the wait. Balls move naturally: lost balls are replaced by a
 * split item put on the paddle and caught by the normal step. */
static void test_break_wait_three_balls(void) {
    uint32_t worst = 0, total = 0, n = 0, dropped = 0, dropped_worst = 0;
    for (uint32_t seed = 1; seed <= 40; seed++) {
        game_t g;
        uint32_t s = seed;
        start_play(&g, seed);
        catch_item(&g, GAME_ITEM_SPLIT);
        int requested = 0;
        uint32_t asked = 0;
        for (int t = 0; t < 120 * GAME_TICK_HZ; t++) {
            if (g.state == GAME_ST_PLAY && !g.break_ticks && game_ball_count(&g) == GAME_BALL_MAX &&
                !requested && (xs(&s) % 400) == 0) {
                game_request_break(&g);
                requested = 1;
                asked = g.tick;
            }
            if (game_ball_count(&g) < GAME_BALL_MAX && g.state == GAME_ST_PLAY && !g.break_ticks &&
                !g.items[0].active) /* keep three in play */
                g.items[0] = (game_drop_t){g.paddle_x + (g.paddle_w - GAME_ITEM_W) * GAME_FX / 2,
                                           (GAME_PADDLE_Y - GAME_ITEM_H + 1) * GAME_FX, GAME_ITEM_SPLIT, true};
            game_input_t in = auto_input(&g, &s);
            game_step(&g, &in);
            if (requested && g.break_ticks == GAME_BREAK_TICKS) {
                if (g.state == GAME_ST_PLAY) {
                    uint32_t wait = g.tick - asked;
                    CHECKF(all_up(&g) || wait >= GAME_BREAK_WAIT_MAX_TICKS, "forced early: %u", (unsigned)wait);
                    CHECKF(wait <= GAME_BREAK_WAIT_MAX_TICKS + 1, "waited %u ticks", (unsigned)wait);
                    if (wait > worst)
                        worst = wait;
                    total += wait;
                    n++;
                } else { /* life lost / level clear gave a break anyway */
                    dropped++;
                    if (g.tick - asked > dropped_worst)
                        dropped_worst = g.tick - asked;
                }
                requested = 0;
            }
            if (g.state == GAME_ST_OVER)
                break;
        }
        if (requested) { /* still waiting when the run ended */
            dropped++;
            if (g.tick - asked > dropped_worst)
                dropped_worst = g.tick - asked;
        }
    }
    printf("test_game: requested break with 3 balls: %u taken in play, mean wait %u ms, worst %u ms; "
           "%u ended otherwise (life lost/level clear/run end), oldest %u ms\n",
           (unsigned)n, n ? (unsigned)(total / n * 1000 / GAME_TICK_HZ) : 0,
           (unsigned)(worst * 1000 / GAME_TICK_HZ), (unsigned)dropped,
           (unsigned)(dropped_worst * 1000 / GAME_TICK_HZ));
    CHECK(n > 20);
    CHECKF(worst <= GAME_BREAK_WAIT_MAX_TICKS + 1, "worst wait %u ticks", (unsigned)worst);
}

/* Speed creep: +GAME_SPEEDUP_STEP px/s every GAME_SPEEDUP_HITS paddle hits, capped at GAME_BALL_SPEED_MAX, applied to the
 * moving balls; a lost life (new serve) goes back to the level speed. */
static void test_speed_creep(void) {
    game_t g;
    uint32_t s = 3;
    game_init(&g, 77);
    CHECK(g.speed_px == game_level_speed(1));
    int hits = 0, lives = g.lives, peak = g.speed_px;
    bool reset_seen = false;
    for (int t = 0; t < 900 * GAME_TICK_HZ && g.state != GAME_ST_OVER; t++) {
        game_input_t in = auto_input(&g, &s);
        int before = g.speed_px;
        game_step(&g, &in);
        if (has_event(&g, GAME_EV_LIFE_LOST, -1) || g.lives != lives) {
            lives = g.lives;
            hits = 0;
            CHECK(g.speed_px == game_level_speed(g.level));
            reset_seen = true;
            continue;
        }
        if (has_event(&g, GAME_EV_LEVEL_CLEAR, -1)) {
            hits = 0;
            CHECK(g.speed_px == game_level_speed(g.level));
            continue;
        }
        hits += count_event(&g, GAME_EV_PADDLE);
        int want = before;
        if (count_event(&g, GAME_EV_PADDLE) && hits >= GAME_SPEEDUP_HITS) {
            hits -= GAME_SPEEDUP_HITS;
            want = before + GAME_SPEEDUP_STEP > GAME_BALL_SPEED_MAX ? GAME_BALL_SPEED_MAX : before + GAME_SPEEDUP_STEP;
            if (before >= GAME_BALL_SPEED_MAX) want = before;
        }
        CHECKF(g.speed_px == want, "tick %d: speed %d want %d (hits %d)", t, g.speed_px, want, hits);
        CHECK(g.speed_px <= GAME_BALL_SPEED_MAX);
        if (g.speed_px > peak) peak = g.speed_px;
        for (int i = 0; i < GAME_BALL_MAX; i++) { /* every moving ball has the current speed (±4 %: components are ~64 units/tick, each truncated) */
            const game_ball_t *b = &g.balls[i];
            if (!b->active || (b->vx == 0 && b->vy == 0)) continue;
            int64_t v2 = (int64_t)b->vx * b->vx + (int64_t)b->vy * b->vy, w = g.ball_speed;
            CHECKF(v2 * 100 <= w * w * 108 && v2 * 100 >= w * w * 92, "ball %d speed off: %lld vs %lld", i,
                   (long long)v2, (long long)(w * w));
        }
    }
    /* Force a miss at a raised speed: the new serve must be back at the level speed. */
    start_play(&g, 78);
    game_set_ball_speed(&g, game_level_speed(g.level) + 10);
    g.speed_hits = 3;
    int l0 = g.lives;
    for (int t = 0; t < 60 * GAME_TICK_HZ && g.lives == l0; t++) {
        game_input_t in = no_input();
        in.target_x = g.balls[0].x / GAME_FX < FB_W / 2 ? FB_W - 1 : 0; /* run away from the ball */
        game_step(&g, &in);
    }
    CHECK(g.lives == l0 - 1);
    CHECK(g.speed_px == game_level_speed(g.level) && g.speed_hits == 0);
    printf("test_game: speed creep peak %d px/s (level 1 base %d, cap %d), reset seen in play %d, forced miss ok\n", peak,
           (int)game_level_speed(1), GAME_BALL_SPEED_MAX, reset_seen);
    CHECK(peak > game_level_speed(1));
}

int main(void) {
    test_speed_creep();
    test_full_reset();
    test_level_clear_by_shots();
    test_replay_with_items();
    test_event_spec();
    test_break_wait_three_balls();
    return test_summary("test_game_events");
}
