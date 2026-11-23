/* test_game_demo_bricks.c — assert-based tests for the INKPULSE game core (no framework). */
#include "test_game_util.h"

/* IMG_4104 regression: three balls, only three bricks left at the top left. The demo must finish the level (its aim
 * rotates over the paddle and, when stalled, steers towards the remaining bricks) — the first demo looped for minutes. */
static void test_demo_finishes_corner_bricks(void) {
    unsigned worst = 0;
    for (uint32_t seed = 1; seed <= 10; seed++) {
        game_t g;
        game_demo_t d;
        start_play(&g, seed);
        catch_item(&g, GAME_ITEM_SPLIT);
        memset(g.brick_hp, 0, sizeof g.brick_hp);
        for (int c = 0; c < 3; c++) g.brick_hp[1][c] = 1;
        g.bricks_left = 3;
        game_demo_init(&d, seed * 31u);
        int t = 0, cleared = 0;
        for (; t < 180 * GAME_TICK_HZ && !cleared; t++) {
            game_input_t in;
            game_demo_input(&d, &g, &in);
            game_step(&g, &in);
            cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, -1);
        }
        CHECKF(cleared, "seed %u: corner bricks not cleared in 180 s", (unsigned)seed);
        if ((unsigned)t > worst) worst = (unsigned)t;
    }
    printf("test_game: demo clears 3 corner bricks with 3 balls, worst %u s\n", worst / GAME_TICK_HZ);
}

/* Two bricks left in the two top corners, one ball: the demo must still finish them. Regression: the stalled-demo aim
 * picked the remaining bricks in turn, in step with the ball's two landing sides, so it always aimed at the far corner
 * (out of reach) and some seeds never hit a brick again. */
static void test_demo_finishes_both_top_corners(void) {
    unsigned worst = 0, stuck = 0;
    for (uint32_t seed = 1; seed <= 120; seed++) {
        game_t g;
        game_demo_t d;
        start_play(&g, seed);
        static const int rc[][3] = {{0, 0, 1}, {0, GAME_BRICK_COLS - 1, 1}};
        only_bricks(&g, rc, 2);
        g.lives = 99;
        game_demo_init(&d, seed * 7919u);
        int t = 0, cleared = 0;
        for (; t < 300 * GAME_TICK_HZ && !cleared; t++) {
            game_input_t in;
            game_demo_input(&d, &g, &in);
            game_step(&g, &in);
            cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, -1);
        }
        if (!cleared) stuck++;
        if ((unsigned)t > worst) worst = (unsigned)t;
    }
    CHECKF(stuck == 0, "%u of 120 seeds: two top-corner bricks not cleared in 300 s", stuck);
    printf("test_game: demo clears both top corners with one ball, worst %u s\n", worst / GAME_TICK_HZ);
}

/* Shot lane centres as game.c fires them (2 px in from each paddle end). */
static int32_t shot_lane_left(int32_t px) { return px + 2 + GAME_SHOT_W / 2; }
static int32_t shot_lane_right(int32_t px, int w) { return px + w - 2 - GAME_SHOT_W + GAME_SHOT_W / 2; }

/* Demo with the shooter: bricks only in the far-right column, the ball bouncing straight up and down at the far left
 * (it can never reach that column) — only shots can clear it. The demo must walk a shot lane under the column and
 * clear it, and every fire must have a brick above one of the lanes. */
static void test_demo_shoots_at_bricks(void) {
    for (uint32_t seed = 1; seed <= 5; seed++) {
        game_t g;
        game_demo_t d;
        start_play(&g, seed);
        memset(g.brick_hp, 0, sizeof g.brick_hp);
        for (int r = 0; r < 4; r++) g.brick_hp[r][GAME_BRICK_COLS - 1] = 1;
        g.bricks_left = 4;
        g.brick_hp[GAME_BRICK_ROWS - 1][0] = 0;
        for (int i = 1; i < GAME_BALL_MAX; i++) g.balls[i].active = false;
        g.balls[0].x = (GAME_PF_LEFT + 1) * GAME_FX; /* far left, straight up */
        g.balls[0].y = 150 * GAME_FX;
        g.balls[0].vx = 0;
        g.balls[0].vy = -g.ball_speed;
        game_demo_init(&d, seed);
        int fires = 0, wasted = 0, t = 0;
        for (; t < 20 * GAME_TICK_HZ && g.bricks_left > 0 && g.state == GAME_ST_PLAY; t++) {
            g.shoot_ticks = 10 * GAME_TICK_HZ; /* keep the shooter on */
            g.balls[0].x = (GAME_PF_LEFT + 1) * GAME_FX;
            g.balls[0].vx = 0; /* keep it in the left lane */
            game_input_t in;
            game_demo_input(&d, &g, &in);
            if (in.fire) {
                fires++;
                int32_t px = g.paddle_x / GAME_FX, l = shot_lane_left(px), r = shot_lane_right(px, g.paddle_w);
                int32_t bl = GAME_BRICK_X0 + (GAME_BRICK_COLS - 1) * (GAME_BRICK_W + GAME_BRICK_GAP);
                if (!(r + GAME_SHOT_W / 2 > bl) && !(l + GAME_SHOT_W / 2 > bl)) wasted++;
            }
            game_step(&g, &in);
        }
        CHECKF(g.bricks_left == 0 || has_event(&g, GAME_EV_LEVEL_CLEAR, -1) || g.state == GAME_ST_BREAK,
               "seed %u: right column not cleared by shots in 20 s (left %d)", (unsigned)seed, g.bricks_left);
        CHECK(fires > 0);
        CHECKF(wasted == 0, "seed %u: %d shots fired with no brick above", (unsigned)seed, wasted);
    }
}

