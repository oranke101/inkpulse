/* game_render.c — draws a INKPULSE frame from the game state (see game_render() in game.h). */
#include "game.h"

#include "bg.h"

#include <stdio.h>

static void draw_ball(uint8_t *fb, int x, int y) {
    const int s = GAME_BALL_SIZE;
    fb_fill_rect(fb, x + 2, y, s - 4, s, 1);
    fb_fill_rect(fb, x, y + 2, s, s - 4, 1);
    fb_fill_rect(fb, x + 1, y + 1, s - 2, s - 2, 1);
}

/* Brick looks (37 x 12): one hit = hollow; two = solid; three = solid with a white ring inside; item brick = hollow
 * with a filled block in the middle; unbreakable = thin frame around diagonal hatching. */
static void draw_brick(uint8_t *fb, int x, int y, int hp, bool item) {
    const int w = GAME_BRICK_W, h = GAME_BRICK_H;
    if (hp == GAME_BRICK_SOLID) {
        fb_frame_rect(fb, x, y, w, h, 2, 1);
        for (int r = 3; r < h - 3; r++) /* hatching: ink where ((c + r) & 3) < 2, drawn as runs of up to 2 px */
            for (int c = 3; c < w - 3;) {
                int ph = (c + r) & 3;
                if (ph >= 2) {
                    c += 4 - ph;
                    continue;
                }
                int len = 2 - ph < w - 3 - c ? 2 - ph : w - 3 - c;
                fb_fill_rect(fb, x + c, y + r, len, 1, 1);
                c += len;
            }
    } else if (hp >= 3) {
        fb_fill_rect(fb, x, y, w, h, 1);
        fb_frame_rect(fb, x + 2, y + 2, w - 4, h - 4, 1, 0);
    } else if (hp == 2) {
        fb_fill_rect(fb, x, y, w, h, 1);
    } else {
        fb_frame_rect(fb, x, y, w, h, 3, 1);
        if (item)
            fb_fill_rect(fb, x + w / 2 - 7, y + 4, 15, h - 8, 1);
    }
}

/* Item icons, 16 x 10, '#' = ink. Weight in blocks and vertical strokes: a
 * falling icon's horizontal edges get few pulses on the panel. */
#define ICON_W 16
#define ICON_H 10
static const char *const k_icons[GAME_ITEM_COUNT][ICON_H] = {
    {/* SPLIT: three balls side by side */
     "................", "................", ".##....##....##.", "####..####..####",
     "####..####..####", "####..####..####", "####..####..####", ".##....##....##.",
     "................", "................"},
    {/* WIDE: long bar between end stops */
     "##............##", "##............##", "##............##", "################",
     "################", "################", "################", "##............##",
     "##............##", "##............##"},
    {/* NARROW: short bar squeezed by inward wedges */
     "#..............#", "##............##", "###..........###", "####..####..####",
     "#####.####.#####", "#####.####.#####", "####..####..####", "###..........###",
     "##............##", "#..............#"},
    {/* SHOOT: twin arrows pointing up */
     "...##......##...", "..####....####..", ".######..######.", "...##......##...",
     "...##......##...", "...##......##...", "...##......##...", "...##......##...",
     "...##......##...", "...##......##..."},
};

static void draw_icon(uint8_t *fb, int x, int y, int type) {
    for (int r = 0; r < ICON_H; r++)
        for (int c = 0; c < ICON_W;) {
            if (k_icons[type][r][c] != '#') {
                c++;
                continue;
            }
            int c0 = c;
            while (c < ICON_W && k_icons[type][r][c] == '#')
                c++;
            fb_fill_rect(fb, x + c0, y + r, c - c0, 1, 1);
        }
}

/* Octagonal frame (2 px strokes, chamfered corners) with the icon inside; the
 * inside is cleared so an item passing over a brick stays readable. */
static void draw_item(uint8_t *fb, int x, int y, int type) {
    const int w = GAME_ITEM_W, h = GAME_ITEM_H;
    for (int r = 0; r < h; r++) {
        int from_edge = r < h - 1 - r ? r : h - 1 - r;
        int d = from_edge < 4 ? 4 - from_edge : 0; /* outer chamfer inset */
        fb_fill_rect(fb, x + d, y + r, w - 2 * d, 1, 1);
        if (from_edge >= 2) { /* hollow inside: inner octagon, 2 px in */
            int di = from_edge - 2 < 3 ? 3 - (from_edge - 2) : 0;
            fb_fill_rect(fb, x + 2 + di, y + r, w - 4 - 2 * di, 1, 0);
        }
    }
    draw_icon(fb, x + (w - ICON_W) / 2, y + (h - ICON_H) / 2, type);
}

static void draw_message(uint8_t *fb, const char *msg) {
    const int scale = 3, pad = 6;
    int tw = fb_text_width(msg, scale);
    int th = FB_GLYPH_H * scale;
    int bw = tw + 2 * pad + 6, bh = th + 2 * pad + 6;
    int bx = (FB_W - bw) / 2, by = GAME_MSG_Y;
    fb_fill_rect(fb, bx - GAME_BG_HALO, by - GAME_BG_HALO, bw + 2 * GAME_BG_HALO, bh + 2 * GAME_BG_HALO, 0);
    fb_frame_rect(fb, bx, by, bw, bh, 3, 1);
    fb_draw_text(fb, bx + 3 + pad, by + 3 + pad, msg, scale, 1);
}

