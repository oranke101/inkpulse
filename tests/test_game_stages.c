/* test_game_stages.c — assert-based tests for the INKPULSE game core (no framework). */
#include "test_game_util.h"

/* ---- Stage data ------------------------------------------------------------------------------------------------ */

#define STAGE_SOLID_MAX 8

/* Cells a 12 px ball can be in: the grid plus the open strip above row 0 (index 0 here; grid row r is index r + 1).
 * The 2 px gaps to the side walls are closed; everything below the bottom row is open. Flood from below over cells
 * that are not unbreakable, 4-connected, optionally with one cell blocked. Returns the number of cells reached. */
static int stage_flood(const game_stage_t *st, int block_r, int block_c, uint8_t reach[GAME_BRICK_ROWS + 1][GAME_BRICK_COLS]) {
    int n = 0, grew = 1;
    memset(reach, 0, (GAME_BRICK_ROWS + 1) * GAME_BRICK_COLS);
    for (int c = 0; c < GAME_BRICK_COLS; c++)
        if (st->rows[GAME_BRICK_ROWS - 1][c] != '#' && !(block_r == GAME_BRICK_ROWS && block_c == c)) {
            reach[GAME_BRICK_ROWS][c] = 1;
            n++;
        }
    while (grew) {
        grew = 0;
        for (int r = 0; r <= GAME_BRICK_ROWS; r++)
            for (int c = 0; c < GAME_BRICK_COLS; c++) {
                if (reach[r][c] || (r > 0 && st->rows[r - 1][c] == '#') || (r == block_r && c == block_c)) continue;
                if ((r > 0 && reach[r - 1][c]) || (r < GAME_BRICK_ROWS && reach[r + 1][c]) || (c > 0 && reach[r][c - 1]) ||
                    (c < GAME_BRICK_COLS - 1 && reach[r][c + 1])) {
                    reach[r][c] = 1;
                    n++;
                    grew = 1;
                }
            }
    }
    return n;
}

/* Layout rules of stages.c; returns NULL or what is wrong. */
static const char *stage_error(const game_stage_t *st) {
    int breakable = 0, solid = 0, open = GAME_BRICK_COLS; /* open = cells that are not unbreakable, strip included */
    for (int r = 0; r < GAME_BRICK_ROWS; r++) {
        if (strlen(st->rows[r]) != GAME_BRICK_COLS) return "a row is not 10 characters";
        int row_solid = 0;
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            char ch = st->rows[r][c];
            if (!strchr(".123#*", ch)) return "unknown character";
            breakable += ch != '.' && ch != '#';
            row_solid += ch == '#';
        }
        if (row_solid == GAME_BRICK_COLS) return "a full row of unbreakable bricks";
        solid += row_solid;
        open += GAME_BRICK_COLS - row_solid;
    }
    if (breakable == 0) return "no breakable brick";
    if (solid > STAGE_SOLID_MAX) return "too many unbreakable bricks";
    if (st->pattern >= BG_COUNT) return "unknown pattern";
    /* No brick above an unbreakable one in the same column: every brick can be hit straight from below. (Bricks behind
     * an awning took the demo player 4-8 minutes each with the e-ink ball — a stage must not drag.) */
    for (int c = 0; c < GAME_BRICK_COLS; c++) {
        int solid_seen = 0;
        for (int r = GAME_BRICK_ROWS - 1; r >= 0; r--) {
            char ch = st->rows[r][c];
            if (ch == '#') solid_seen = 1;
            else if (ch != '.' && solid_seen) return "a brick shielded from below";
        }
    }
    /* No brick in a one-column slot: unbreakable bricks (or the side wall) lower down on both sides leave a 41 px
     * chimney that the ball rarely enters (one such brick took the demo 240 s). */
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            if (st->rows[r][c] == '.' || st->rows[r][c] == '#') continue;
            int closed = 0;
            for (int k = -1; k <= 1; k += 2) {
                int side = c + k < 0 || c + k >= GAME_BRICK_COLS; /* the wall */
                for (int rr = r + 1; rr < GAME_BRICK_ROWS && !side; rr++) side = st->rows[rr][c + k] == '#';
                closed += side;
            }
            if (closed == 2) return "a brick in a one-column slot";
        }
    uint8_t reach[GAME_BRICK_ROWS + 1][GAME_BRICK_COLS];
    if (stage_flood(st, -1, -1, reach) != open) return "a cell is sealed behind unbreakable bricks";
    /* No pocket behind a single cell: blocking any one cell may cut off at most one other cell (a one-cell alcove sends
     * the ball straight back; a bigger pocket with a one-cell door can hold a ball for a long time). */
    for (int r = 0; r <= GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            if (r > 0 && st->rows[r - 1][c] == '#') continue;
            if (stage_flood(st, r, c, reach) < open - 1 - 1) return "a pocket with a one-cell opening";
        }
    return NULL;
}

