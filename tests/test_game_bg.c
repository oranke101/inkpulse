/* test_game_bg.c — assert-based tests for the INKPULSE game core (no framework). */
#include "test_game_util.h"

/* ---- Background patterns ------------------------------------------------------------------------------------- */

static void test_bg_tiles(void) {
    static uint8_t fb[FB_SIZE];
    for (int p = 0; p < BG_COUNT; p++) {
        int ink = 0;
        for (int y = 0; y < BG_TILE; y++)
            for (int x = 0; x < BG_TILE; x++) ink += bg_pixel(p, x, y);
        /* Density is the raw tile's ink: at most BG_MAX_INK of 256 px (4 %), the e-paper limit agreed in plan §12. */
        if (p == BG_NONE) CHECK(ink == 0);
        else CHECKF(ink > 0 && ink <= BG_MAX_INK, "pattern %s: %d px of ink", bg_name(p), ink);
        CHECK(strcmp(bg_name(p), "?") != 0);
        /* bg_fill draws exactly bg_pixel, tiled from (0, 0), in the rows asked for and nowhere else. */
        memset(fb, 0xFF, sizeof fb);
        bg_fill(fb, p, 20, 200);
        for (int y = 0; y < FB_H; y++)
            for (int x = 0; x < FB_W; x++) {
                int want = (y >= 20 && y < 200) ? bg_pixel(p, x, y) : 1;
                if (fb_get(fb, x, y) != want) CHECKF(0, "pattern %s differs at %d,%d", bg_name(p), x, y);
            }
        for (int y = 0; y < 3 * BG_TILE; y++) /* periodic */
            for (int x = 0; x < 3 * BG_TILE; x++) CHECK(bg_pixel(p, x, y) == bg_pixel(p, x % BG_TILE, y % BG_TILE));
    }
    CHECK(BG_MAX_INK * 100 <= 4 * BG_TILE * BG_TILE);
    CHECK(strcmp(bg_name(BG_COUNT), "?") == 0 && bg_pixel(BG_COUNT, 3, 3) == 0 && bg_pixel(-1, 3, 3) == 0);
    bg_fill(fb, BG_DOTS, -5, FB_H + 5); /* clipped, no overrun */
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh, int grow) {
    return x >= rx - grow && x < rx + rw + grow && y >= ry - grow && y < ry + rh + grow;
}

/* Is (x, y) inside the hole of a moving object (ball, item, shot), grown by `grow`? */
static int near_mover(const game_t *g, int x, int y, int grow) {
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g->balls[i].active && g->state != GAME_ST_OVER &&
            in_rect(x, y, g->balls[i].x / GAME_FX, g->balls[i].y / GAME_FX, GAME_BALL_SIZE, GAME_BALL_SIZE, grow))
            return 1;
    for (int i = 0; i < GAME_ITEM_MAX; i++)
        if (g->items[i].active &&
            in_rect(x, y, g->items[i].x / GAME_FX, g->items[i].y / GAME_FX, GAME_ITEM_W, GAME_ITEM_H, grow))
            return 1;
    for (int i = 0; i < GAME_SHOT_MAX; i++)
        if (g->shots[i].active &&
            in_rect(x, y, g->shots[i].x / GAME_FX, g->shots[i].y / GAME_FX, GAME_SHOT_W, GAME_SHOT_H, grow))
            return 1;
    return 0;
}

/* Check one rendered frame against the background rules; returns a short reason or NULL. `fb` is game_render(g).
 * The frame must equal a from-scratch computation: tile pixel outside every hole, white inside the margins. */
