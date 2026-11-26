/* test_iw_core.c — INKWELL rules, physics and stage table (plan §15, D44). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "inkwell.h"
#include "iw_sfx.h"

#include "test_game_util.h"

static const iw_input_t k_none = {0};

/* Start stage n and roll (past READY). */
static void play_at(iw_game_t *g, int n) {
    iw_start_at(g, n);
    iw_step(g, &(iw_input_t){.tap = true});
}

static bool iw_has_event(const iw_game_t *g, int type) {
    for (int i = 0; i < g->n_events; i++)
        if (g->events[i].type == type) return true;
    return false;
}

static void find_tile(int stage, char ch, int *c, int *r) {
    *c = *r = -1;
    for (int rr = 0; rr < IW_ROWS; rr++)
        for (int cc = 0; cc < IW_COLS; cc++)
            if (iw_tile(stage, cc, rr) == ch) *c = cc, *r = rr;
}

static void place(iw_game_t *g, int px, int py) {
    g->x = px * IW_FX + IW_FX / 2;
    g->y = py * IW_FX + IW_FX / 2;
    g->vx = g->vy = 0;
}

/* Every stage: right size, one S and one G, a 4-connected floor path from S to G that avoids walls and holes. */
static void test_stage_table(void) {
    CHECK(iw_stage_count() >= 10);
    CHECK(iw_stage(0) == NULL && iw_stage(iw_stage_count() + 1) == NULL);
    for (int n = 1; n <= iw_stage_count(); n++) {
        const iw_stage_t *s = iw_stage(n);
        int ns = 0, ng = 0;
        for (int r = 0; r < IW_ROWS; r++) {
            CHECKF(strlen(s->rows[r]) == IW_COLS, "stage %d row %d has %zu chars", n, r, strlen(s->rows[r]));
            for (int c = 0; c < IW_COLS; c++) {
                const char ch = s->rows[r][c];
                CHECKF(strchr("#.OSG", ch) != NULL, "stage %d: bad tile '%c'", n, ch);
                ns += ch == 'S';
                ng += ch == 'G';
            }
        }
        CHECKF(ns == 1 && ng == 1, "stage %d: %d starts, %d goals", n, ns, ng);
        CHECKF(s->time_s >= 30, "stage %d time %u", n, (unsigned)s->time_s);
        int sc, sr, gc, gr;
        find_tile(n, 'S', &sc, &sr);
        find_tile(n, 'G', &gc, &gr);
        bool seen[IW_ROWS][IW_COLS] = {{false}};
        int qc[IW_ROWS * IW_COLS], qr[IW_ROWS * IW_COLS], head = 0, tail = 0;
        qc[tail] = sc, qr[tail++] = sr, seen[sr][sc] = true;
        while (head < tail) {
            const int c = qc[head], r = qr[head++];
            static const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (int k = 0; k < 4; k++) {
                const int c2 = c + d[k][0], r2 = r + d[k][1];
                const char t = iw_tile(n, c2, r2);
                if (t == '#' || t == 'O' || seen[r2][c2]) continue;
                seen[r2][c2] = true;
                qc[tail] = c2, qr[tail++] = r2;
            }
        }
        CHECKF(seen[gr][gc], "stage %d: no path from S to G", n);
    }
}

/* A level board: the ball never moves, and the frame never changes (a still unit drives no pixels). */
static void test_rest_is_still(void) {
    for (int n = 1; n <= iw_stage_count(); n++) {
        iw_game_t g;
        play_at(&g, n);
        static uint8_t a[FB_SIZE], b[FB_SIZE];
        const int32_t x0 = g.x, y0 = g.y;
        iw_render(&g, a);
        for (int t = 0; t < IW_TICK_HZ * 20; t++) iw_step(&g, &k_none);
        CHECKF(g.x == x0 && g.y == y0, "stage %d: ball moved at rest", n);
        iw_render(&g, b);
        /* The HUD timer counts down; the rest of the frame stays exactly the same. */
        CHECKF(memcmp(a + FB_STRIDE * IW_HUD_H, b + FB_STRIDE * IW_HUD_H, FB_SIZE - FB_STRIDE * IW_HUD_H) == 0,
               "stage %d: playfield changed at rest", n);
    }
}