static int stage_hits(const game_stage_t *st) {
    int hits = 0;
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            char ch = st->rows[r][c];
            hits += ch == '*' ? 1 : (ch >= '1' && ch <= '3') ? ch - '0' : 0;
        }
    return hits;
}

static void test_stage_data(void) {
    /* The checker can fail: fixtures that break one rule each. */
    static const game_stage_t ok = {{"11.1111.11", "..........", "..#....#..", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t sealed = {{".#........", "#.#.......", ".#........", ".....1....", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t pocket = {{"##........", "..#.......", "#.........", ".....1....", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t alcove = {{"..#.......", ".#1#......", "..........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t shielded = {{"1.........", "..........", "#.........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t slot = {{".1........", "..........", "#.#.......", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t wallslot = {{"1.........", "..........", ".#........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t fullrow = {{"1111111111", "##########", "..........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t many = {{"#########.", "..........", "1.........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t empty = {{"..........", "....#.....", "..........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t shortrow = {{"111111111", "..........", "..........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t badchar = {{"1111141111", "..........", "..........", "..........", "..........", "..........", ".........."}, BG_DOTS};
    static const game_stage_t badpat = {{"1111111111", "..........", "..........", "..........", "..........", "..........", ".........."}, BG_COUNT};
    CHECK(stage_error(&ok) == NULL);
    CHECK(stage_error(&alcove) == NULL); /* a one-cell alcove is fine */
    CHECK(stage_error(&sealed) && strstr(stage_error(&sealed), "sealed"));
    CHECK(stage_error(&pocket) && strstr(stage_error(&pocket), "pocket"));
    CHECK(stage_error(&shielded) && strstr(stage_error(&shielded), "shielded"));
    CHECK(stage_error(&slot) && strstr(stage_error(&slot), "slot"));
    CHECK(stage_error(&wallslot) && strstr(stage_error(&wallslot), "slot"));
    CHECK(stage_error(&fullrow) && strstr(stage_error(&fullrow), "full row"));
    CHECK(stage_error(&many) && strstr(stage_error(&many), "too many"));
    CHECK(stage_error(&empty) && strstr(stage_error(&empty), "no breakable"));
    CHECK(stage_error(&shortrow) && strstr(stage_error(&shortrow), "10 characters"));
    CHECK(stage_error(&badchar) && strstr(stage_error(&badchar), "unknown character"));
    CHECK(stage_error(&badpat) && strstr(stage_error(&badpat), "pattern"));

    CHECK(game_level_count() >= 1 && game_level_count() <= 255);
    int min_hits = 1000, max_hits = 0;
    for (int stage = 1; stage <= game_level_count(); stage++) {
        const game_stage_t *st = game_stage(stage);
        const char *err = stage_error(st);
        CHECKF(err == NULL, "stage %d: %s", stage, err);
        /* Loading it gives exactly the bricks of the layout. */
        game_t g;
        game_start_at(&g, 3, stage);
        CHECK(g.level == stage && g.state == GAME_ST_BREAK);
        int breakable = 0;
        for (int r = 0; r < GAME_BRICK_ROWS; r++)
            for (int c = 0; c < GAME_BRICK_COLS; c++) {
                char ch = st->rows[r][c];
                int want = ch == '.' ? 0 : ch == '#' ? GAME_BRICK_SOLID : ch == '*' ? 1 : ch - '0';
                CHECKF(g.brick_hp[r][c] == want, "stage %d cell %d,%d", stage, r, c);
                CHECK((int)((g.brick_item[r] >> c) & 1u) == (ch == '*'));
                breakable += ch != '.' && ch != '#';
            }
        CHECK(g.bricks_left == breakable && count_live(&g) == breakable);
        int hits = stage_hits(st);
        if (hits < min_hits) min_hits = hits;
        if (hits > max_hits) max_hits = hits;
    }
    printf("test_game: %d stages, %d..%d hits per stage\n", game_level_count(), min_hits, max_hits);
    /* Out-of-range start stages fall back to stage 1. */
    game_t g;
    game_start_at(&g, 3, 0);
    CHECK(g.level == 1);
    game_start_at(&g, 3, game_level_count() + 1);
    CHECK(g.level == 1);
}

/* Every stage can be finished: the demo player clears it within a time bound for several seeds. Lives are topped up —
 * the demo's landing prediction ignores bricks, so it does lose balls; a failure here must mean "this stage cannot be
 * finished in reasonable time", not "the demo died". */
/* An e-ink ball is slow: a paddle-to-bricks round trip takes ~6-8 s, so the bound grows with the hits a stage needs. */
#define STAGE_CLEAR_MAX_S(hits) (120 + 15 * (hits))
static void test_stages_clearable(void) {
    int worst = 0, worst_stage = 0;
    long total = 0, runs = 0;
    for (int stage = 1; stage <= game_level_count(); stage++) {
        int stage_worst = 0;
        long stage_total = 0;
        for (uint32_t seed = 1; seed <= 4; seed++) {
            game_t g;
            game_demo_t d;
            game_start_at(&g, seed * 101u + (uint32_t)stage, stage);
            game_demo_init(&d, seed * 31u);
            int t = 0, cleared = 0;
            const int max_s = STAGE_CLEAR_MAX_S(stage_hits(game_stage(stage)));
            for (; t < max_s * GAME_TICK_HZ && !cleared; t++) {
                game_input_t in;
                game_demo_input(&d, &g, &in);
                game_step(&g, &in);
                if (g.lives < GAME_LIVES) g.lives = GAME_LIVES;
                cleared = has_event(&g, GAME_EV_LEVEL_CLEAR, -1);
            }
            CHECKF(cleared, "stage %d seed %u: not cleared in %d s (%d bricks left)", stage, (unsigned)seed,
                   max_s, g.bricks_left);
            if (t > stage_worst) stage_worst = t;
            total += t;
            stage_total += t;
            runs++;
        }
        if (stage_worst > worst) {
            worst = stage_worst;
            worst_stage = stage;
        }
        if (getenv("STAGE_TIMES"))
            printf("stage %2d: %2d hits, clear mean %3ld s, worst %3d s\n", stage, stage_hits(game_stage(stage)),
                   stage_total / 4 / GAME_TICK_HZ, stage_worst / GAME_TICK_HZ);
    }
    printf("test_game: demo clears all %d stages; mean %ld s, worst %d s (stage %d)\n", game_level_count(),
           total / runs / GAME_TICK_HZ, worst / GAME_TICK_HZ, worst_stage);
}

/* ---- Ending and laps -------------------------------------------------------------------------------------------- */

/* Clearing the last stage ends in ALL CLEAR (quiet, like game over); a launch starts lap 2 at stage 1 with score and
 * lives kept and a faster start speed. */
static void test_ending_and_lap(void) {
    static uint8_t f0[FB_SIZE], f1[FB_SIZE];
    game_t g;
    const int last = game_level_count();
    game_start_at(&g, 31, last);
    CHECK(g.level == last && g.lap == 0);
    skip_break(&g);
    game_input_t in = no_input();
    in.launch = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_PLAY);
    /* One brick left (the unbreakable ones stay); lose a life first so "lives kept" means something. */
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++)
            if (game_brick_breakable(g.brick_hp[r][c])) g.brick_hp[r][c] = 0;
    memset(g.brick_item, 0, sizeof g.brick_item);
    g.brick_hp[5][5] = 1;
    g.bricks_left = 1;
    g.lives = 2;
    g.score = 4321;
    g.balls[0].y = 180 * GAME_FX;
    int won = 0;
    for (int t = 0; t < 30 * GAME_TICK_HZ && !won; t++) {
        in = pin_under(&g, 5);
        game_step(&g, &in);
        won = has_event(&g, GAME_EV_GAME_WON, 0);
        if (won) CHECK(has_event(&g, GAME_EV_LEVEL_CLEAR, last)); /* same step, level-clear first */
    }
    CHECK(won);
    CHECK(g.state == GAME_ST_WON && strcmp(g.msg, "ALL CLEAR") == 0);
    CHECK(g.level == last && g.lap == 0 && g.score == 4331 && g.lives == 2);
    CHECK(game_wants_quiet(&g) && g.break_ticks == GAME_BREAK_TICKS);
    CHECK(game_ball_count(&g) == 0 && n_items(&g) == 0 && n_shots(&g) == 0 && g.paddle_w == GAME_PADDLE_W);
    /* Quiet: during the break nothing changes whatever the input; afterwards it waits for a launch. */
    game_render(&g, f0);
    uint32_t s = 5;
    for (int t = 0; t < (int)GAME_BREAK_TICKS; t++) {
        in = random_input(&s);
        in.launch = true;
        game_step(&g, &in);
        CHECK(g.state == GAME_ST_WON && g.n_events == 0);
    }
    game_render(&g, f1);
    CHECK(memcmp(f0, f1, FB_SIZE) == 0);
    for (int t = 0; t < 500; t++) {
        in = no_input();
        in.target_x = 30;
        in.fire = in.pause = true; /* anything but launch */
        game_step(&g, &in);
        CHECK(g.state == GAME_ST_WON && game_wants_quiet(&g));
    }
    game_render(&g, f1);
    CHECK(memcmp(f0, f1, FB_SIZE) == 0);
    game_request_break(&g); /* already quiet: no effect */
    CHECK(g.state == GAME_ST_WON && g.break_ticks == 0);
    /* Launch: lap 2. */
    uint32_t h_before = game_hash(&g);
    in = no_input();
    in.launch = true;
    const uint8_t before = g.state;
    game_step(&g, &in);
    CHECK(game_restart_step(before, g.state)); /* a new stop for the device: the lap's first picture gets a FULL */
    CHECK(g.state == GAME_ST_BREAK && g.level == 1 && g.lap == 1 && g.score == 4331 && g.lives == 2);
    CHECK(strcmp(g.msg, "LEVEL 1") == 0 && fully_reset(&g));
    CHECK(g.speed_px == game_lap_speed(1, 1) && g.speed_px == GAME_BALL_SPEED_BASE + GAME_BALL_SPEED_LAP);
    CHECK(g.bricks_left > 0 && g.bricks_left == count_live(&g));
    CHECK(game_hash(&g) != h_before);
    /* The lap is part of the hash and shows in the HUD (2-01 instead of LV 1). */
    game_t first;
    game_start_at(&first, 31, 1);
    game_t lap2 = first;
    lap2.lap = 1;
    CHECK(game_hash(&first) != game_hash(&lap2));
    game_render(&first, f0);
    game_render(&lap2, f1);
    CHECK(memcmp(f0, f1, FB_SIZE) != 0);
    CHECK(memcmp(f0 + GAME_HUD_H * FB_STRIDE, f1 + GAME_HUD_H * FB_STRIDE, FB_SIZE - GAME_HUD_H * FB_STRIDE) == 0);
    /* A lost life in lap 2 serves at the lap speed again; the lap counter saturates. */
    g.lap = 255;
    g.state = GAME_ST_WON;
    g.break_ticks = 0;
    in = no_input();
    in.launch = true;
    game_step(&g, &in);
    CHECK(g.lap == 255 && g.level == 1 && g.speed_px == GAME_BALL_SPEED_START_MAX);
    /* The demo player goes on by itself after ALL CLEAR. */
    game_demo_t d;
    game_demo_init(&d, 3);
    game_start_at(&g, 32, last);
    g.state = GAME_ST_WON;
    int resumed = 0;
    for (int t = 0; t < 20 * GAME_TICK_HZ && !resumed; t++) {
        game_demo_input(&d, &g, &in);
        game_step(&g, &in);
        resumed = g.lap == 1 && g.level == 1;
    }
    CHECK(resumed);
}

/* ---- Run-time tuning (one firmware starts the game or the demo) --------------------------------------------- */

static void test_tuning(void) {
    game_tuning_t def = game_default_tuning(), demo = game_demo_tuning();
    CHECK(def.item_one_in == GAME_ITEM_DROP_ONE_IN && def.item_round_robin == (GAME_ITEM_ROUND_ROBIN != 0));
    CHECK(def.speedup_hits == GAME_SPEEDUP_HITS && def.speedup_step == GAME_SPEEDUP_STEP);
    CHECK(def.speed_base == GAME_BALL_SPEED_BASE && def.speed_start_max == GAME_BALL_SPEED_START_MAX &&
          def.speed_max == GAME_BALL_SPEED_MAX);
    CHECK(demo.item_one_in == 2 && demo.item_round_robin && demo.speedup_hits == GAME_DEMO_SPEEDUP_HITS &&
          demo.speedup_step == GAME_DEMO_SPEEDUP_STEP);
    CHECK(demo.speed_base == GAME_DEMO_SPEED_BASE && demo.speed_start_max == GAME_DEMO_SPEED_START_MAX &&
          demo.speed_max == GAME_DEMO_SPEED_MAX);
    /* game_init / game_start_at use the defaults: the same run as game_start_tuned(NULL) and as the defaults given. */
    game_t a, b, c;
    game_init(&a, 77);
    game_start_tuned(&b, 77, 1, NULL);
    game_start_tuned(&c, 77, 1, &def);
    CHECK(game_hash(&a) == game_hash(&b) && game_hash(&a) == game_hash(&c) && memcmp(&a.tune, &def, sizeof def) == 0);
    /* The tuning is part of the state (hash) and bad values fall back to the defaults. */
    game_start_tuned(&b, 77, 1, &demo);
    CHECK(game_hash(&a) != game_hash(&b) && memcmp(&b.tune, &demo, sizeof demo) == 0);
    game_tuning_t bad = {0, false, 0, 2, 0, 0, 0, 0};
    game_start_tuned(&c, 77, 1, &bad);
    CHECK(c.tune.item_one_in == def.item_one_in && c.tune.speedup_hits == def.speedup_hits);
    CHECK(c.tune.speed_base == def.speed_base && c.tune.speed_start_max == def.speed_start_max &&
          c.tune.speed_max == def.speed_max && c.speed_px == game_level_speed(1));
    game_tuning_t disorder = demo; /* serve faster than the cap: the default speeds */
    disorder.speed_start_max = (uint8_t)(disorder.speed_max + 1);
    game_start_tuned(&c, 77, 1, &disorder);
    CHECK(c.tune.speed_max == def.speed_max && c.speed_px == game_level_speed(1));
    /* Demo tuning in play: items drop about every second brick and in turn; the ball serves at the demo speed and creeps
     * +GAME_DEMO_SPEEDUP_STEP every GAME_DEMO_SPEEDUP_HITS paddle hits up to the demo cap; a lost life serves at the demo
     * speed again. */
    game_t g;
    game_demo_t d;
    game_start_tuned(&g, 5, 1, &demo);
    game_demo_init(&d, 5);
    int drops = 0, destroyed = 0, by_type[GAME_ITEM_COUNT] = {0}, paddle_hits = 0, first_up_at = -1, first_up_to = 0;
    int peak = 0;
    const int base = g.speed_px;
    CHECK(base == GAME_DEMO_SPEED_BASE);
    for (int t = 0; t < 600 * GAME_TICK_HZ; t++) {
        game_input_t in;
        game_demo_input(&d, &g, &in);
        game_step(&g, &in);
        if (g.lives < GAME_LIVES) g.lives = GAME_LIVES;
        if (g.speed_px > peak) peak = g.speed_px;
        for (int i = 0; i < g.n_events; i++) {
            const game_event_t *e = &g.events[i];
            if (e->type == GAME_EV_BRICK_DESTROYED) destroyed++;
            if (e->type == GAME_EV_ITEM_DROP && e->arg < GAME_ITEM_COUNT) {
                drops++;
                by_type[e->arg]++;
            }
            if (e->type == GAME_EV_PADDLE && first_up_at < 0) paddle_hits++;
        }
        if (first_up_at < 0 && g.speed_px != base) {
            first_up_at = paddle_hits;
            first_up_to = g.speed_px;
        }
    }
    /* About every second brick drops an item (fewer: only two can fall at once), every type about equally often. */
    CHECKF(destroyed > 100 && drops * 5 > destroyed && drops * 5 < destroyed * 4, "drops %d of %d bricks", drops, destroyed);
    for (int i = 0; i < GAME_ITEM_COUNT; i++)
        CHECKF(by_type[i] * (GAME_ITEM_COUNT + 2) >= drops, "item %d dropped %d of %d times", i, by_type[i], drops);
    CHECKF(first_up_at == GAME_DEMO_SPEEDUP_HITS && first_up_to == base + GAME_DEMO_SPEEDUP_STEP,
           "first speed-up after %d hits to %d", first_up_at, first_up_to);
    CHECKF(peak == GAME_DEMO_SPEED_MAX, "demo peak speed %d", peak);
    /* Force a miss at the cap (the demo player doesn't miss): the new serve is back at the demo's serve speed. */
    game_start_tuned(&g, 6, 1, &demo);
    g.state = GAME_ST_READY;
    g.break_ticks = 0;
    game_input_t go = no_input();
    go.launch = true;
    game_step(&g, &go);
    game_set_ball_speed(&g, GAME_DEMO_SPEED_MAX);
    const int l0 = g.lives;
    for (int t = 0; t < 60 * GAME_TICK_HZ && g.lives == l0; t++) {
        game_input_t run = no_input();
        run.target_x = g.balls[0].x / GAME_FX < FB_W / 2 ? FB_W - 1 : 0; /* run away from the ball */
        game_step(&g, &run);
    }
    CHECK(g.lives == l0 - 1 && g.speed_px == GAME_DEMO_SPEED_BASE && g.speed_hits == 0);
    /* A new game after game over keeps the tuning; so does the next lap. */
    game_start_tuned(&g, 9, 1, &demo);
    g.state = GAME_ST_OVER;
    g.break_ticks = 0;
    game_input_t in = no_input();
    in.launch = true;
    game_step(&g, &in);
    CHECK(g.state == GAME_ST_BREAK && g.level == 1 && g.score == 0 && memcmp(&g.tune, &demo, sizeof demo) == 0);
    g.state = GAME_ST_WON;
    g.break_ticks = 0;
    game_step(&g, &in);
    CHECK(g.lap == 1 && memcmp(&g.tune, &demo, sizeof demo) == 0);
}

int main(void) {
    test_tuning();
    test_ending_and_lap();
    test_stage_data();
    test_stages_clearable();
    return test_summary("test_game_stages");
}