/* The demo player (demo.c) shows the game unattended: over a few 10-minute runs it must catch every item type, reach
 * three balls, fire shots, clear levels, and never get stuck (it launches and restarts by itself). */
static void test_demo_player(void) {
    unsigned caught[GAME_ITEM_COUNT] = {0};
    unsigned shots = 0, levels = 0, launches = 0, overs = 0, max_balls = 0, worst_idle = 0;
    for (uint32_t seed = 1; seed <= 6; seed++) {
        game_t g;
        game_demo_t d;
        game_init(&g, seed);
        game_demo_init(&d, seed * 7919u);
        uint32_t idle = 0; /* ticks without any event */
        for (int t = 0; t < 600 * GAME_TICK_HZ; t++) {
            game_input_t in;
            game_demo_input(&d, &g, &in);
            game_step(&g, &in);
            for (int i = 0; i < g.n_events; i++) {
                const game_event_t *e = &g.events[i];
                if (e->type == GAME_EV_ITEM_CATCH && e->arg < GAME_ITEM_COUNT) caught[e->arg]++;
                if (e->type == GAME_EV_SHOT) shots++;
                if (e->type == GAME_EV_LEVEL_CLEAR) levels++;
                if (e->type == GAME_EV_LAUNCH) launches++;
                if (e->type == GAME_EV_GAME_OVER) overs++;
            }
            idle = g.n_events ? 0 : idle + 1;
            if (idle > worst_idle) worst_idle = idle;
            unsigned nb = (unsigned)game_ball_count(&g);
            if (nb > max_balls) max_balls = nb;
        }
    }
    printf("test_game: demo 6 x 10 min: caught split %u wide %u narrow %u shoot %u, shots %u, levels %u, launches %u, "
           "game overs %u, max balls %u, longest silence %u ms\n",
           caught[GAME_ITEM_SPLIT], caught[GAME_ITEM_WIDE], caught[GAME_ITEM_NARROW], caught[GAME_ITEM_SHOOT], shots,
           levels, launches, overs, max_balls, worst_idle * 1000 / GAME_TICK_HZ);
    for (int i = 0; i < GAME_ITEM_COUNT; i++) CHECKF(caught[i] > 0, "item %d never caught", i);
    CHECK(max_balls == GAME_BALL_MAX);
    CHECK(shots > 0);
    CHECK(levels >= 6);
    CHECK(launches >= 6);
    CHECKF(worst_idle < 30u * GAME_TICK_HZ, "demo silent for %u ticks", worst_idle);
}

/* ---- Brick types (three-hit, unbreakable, item brick) ------------------------------------------------------ */

/* Fresh play state holding exactly the given bricks ({row, col, hp}); the paddle stands under column c. */
static void play_with(game_t *g, uint32_t seed, const int (*rc)[3], int n, int c) {
    start_play(g, seed);
    memset(g->brick_hp, 0, sizeof g->brick_hp);
    memset(g->brick_item, 0, sizeof g->brick_item);
    g->bricks_left = 0;
    for (int i = 0; i < n; i++) {
        g->brick_hp[rc[i][0]][rc[i][1]] = (uint8_t)rc[i][2];
        g->bricks_left += game_brick_breakable((uint8_t)rc[i][2]);
    }
    for (int t = 0; t < 400; t++) { /* walk the paddle under the column while the ball waits */
        keep_safe(g);
        game_input_t in = no_input();
        in.target_x = (int16_t)(col_x(c) + GAME_BRICK_W / 2);
        game_step(g, &in);
    }
    g->balls[0].y = 180 * GAME_FX;
    g->balls[0].vy = -g->ball_speed;
}

