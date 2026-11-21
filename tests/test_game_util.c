/* test_game_util.c — helpers shared by the test_game_*.c executables. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bg.h"
#include "fb.h"
#include "demo.h"
#include "game.h"

#include "test_game_util.h"

int g_failures;
unsigned long long g_checks;

uint32_t xs(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

game_input_t no_input(void) {
    game_input_t in = {.target_x = GAME_NO_TARGET};
    return in;
}

/* Scripted random input: mixes touch, keys, launch and occasional pause. */
game_input_t random_input(uint32_t *s) {
    game_input_t in = no_input();
    uint32_t r = xs(s);
    if (r & 1)
        in.target_x = (int16_t)(r >> 8) % FB_W;
    else {
        in.left = (r >> 2) & 1;
        in.right = (r >> 3) & 1;
    }
    in.launch = (r >> 4) % 50 == 0;
    in.pause = (r >> 12) % 3000 == 0;
    in.fire = (r >> 20) % 30 == 0;
    return in;
}

/* Centre x (px) of the ball to follow: the lowest one coming down, else the
 * lowest one. */
int follow_x(const game_t *g) {
    int best = -1;
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        const game_ball_t *b = &g->balls[i];
        if (!b->active)
            continue;
        if (best < 0) {
            best = i;
            continue;
        }
        const game_ball_t *c = &g->balls[best];
        int bd = b->vy > 0, cd = c->vy > 0;
        if ((bd && !cd) || (bd == cd && b->y > c->y))
            best = i;
    }
    return best < 0 ? FB_W / 2 : g->balls[best].x / GAME_FX + GAME_BALL_SIZE / 2;
}

int all_up(const game_t *g) {
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g->balls[i].active && g->balls[i].vy >= 0)
            return 0;
    return 1;
}

/* Autoplay: keep the paddle under the ball, with a varying offset for angles. */
game_input_t auto_input(const game_t *g, uint32_t *s) {
    game_input_t in = no_input();
    int bx = follow_x(g);
    uint32_t r = xs(s);
    int off = (int)(r % 41) - 20;
    in.target_x = (int16_t)(bx + (g->state == GAME_ST_PLAY ? off / 2 : 0));
    in.launch = g->state == GAME_ST_READY;
    in.fire = game_shooter_active(g) && (r >> 12) % 25 == 0;
    return in;
}

void skip_break(game_t *g) {
    game_input_t in = no_input();
    while (g->break_ticks > 0)
        game_step(g, &in);
}

int count_live(const game_t *g) {
    int n = 0;
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++)
            n += game_brick_breakable(g->brick_hp[r][c]); /* unbreakable bricks are not counted in bricks_left */
    return n;
}

/* Ball (top-left bx,by) overlaps brick r,c shrunk by `inset` (1/256 px). */
int brick_overlaps_in(int r, int c, int32_t bx, int32_t by, int32_t inset) {
    const int32_t S = GAME_BALL_SIZE * GAME_FX;
    int32_t l = (GAME_BRICK_X0 + c * (GAME_BRICK_W + GAME_BRICK_GAP)) * GAME_FX + inset;
    int32_t t = (GAME_BRICK_Y0 + r * (GAME_BRICK_H + GAME_BRICK_GAP)) * GAME_FX + inset;
    int32_t w = GAME_BRICK_W * GAME_FX - 2 * inset, h = GAME_BRICK_H * GAME_FX - 2 * inset;
    return bx < l + w && bx + S > l && by < t + h && by + S > t;
}

int brick_overlaps(int r, int c, int32_t bx, int32_t by) {
    return brick_overlaps_in(r, c, bx, by, 0);
}

/* Box (1/256 px) overlaps brick r,c. */
int brick_overlaps_box(int r, int c, int32_t x, int32_t y, int32_t w, int32_t h) {
    int32_t l = (GAME_BRICK_X0 + c * (GAME_BRICK_W + GAME_BRICK_GAP)) * GAME_FX;
    int32_t t = (GAME_BRICK_Y0 + r * (GAME_BRICK_H + GAME_BRICK_GAP)) * GAME_FX;
    return x < l + GAME_BRICK_W * GAME_FX && x + w > l && y < t + GAME_BRICK_H * GAME_FX && y + h > t;
}