/* White hole in the background for an object at x, y of size w x h, with its margin. */
static void punch(uint8_t *fb, int x, int y, int w, int h) {
    fb_fill_rect(fb, x - GAME_BG_HALO, y - GAME_BG_HALO, w + 2 * GAME_BG_HALO, h + 2 * GAME_BG_HALO, 0);
}

/* The stage's background pattern with a hole for everything that is drawn afterwards. All holes are cut before any
 * object is drawn, so one object's margin never bites into its neighbour. */
static void draw_background(const game_t *g, uint8_t *fb) {
    int pattern = game_stage(g->level)->pattern;
    if (pattern == BG_NONE)
        return;
    bg_fill(fb, pattern, GAME_BG_Y0, GAME_BG_Y1);
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++)
            if (g->brick_hp[r][c])
                punch(fb, game_brick_x(c), game_brick_y(r), GAME_BRICK_W, GAME_BRICK_H);
    for (int i = 0; i < GAME_ITEM_MAX; i++)
        if (g->items[i].active)
            punch(fb, g->items[i].x / GAME_FX, g->items[i].y / GAME_FX, GAME_ITEM_W, GAME_ITEM_H);
    for (int i = 0; i < GAME_SHOT_MAX; i++)
        if (g->shots[i].active)
            punch(fb, g->shots[i].x / GAME_FX, g->shots[i].y / GAME_FX, GAME_SHOT_W, GAME_SHOT_H);
    if (g->state != GAME_ST_OVER)
        for (int i = 0; i < GAME_BALL_MAX; i++)
            if (g->balls[i].active)
                punch(fb, g->balls[i].x / GAME_FX, g->balls[i].y / GAME_FX, GAME_BALL_SIZE, GAME_BALL_SIZE);
}

void game_render(const game_t *g, uint8_t *fb) {
    char buf[16];
    fb_clear(fb);
    draw_background(g, fb);

    /* HUD: score left, effects, level centre, lives right (2x text, 14 px tall).
     * Effect icons change only when an effect starts or ends (no countdown). */
    snprintf(buf, sizeof buf, "%05u", (unsigned)(g->score % 100000u));
    fb_draw_text(fb, 6, 2, buf, 2, 1);
    int ex = 80;
    if (g->size_item != GAME_ITEM_COUNT) {
        draw_icon(fb, ex, 5, g->size_item);
        ex += ICON_W + 8;
    }
    if (game_shooter_active(g))
        draw_icon(fb, ex, 5, GAME_ITEM_SHOOT);
    if (g->lap == 0)
        snprintf(buf, sizeof buf, "LV %u", (unsigned)g->level);
    else /* from the second lap on: lap-stage, e.g. 2-07 */
        snprintf(buf, sizeof buf, "%u-%02u", (unsigned)g->lap + 1u, (unsigned)g->level);
    fb_draw_text(fb, (FB_W - fb_text_width(buf, 2)) / 2, 2, buf, 2, 1);
    for (int i = 0; i < g->lives && i < 8; i++)
        fb_fill_rect(fb, FB_W - 6 - 10 - i * 14, 4, 10, 10, 1);

    /* Walls. */
    fb_fill_rect(fb, 0, GAME_HUD_H, FB_W, GAME_WALL, 1);
    fb_fill_rect(fb, 0, GAME_HUD_H, GAME_WALL, FB_H - GAME_HUD_H, 1);
    fb_fill_rect(fb, FB_W - GAME_WALL, GAME_HUD_H, GAME_WALL, FB_H - GAME_HUD_H, 1);

    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++)
            if (g->brick_hp[r][c])
                draw_brick(fb, game_brick_x(c), game_brick_y(r), g->brick_hp[r][c], (g->brick_item[r] >> c) & 1u);

    for (int i = 0; i < GAME_ITEM_MAX; i++)
        if (g->items[i].active)
            draw_item(fb, g->items[i].x / GAME_FX, g->items[i].y / GAME_FX, g->items[i].type);

    for (int i = 0; i < GAME_SHOT_MAX; i++)
        if (g->shots[i].active)
            fb_fill_rect(fb, g->shots[i].x / GAME_FX, g->shots[i].y / GAME_FX, GAME_SHOT_W,
                         GAME_SHOT_H, 1);

    /* Paddle with clipped corners. */
    int px = g->paddle_x / GAME_FX, pw = g->paddle_w;
    fb_fill_rect(fb, px + 2, GAME_PADDLE_Y, pw - 4, GAME_PADDLE_H, 1);
    fb_fill_rect(fb, px, GAME_PADDLE_Y + 2, pw, GAME_PADDLE_H - 4, 1);

    if (g->state != GAME_ST_OVER)
        for (int i = 0; i < GAME_BALL_MAX; i++)
            if (g->balls[i].active)
                draw_ball(fb, g->balls[i].x / GAME_FX, g->balls[i].y / GAME_FX);

    if (g->state == GAME_ST_PAUSED)
        draw_message(fb, "PAUSE");
    else if (g->msg[0])
        draw_message(fb, g->msg);
}