static void test_three_hit_brick(void) {
    game_t g;
    const int bricks[][3] = {{4, 5, 3}};
    play_with(&g, 21, bricks, 1, 5);
    uint32_t score0 = g.score;
    int hits = 0, destroyed = 0, cleared = 0;
    for (int t = 0; t < 60 * GAME_TICK_HZ && !cleared; t++) {
        game_input_t in = pin_under(&g, 5);
        int before = g.brick_hp[4][5];
        game_step(&g, &in);
        if (has_event(&g, GAME_EV_BRICK_HIT, 4)) {
            hits++;
            CHECK(!cleared && g.brick_hp[4][5] == before - 1 && g.bricks_left == 1);
        }
        destroyed += has_event(&g, GAME_EV_BRICK_DESTROYED, 4);
        cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, -1);
    }
    CHECK(cleared && hits == 2 && destroyed == 1);
    CHECK(g.score == score0 + 5 + 5 + 10);
    /* Each step of the way looks different on screen: 3, 2 and 1 hits left render differently. */
    static uint8_t f1[FB_SIZE], f2[FB_SIZE], f3[FB_SIZE];
    play_with(&g, 21, bricks, 1, 5);
    game_render(&g, f3);
    g.brick_hp[4][5] = 2;
    game_render(&g, f2);
    g.brick_hp[4][5] = 1;
    game_render(&g, f1);
    CHECK(memcmp(f1, f2, FB_SIZE) != 0 && memcmp(f2, f3, FB_SIZE) != 0 && memcmp(f1, f3, FB_SIZE) != 0);
}

static void test_unbreakable_brick(void) {
    game_t g;
    /* Ball: bounces off, no score, no brick-hit event, nothing counted. */
    const int bricks[][3] = {{4, 5, GAME_BRICK_SOLID}, {0, 0, 1}};
    play_with(&g, 22, bricks, 2, 5);
    CHECK(g.bricks_left == 1);
    uint32_t score0 = g.score;
    int solid = 0, paddle = 0;
    for (int t = 0; t < 30 * GAME_TICK_HZ; t++) {
        game_input_t in = pin_under(&g, 5);
        int32_t vy = g.balls[0].vy;
        game_step(&g, &in);
        if (has_event(&g, GAME_EV_BRICK_SOLID, 4)) {
            solid++;
            CHECK(vy < 0 && g.balls[0].vy > 0); /* bounced back down */
            CHECK(g.balls[0].y >= (GAME_BRICK_Y0 + 4 * (GAME_BRICK_H + GAME_BRICK_GAP) + GAME_BRICK_H) * GAME_FX);
        }
        paddle += has_event(&g, GAME_EV_PADDLE, -1);
        CHECK(!has_event(&g, GAME_EV_BRICK_HIT, -1) && !has_event(&g, GAME_EV_BRICK_DESTROYED, -1));
        CHECK(!has_event(&g, GAME_EV_ITEM_DROP, -1));
        CHECK(g.state == GAME_ST_PLAY);
    }
    CHECKF(solid >= 3 && paddle >= 3, "solid %d paddle %d", solid, paddle);
    CHECK(g.score == score0 && g.bricks_left == 1 && g.brick_hp[4][5] == GAME_BRICK_SOLID);
    /* Shots are absorbed: none gets past the bricks, the bricks stay. With the paddle under column 5 its two shot
     * lanes run up columns 4 and 6. */
    const int wall[][3] = {{4, 4, GAME_BRICK_SOLID}, {4, 6, GAME_BRICK_SOLID}, {0, 0, 1}};
    play_with(&g, 23, wall, 3, 5);
    g.shoot_ticks = SHOOT_TICKS_T;
    int fired = 0, stopped = 0;
    for (int t = 0; t < 8 * GAME_TICK_HZ; t++) {
        keep_safe(&g);
        game_input_t in = no_input();
        in.target_x = (int16_t)(col_x(5) + GAME_BRICK_W / 2);
        in.fire = t % 100 == 0;
        game_step(&g, &in);
        fired += has_event(&g, GAME_EV_SHOT, -1);
        stopped += count_event(&g, GAME_EV_BRICK_SOLID);
        for (int i = 0; i < GAME_SHOT_MAX; i++) /* no live shot above the brick's bottom edge */
            CHECK(!g.shots[i].active ||
                  g.shots[i].y >= (GAME_BRICK_Y0 + 4 * (GAME_BRICK_H + GAME_BRICK_GAP)) * GAME_FX);
    }
    CHECKF(fired >= 2 && stopped >= 2, "fired %d stopped %d", fired, stopped);
    CHECK(g.brick_hp[4][4] == GAME_BRICK_SOLID && g.brick_hp[4][6] == GAME_BRICK_SOLID);
    CHECK(g.bricks_left == 1 && g.score == score0);
    /* The stage clears when the last breakable brick goes, unbreakable ones still standing. */
    const int two[][3] = {{0, 0, GAME_BRICK_SOLID}, {4, 5, 1}};
    play_with(&g, 24, two, 2, 5);
    int cleared = 0;
    for (int t = 0; t < 30 * GAME_TICK_HZ && !cleared; t++) {
        game_input_t in = pin_under(&g, 5);
        game_step(&g, &in);
        cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, -1);
    }
    CHECK(cleared);
    /* The demo player never counts on an unbreakable brick: with only those left above a lane it does not fire. */
    const int shield[][3] = {{5, 5, GAME_BRICK_SOLID}, {2, 5, 1}};
    play_with(&g, 25, shield, 2, 5);
    game_demo_t d;
    game_demo_init(&d, 5);
    int demo_fires = 0;
    for (int t = 0; t < 10 * GAME_TICK_HZ; t++) {
        keep_safe(&g);
        g.shoot_ticks = SHOOT_TICKS_T;
        game_input_t in;
        game_demo_input(&d, &g, &in);
        demo_fires += in.fire;
        game_step(&g, &in);
    }
    CHECKF(demo_fires == 0, "demo fired %d shots at a shielded column", demo_fires);
}