/* After a roll, letting go stops the ball exactly (rest snap) within a few seconds. */
static void test_roll_then_stop(void) {
    iw_game_t g;
    play_at(&g, 1);
    for (int t = 0; t < IW_TICK_HZ / 2; t++) iw_step(&g, &(iw_input_t){.tx = 800});
    CHECK(g.vx > 0);
    for (int t = 0; t < IW_TICK_HZ * 4; t++) iw_step(&g, &k_none);
    CHECK(g.vx == 0 && g.vy == 0);
    const int32_t x = g.x;
    for (int t = 0; t < IW_TICK_HZ; t++) iw_step(&g, &k_none);
    CHECK(g.x == x);
}

/* Tilted into a wall, the ball settles against it on one pixel. */
static void test_rest_against_wall(void) {
    for (int dir = 0; dir < 4; dir++) {
        iw_game_t g;
        play_at(&g, 1);
        const iw_input_t in = {.tx = (int16_t)(dir == 0 ? 600 : dir == 1 ? -600 : 0),
                               .ty = (int16_t)(dir == 2 ? 600 : dir == 3 ? -600 : 0)};
        for (int t = 0; t < IW_TICK_HZ * 8; t++) iw_step(&g, &in);
        CHECKF(g.state == IW_ST_PLAY, "dir %d state %d", dir, g.state);
        const int px = iw_ball_px(&g), py = iw_ball_py(&g);
        for (int t = 0; t < IW_TICK_HZ * 3; t++) {
            iw_step(&g, &in);
            CHECKF(iw_ball_px(&g) == px && iw_ball_py(&g) == py, "dir %d: jitter at tick %d", dir, t);
            CHECKF(!iw_has_event(&g, IW_EV_WALL), "dir %d: click while resting", dir);
        }
    }
}

/* No tunnelling and no overlap: whatever the tilt, the ball's centre stays at least R - 1 px from every wall. */
static void test_walls_hold(void) {
    srand(99);
    for (int n = 1; n <= iw_stage_count(); n++) {
        iw_game_t g;
        play_at(&g, n);
        iw_input_t in = {0};
        for (int t = 0; t < IW_TICK_HZ * 60 && g.state == IW_ST_PLAY; t++) {
            if (t % 40 == 0) in = (iw_input_t){.tx = (int16_t)(rand() % 2001 - 1000), .ty = (int16_t)(rand() % 2001 - 1000)};
            const int32_t sx = g.x, sy = g.y;
            iw_step(&g, &in);
            if (g.state != IW_ST_PLAY) break;
            const int px = iw_ball_px(&g), py = iw_ball_py(&g);
            CHECKF(abs(g.x - sx) < IW_FX && abs(g.y - sy) < IW_FX, "stage %d: jump", n);
            for (int r = 0; r < IW_ROWS; r++)
                for (int c = 0; c < IW_COLS; c++) {
                    if (iw_tile(n, c, r) != '#') continue;
                    const int x0 = c * IW_TILE, y0 = IW_PF_Y + r * IW_TILE;
                    const int qx = px < x0 ? x0 : px > x0 + IW_TILE ? x0 + IW_TILE : px;
                    const int qy = py < y0 ? y0 : py > y0 + IW_TILE ? y0 + IW_TILE : py;
                    const int d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy);
                    CHECKF(d2 >= (IW_BALL_R - 1) * (IW_BALL_R - 1), "stage %d tick %d: ball at %d,%d in wall %d,%d", n, t,
                           px, py, c, r);
                }
        }
    }
}