static const char *bg_frame_error(const game_t *g, const uint8_t *fb, int *ex, int *ey) {
    const int pattern = game_stage(g->level)->pattern, H = GAME_BG_HALO;
    const int msg = g->msg[0] || g->state == GAME_ST_PAUSED;
    const int px = g->paddle_x / GAME_FX;
    for (int y = GAME_PF_TOP; y < FB_H; y++)
        for (int x = GAME_PF_LEFT; x < GAME_PF_RIGHT; x++) {
            *ex = x;
            *ey = y;
            int v = fb_get(fb, x, y);
            if (msg && y >= GAME_MSG_Y - H && y < GAME_MSG_Y + 39 + H) continue; /* the message box (own test below) */
            if (near_mover(g, x, y, H)) {
                if (!near_mover(g, x, y, 0) && v) { /* in the margin, not on the object: white unless a brick/paddle is there */
                    int on_solid = in_rect(x, y, px, GAME_PADDLE_Y, g->paddle_w, GAME_PADDLE_H, 0);
                    for (int r = 0; r < GAME_BRICK_ROWS; r++)
                        for (int c = 0; c < GAME_BRICK_COLS; c++)
                            if (g->brick_hp[r][c] && in_rect(x, y, col_x(c), GAME_BRICK_Y0 + r * (GAME_BRICK_H + GAME_BRICK_GAP),
                                                             GAME_BRICK_W, GAME_BRICK_H, 0))
                                on_solid = 1;
                    if (!on_solid) return "ink in a moving object's margin";
                }
                continue;
            }
            if (y >= GAME_BG_Y1) { /* paddle band and below: no pattern at all */
                if (v && !in_rect(x, y, px, GAME_PADDLE_Y, g->paddle_w, GAME_PADDLE_H, 0)) return "ink in the paddle band";
                continue;
            }
            int brick = 0, inside = 0;
            for (int r = 0; r < GAME_BRICK_ROWS && !brick; r++)
                for (int c = 0; c < GAME_BRICK_COLS && !brick; c++) {
                    int bx = col_x(c), by = GAME_BRICK_Y0 + r * (GAME_BRICK_H + GAME_BRICK_GAP);
                    if (!g->brick_hp[r][c] || !in_rect(x, y, bx, by, GAME_BRICK_W, GAME_BRICK_H, H)) continue;
                    brick = 1;
                    if (!in_rect(x, y, bx, by, GAME_BRICK_W, GAME_BRICK_H, 0)) {
                        /* margin: white, unless the next brick starts here (the gap equals the margin, so it never does) */
                        if (v) return "ink in a brick's margin";
                    } else if (g->brick_hp[r][c] == 1 && !((g->brick_item[r] >> c) & 1u) &&
                               in_rect(x, y, bx + 3, by + 3, GAME_BRICK_W - 6, GAME_BRICK_H - 6, 0)) {
                        inside = 1;
                        if (v) return "pattern inside a hollow brick";
                    }
                }
            (void)inside;
            if (brick) continue;
            if (v != bg_pixel(pattern, x, y)) return v ? "ink that is not the pattern" : "pattern pixel missing";
        }
    return NULL;
}

static void test_bg_render(void) {
    static uint8_t fb[FB_SIZE], fb2[FB_SIZE];
    unsigned long frames = 0, f_play = 0, f_paused = 0, f_item = 0, f_shot = 0, f_gone = 0, f_multi = 0;
    int patterns_seen = 0;
    for (int stage = 1; stage <= game_level_count(); stage++) {
        game_t g;
        game_demo_t d;
        game_start_at(&g, 100u + (uint32_t)stage, stage);
        const int pattern = game_stage(stage)->pattern;
        patterns_seen |= 1 << pattern;
        /* Static while nothing moves: the first frame stays bit-identical through the break and READY. */
        game_render(&g, fb);
        for (int t = 0; t < (int)GAME_BREAK_TICKS + 50; t++) {
            game_input_t in = no_input();
            game_step(&g, &in);
            if (t % 97 == 0 || t == (int)GAME_BREAK_TICKS + 49) {
                game_render(&g, fb2);
                CHECKF(memcmp(fb, fb2, FB_SIZE) == 0, "stage %d: frame changed while nothing moved (t %d)", stage, t);
            }
        }
        /* The message box keeps a white margin (pattern never touches its frame). */
        CHECK(g.msg[0]);
        const int bw = fb_text_width(g.msg, 3) + 18, bx = (FB_W - bw) / 2; /* draw_message: text + 2 x (6 pad + 3 frame) */
        CHECK(fb_get(fb, bx, GAME_MSG_Y) && fb_get(fb, bx + bw - 1, GAME_MSG_Y) && !fb_get(fb, bx - 1, GAME_MSG_Y));
        for (int k = -GAME_BG_HALO; k < bw + GAME_BG_HALO; k++)
            for (int m = 1; m <= GAME_BG_HALO; m++)
                CHECKF(!fb_get(fb, bx + k, GAME_MSG_Y - m) && !fb_get(fb, bx + k, GAME_MSG_Y + 39 + m - 1),
                       "stage %d: pattern at the message box", stage);
        /* In play (the demo plays, items fall, shots fly): every sampled frame obeys the rules. */
        game_demo_init(&d, (uint32_t)stage);
        const int bricks0 = g.bricks_left;
        for (int t = 0; t < 30 * GAME_TICK_HZ && g.level == stage; t++) {
            game_input_t in;
            game_demo_input(&d, &g, &in);
            /* One paused frame (sampled at t = 707), then on with the game: the demo itself never unpauses. */
            if (t == 700 && g.state == GAME_ST_PLAY) in.pause = true;
            if (g.state == GAME_ST_PAUSED && t > 707 && g.break_ticks == 0) in.pause = true;
            /* Make sure items and shots are on screen in every stage, whatever the drop luck. */
            if (t == 1500 && g.state == GAME_ST_PLAY) {
                g.items[0] = (game_drop_t){(40 + stage * 6) * GAME_FX, 30 * GAME_FX, (uint8_t)(stage % GAME_ITEM_COUNT), true};
                g.shoot_ticks = SHOOT_TICKS_T;
            }
            if (g.state == GAME_ST_PLAY && game_shooter_active(&g) && t % 150 == 0) in.fire = true;
            game_step(&g, &in);
            if (g.lives < GAME_LIVES) g.lives = GAME_LIVES;
            if (t % 101) continue;
            f_play += g.state == GAME_ST_PLAY;
            f_paused += g.state == GAME_ST_PAUSED;
            f_item += n_items(&g) > 0;
            f_shot += n_shots(&g) > 0;
            f_gone += g.level == stage && g.bricks_left < bricks0;
            f_multi += game_ball_count(&g) > 1;
            game_render(&g, fb);
            game_render(&g, fb2);
            CHECK(memcmp(fb, fb2, FB_SIZE) == 0);
            int ex = 0, ey = 0;
            const char *err = bg_frame_error(&g, fb, &ex, &ey);
            CHECKF(err == NULL, "stage %d (%s) tick %d at %d,%d: %s", stage, bg_name(pattern), t, ex, ey, err);
            frames++;
        }
    }
    printf("test_game: background rules hold in %lu frames over %d stages (in play %lu, paused %lu, with an item %lu, "
           "with shots %lu, after a brick went %lu, several balls %lu; patterns seen: mask 0x%x)\n",
           frames, game_level_count(), f_play, f_paused, f_item, f_shot, f_gone, f_multi, (unsigned)patterns_seen);
    /* The run really covered what the rules are about. */
    CHECK(f_play > frames * 3 / 4 && f_paused >= 20);
    CHECK(f_item >= 100 && f_shot >= 100 && f_gone >= 500 && f_multi >= 20);
    CHECK(patterns_seen == (1 << BG_COUNT) - 1);
    /* The checker itself can fail: a stray pattern pixel inside a hollow brick or in the paddle band is caught. */
    game_t g;
    game_start_at(&g, 1, 1);
    int ex = 0, ey = 0;
    CHECK(game_stage(1)->pattern != BG_NONE && g.brick_hp[1][0] == 1);
    g.msg[0] = '\0';
    game_render(&g, fb);
    CHECK(bg_frame_error(&g, fb, &ex, &ey) == NULL);
    memcpy(fb2, fb, FB_SIZE);
    fb_fill_rect(fb2, col_x(0) + 10, GAME_BRICK_Y0 + (GAME_BRICK_H + GAME_BRICK_GAP) + 5, 1, 1, 1);
    CHECK(bg_frame_error(&g, fb2, &ex, &ey) != NULL);
    memcpy(fb2, fb, FB_SIZE);
    fb_fill_rect(fb2, 30, GAME_BG_Y1 + 1, 1, 1, 1);
    CHECK(bg_frame_error(&g, fb2, &ex, &ey) != NULL);
    memcpy(fb2, fb, FB_SIZE);
    fb_fill_rect(fb2, 100, 160, 3, 3, 1); /* a blob that is not the pattern */
    CHECK(bg_frame_error(&g, fb2, &ex, &ey) != NULL);
}