static void test_item_brick(void) {
    /* Always drops when a slot is free, whatever the rng says. */
    for (uint32_t seed = 1; seed <= 40; seed++) {
        game_t g;
        const int bricks[][3] = {{4, 5, 1}, {0, 0, 1}};
        play_with(&g, seed, bricks, 2, 5);
        g.brick_item[4] = 1u << 5;
        game_t plain = g; /* same state, but an ordinary brick */
        plain.brick_item[4] = 0;
        CHECK(game_hash(&plain) != game_hash(&g)); /* the hash sees item bricks */
        int dropped = 0, destroyed = 0;
        for (int t = 0; t < 10 * GAME_TICK_HZ && !destroyed; t++) {
            game_input_t in = pin_under(&g, 5);
            game_step(&g, &in);
            destroyed = has_event(&g, GAME_EV_BRICK_DESTROYED, 4);
            dropped = has_event(&g, GAME_EV_ITEM_DROP, -1);
        }
        CHECKF(destroyed && dropped && n_items(&g) == 1, "seed %u: item brick did not drop", (unsigned)seed);
        CHECK(g.brick_item[4] == 0 && g.bricks_left == 1);
        CHECK(g.items[0].type < GAME_ITEM_COUNT);
    }
    /* Both item slots busy: no drop (the cap holds). As the last brick: no drop, the stage ends. */
    for (int last = 0; last <= 1; last++) {
        game_t g;
        const int bricks[][3] = {{4, 5, 1}, {0, 0, 1}};
        play_with(&g, 9, bricks, last ? 1 : 2, 5);
        g.brick_item[4] = 1u << 5;
        if (!last) {
            g.items[0] = (game_drop_t){20 * GAME_FX, 60 * GAME_FX, GAME_ITEM_WIDE, true};
            g.items[1] = (game_drop_t){340 * GAME_FX, 60 * GAME_FX, GAME_ITEM_WIDE, true};
        }
        int destroyed = 0, drops = 0;
        for (int t = 0; t < 10 * GAME_TICK_HZ && !destroyed; t++) {
            game_input_t in = pin_under(&g, 5);
            game_step(&g, &in);
            destroyed = has_event(&g, GAME_EV_BRICK_DESTROYED, 4);
            drops += count_event(&g, GAME_EV_ITEM_DROP);
        }
        CHECK(destroyed && drops == 0);
        if (last) CHECK(has_event(&g, GAME_EV_LEVEL_CLEAR, -1) && n_items(&g) == 0);
        else CHECK(n_items(&g) == 2);
    }
}

int main(void) {
    test_three_hit_brick();
    test_unbreakable_brick();
    test_item_brick();
    test_demo_player();
    test_demo_finishes_corner_bricks();
    test_demo_finishes_both_top_corners();
    test_demo_shoots_at_bricks();
    return test_summary("test_game_demo_bricks");
}