int has_event(const game_t *g, int type, int arg) {
    for (int i = 0; i < g->n_events; i++)
        if (g->events[i].type == type && (arg < 0 || g->events[i].arg == arg))
            return 1;
    return 0;
}

int count_event(const game_t *g, int type) {
    int n = 0;
    for (int i = 0; i < g->n_events; i++)
        n += g->events[i].type == type;
    return n;
}

int n_items(const game_t *g) {
    int n = 0;
    for (int i = 0; i < GAME_ITEM_MAX; i++)
        n += g->items[i].active;
    return n;
}

int n_shots(const game_t *g) {
    int n = 0;
    for (int i = 0; i < GAME_SHOT_MAX; i++)
        n += g->shots[i].active;
    return n;
}

/* Park every active ball below the bricks, moving up, so a test can run play
 * ticks without hitting anything or losing a ball. Call before each step. */
void keep_safe(game_t *g) {
    for (int i = 0; i < GAME_BALL_MAX; i++)
        if (g->balls[i].active) {
            g->balls[i].x = (40 + 120 * i) * GAME_FX;
            g->balls[i].y = 170 * GAME_FX;
            g->balls[i].vx = g->ball_speed / 2; /* ~30 degrees, up and right */
            g->balls[i].vy = -(g->ball_speed * 7 / 8);
        }
}

/* Fresh game in play (serve launched). */
void start_play(game_t *g, uint32_t seed) {
    game_init(g, seed);
    skip_break(g);
    game_input_t in = no_input();
    in.launch = true;
    game_step(g, &in);
}

/* Put an item of `type` on the paddle and step once: it is caught. */
void catch_item(game_t *g, int type) {
    g->items[0] = (game_drop_t){g->paddle_x + (g->paddle_w - GAME_ITEM_W) * GAME_FX / 2,
                                (GAME_PADDLE_Y - GAME_ITEM_H + 1) * GAME_FX, (uint8_t)type, true};
    keep_safe(g);
    game_input_t in = no_input();
    game_step(g, &in);
}

int32_t paddle_centre2(const game_t *g) { return 2 * g->paddle_x + g->paddle_w * GAME_FX; }

/* Set up a level with exactly the given bricks (others empty). */
void only_bricks(game_t *g, const int (*rc)[3], int n) {
    memset(g->brick_hp, 0, sizeof g->brick_hp);
    g->bricks_left = 0;
    for (int i = 0; i < n; i++) {
        g->brick_hp[rc[i][0]][rc[i][1]] = (uint8_t)rc[i][2];
        g->bricks_left++;
    }
}

int32_t col_x(int c) { return GAME_BRICK_X0 + c * (GAME_BRICK_W + GAME_BRICK_GAP); }

/* Keep ball 0 going straight up and down under the middle of column c, with the paddle below it. Call before each step. */
game_input_t pin_under(game_t *g, int c) {
    game_ball_t *b = &g->balls[0];
    b->x = (col_x(c) + (GAME_BRICK_W - GAME_BALL_SIZE) / 2) * GAME_FX;
    b->vx = 0;
    b->vy = b->vy < 0 ? -g->ball_speed : g->ball_speed;
    game_input_t in = no_input();
    in.target_x = (int16_t)(col_x(c) + GAME_BRICK_W / 2);
    return in;
}

int fully_reset(const game_t *g) {
    if (game_ball_count(g) != 1 || !g->balls[0].active)
        return 0;
    if (g->paddle_w != GAME_PADDLE_W || g->size_item != GAME_ITEM_COUNT || g->size_ticks || g->shoot_ticks)
        return 0;
    if (game_shooter_active(g) || n_items(g) || n_shots(g))
        return 0;
    /* Ball on the paddle, using the normal width. */
    return g->balls[0].vx == 0 && g->balls[0].vy == 0 &&
           g->balls[0].x == g->paddle_x + (GAME_PADDLE_W - GAME_BALL_SIZE) * GAME_FX / 2;
}

int test_summary(const char *name) {
    if (g_failures) {
        fprintf(stderr, "%s: %d of %llu checks FAILED\n", name, g_failures, g_checks);
        return 1;
    }
    printf("%s: all %llu checks passed\n", name, g_checks);
    return 0;
}