/* Speed cap; a fast impact clicks with its speed. */
static void test_speed_cap_and_click(void) {
    iw_game_t g;
    play_at(&g, 3); /* open room */
    int32_t vmax = 0;
    bool clicked = false;
    int arg = 0;
    for (int t = 0; t < IW_TICK_HZ * 6 && g.state == IW_ST_PLAY; t++) {
        iw_step(&g, &(iw_input_t){.ty = 1000});
        if (g.vy > vmax) vmax = g.vy;
        for (int i = 0; i < g.n_events; i++)
            if (g.events[i].type == IW_EV_WALL && !clicked) clicked = true, arg = g.events[i].arg;
    }
    const int32_t cap = IW_SPEED_MAX * IW_FX / IW_TICK_HZ;
    CHECKF(vmax <= cap + 1 && vmax > cap * 9 / 10, "vmax %d cap %d", (int)vmax, (int)cap);
    CHECKF(clicked && arg >= IW_CLICK_MIN && arg <= IW_SPEED_MAX + 1, "click %d arg %d", clicked, arg);
    game_sfx_t fx;
    CHECK(iw_sfx(&(iw_event_t){IW_EV_WALL, (uint8_t)arg}, &fx) && fx.n == 1 && !fx.jingle);
}

/* A ball over a hole falls: a ball lost, a quiet break, then the same stage from its start. */
static void test_hole(void) {
    iw_game_t g;
    play_at(&g, 3);
    int c, r;
    find_tile(3, 'O', &c, &r);
    place(&g, c * IW_TILE + IW_TILE / 2 + IW_HOLE_PULL_R - 2, IW_PF_Y + r * IW_TILE + IW_TILE / 2);
    bool fell = false;
    for (int t = 0; t < IW_TICK_HZ && !fell; t++) {
        iw_step(&g, &k_none);
        fell = iw_has_event(&g, IW_EV_HOLE);
    }
    CHECK(fell && g.balls == IW_BALLS - 1 && !g.visible && g.state == IW_ST_BREAK && iw_wants_quiet(&g));
    for (int t = 0; t < IW_TICK_HZ * IW_BREAK_MS / 1000 + 2; t++) iw_step(&g, &(iw_input_t){.tx = 1000, .tap = false});
    int sc, sr;
    find_tile(3, 'S', &sc, &sr);
    CHECK(g.state == IW_ST_READY && g.stage == 3 && g.visible && iw_ball_px(&g) == sc * IW_TILE + IW_TILE / 2);
}

/* Outside the pull the hole does nothing. */
static void test_hole_edge(void) {
    iw_game_t g;
    play_at(&g, 3);
    int c, r;
    find_tile(3, 'O', &c, &r);
    place(&g, c * IW_TILE + IW_TILE / 2 + IW_HOLE_PULL_R + 1, IW_PF_Y + r * IW_TILE + IW_TILE / 2);
    const int32_t x = g.x;
    for (int t = 0; t < IW_TICK_HZ; t++) iw_step(&g, &k_none);
    CHECK(g.x == x && g.state == IW_ST_PLAY);
}

/* Goal: score, break, next stage; the last stage leads to lap 2 with less time. */
static void test_goal_and_lap(void) {
    iw_game_t g;
    play_at(&g, iw_stage_count());
    int c, r;
    find_tile(iw_stage_count(), 'G', &c, &r);
    place(&g, c * IW_TILE + IW_TILE / 2, IW_PF_Y + r * IW_TILE + IW_TILE / 2);
    const uint32_t left_s = g.time_left / IW_TICK_HZ;
    iw_step(&g, &k_none);
    CHECK(iw_has_event(&g, IW_EV_GOAL) && g.state == IW_ST_BREAK);
    CHECKF(g.score == 100 + 10 * left_s || g.score == 100 + 10 * (left_s - 1), "score %u", (unsigned)g.score);
    /* The stop's frame (the one the device sends with its full refresh) already shows the next stage's maze. */
    CHECK(iw_has_event(&g, IW_EV_LAP) && g.lap == 2 && g.stage == 1);
    static uint8_t fb[FB_SIZE];
    iw_render(&g, fb);
    for (int rr = 0; rr < IW_ROWS; rr++)
        for (int cc = 0; cc < IW_COLS; cc++) {
            const int x = cc * IW_TILE + IW_TILE / 2, y = IW_PF_Y + rr * IW_TILE + IW_TILE / 2;
            if ((y >= 96 && y < 160) || iw_tile(1, cc, rr) == 'S' || iw_tile(1, cc, rr) == 'G') continue; /* message box, ball, goal */
            CHECKF(fb_get(fb, x, y) == (iw_tile(1, cc, rr) == '#'), "tile %d,%d not the next stage's", cc, rr);
        }
    for (int t = 0; t < IW_TICK_HZ * IW_BREAK_MS / 1000 + 2; t++) iw_step(&g, &k_none);
    CHECK(g.lap == 2 && g.stage == 1 && g.state == IW_ST_READY && g.visible);
    int sc, sr;
    find_tile(1, 'S', &sc, &sr);
    CHECK(iw_ball_px(&g) == sc * IW_TILE + IW_TILE / 2);
    CHECK(g.time_left == (uint32_t)iw_time_limit_s(1, 2) * IW_TICK_HZ);
    CHECK(iw_time_limit_s(1, 2) < iw_time_limit_s(1, 1) && iw_time_limit_s(1, 50) == iw_stage(1)->time_s / 2);
}