/* On a patterned stage the per-tick change stays local: the rows that change between two consecutive ticks are no more
 * than the moving objects with their margins (the device presents changed rectangles; its driver merges bands above 8). */
static void test_bg_dirty_small(void) {
    static uint8_t prev[FB_SIZE], cur[FB_SIZE];
    int worst = 0, stages = 0;
    for (int stage = 1; stage <= game_level_count(); stage++) {
        if (game_stage(stage)->pattern == BG_NONE) continue;
        stages++;
        game_t g;
        game_demo_t d;
        game_start_at(&g, 7, stage);
        game_demo_init(&d, 9);
        skip_break(&g);
        game_render(&g, prev);
        for (int t = 0; t < 6 * GAME_TICK_HZ && g.level == stage; t++) {
            game_input_t in;
            game_demo_input(&d, &g, &in);
            game_step(&g, &in);
            game_render(&g, cur);
            fb_rect_t r[8];
            int n = fb_dirty_rects(prev, cur, r, 8), rows = 0;
            for (int i = 0; i < n; i++) rows += r[i].h;
            /* One tick moves an object by at most 1 px: its rows + margins + 1; plus the paddle; a brick event may
             * redraw one brick cell per event; HUD text (14 rows) changes with the score or an effect icon. */
            int bound = GAME_PADDLE_H;
            bound += game_ball_count(&g) * (GAME_BALL_SIZE + 2 * GAME_BG_HALO + 1);
            bound += n_items(&g) * (GAME_ITEM_H + 2 * GAME_BG_HALO + 1) + n_shots(&g) * (GAME_SHOT_H + 2 * GAME_BG_HALO + 1);
            if (g.n_events) bound += 16 + g.n_events * (GAME_BRICK_H + 2 * GAME_BG_HALO + GAME_ITEM_H + GAME_SHOT_H);
            if (g.level == stage && g.state == GAME_ST_PLAY)
                CHECKF(rows <= bound, "stage %d tick %d: %d dirty rows > %d", stage, t, rows, bound);
            if (rows > worst) worst = rows;
            memcpy(prev, cur, FB_SIZE);
        }
    }
    CHECK(stages > 0);
    printf("test_game: patterned stages (%d): at most %d dirty rows in one tick\n", stages, worst);
}

int main(void) {
    test_bg_tiles();
    test_bg_render();
    test_bg_dirty_small();
    return test_summary("test_game_bg");
}