/* The timer ticks in its last seconds and running out costs a ball; the last ball ends the game; a tap restarts. */
static void test_time_and_game_over(void) {
    iw_game_t g;
    play_at(&g, 1);
    g.balls = 1;
    int ticks = 0;
    bool up = false;
    while (g.state == IW_ST_PLAY) {
        iw_step(&g, &k_none);
        ticks += iw_has_event(&g, IW_EV_TIME_TICK);
        up |= iw_has_event(&g, IW_EV_TIME_UP);
    }
    CHECKF(ticks == IW_TICK_LAST_S, "ticks %d", ticks);
    CHECK(up && g.state == IW_ST_OVER && g.balls == 0);
    iw_step(&g, &(iw_input_t){.tap = true});
    CHECK(g.state == IW_ST_READY && g.balls == IW_BALLS && g.stage == 1 && g.score == 0);
}

static void test_pause_and_break(void) {
    iw_game_t g;
    play_at(&g, 1);
    iw_step(&g, &(iw_input_t){.pause = true});
    CHECK(g.state == IW_ST_PAUSED && iw_has_event(&g, IW_EV_PAUSE));
    const uint32_t left = g.time_left;
    for (int t = 0; t < 100; t++) iw_step(&g, &(iw_input_t){.tx = 1000});
    CHECK(g.time_left == left && g.vx == 0);
    iw_step(&g, &(iw_input_t){.tap = true});
    CHECK(g.state == IW_ST_PLAY);
    iw_request_break(&g);
    iw_step(&g, &k_none);
    CHECK(g.state == IW_ST_PAUSED);
    /* A request outside play is ignored: it must not pause the next game on its first tick in play. */
    iw_start_at(&g, 1);
    iw_request_break(&g);
    iw_step(&g, &(iw_input_t){.tap = true});
    iw_step(&g, &k_none);
    CHECK(g.state == IW_ST_PLAY);
}

static void test_deterministic(void) {
    iw_game_t a, b;
    play_at(&a, 5);
    play_at(&b, 5);
    srand(7);
    for (int t = 0; t < IW_TICK_HZ * 120; t++) {
        const iw_input_t in = {.tx = (int16_t)(rand() % 2001 - 1000), .ty = (int16_t)(rand() % 2001 - 1000),
                               .tap = rand() % 500 == 0};
        iw_step(&a, &in);
        iw_step(&b, &in);
        CHECKF(iw_hash(&a) == iw_hash(&b), "diverged at %d", t);
    }
}

int main(void) {
    test_stage_table();
    test_rest_is_still();
    test_roll_then_stop();
    test_rest_against_wall();
    test_walls_hold();
    test_speed_cap_and_click();
    test_hole();
    test_hole_edge();
    test_goal_and_lap();
    test_time_and_game_over();
    test_pause_and_break();
    test_deterministic();
    return test_summary("test_iw_core");
}
