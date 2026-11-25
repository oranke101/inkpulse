/* iw_render.c — INKWELL frame from the state. Everything but the ball and the HUD's timer is static during play. */
#include "inkwell.h"

#include <stdio.h>

#include "fb.h"

#define MSG_Y 100 /* centre message box: over the maze, below the HUD */

static void draw_goal(uint8_t *fb, int x, int y) { /* a 16 px checked square in its tile */
    const int x0 = x + 2, y0 = y + 2;
    fb_frame_rect(fb, x0, y0, 16, 16, 1, 1);
    for (int cy = 0; cy < 4; cy++)
        for (int cx = 0; cx < 4; cx++)
            if ((cx + cy) % 2 == 0) fb_fill_rect(fb, x0 + cx * 4, y0 + cy * 4, 4, 4, 1);
}

static void draw_hole(uint8_t *fb, int cx, int cy) { /* a well: black disc with a thin white ring inside */
    fb_circle(fb, cx, cy, IW_HOLE_R, IW_HOLE_R + 1, 1);
    fb_circle(fb, cx, cy, 5, 1, 0);
}

static void message(uint8_t *fb, const char *line1, const char *line2) {
    const int w1 = fb_text_width(line1, 3), w2 = line2 ? fb_text_width(line2, 2) : 0;
    const int w = (w1 > w2 ? w1 : w2) + 24, h = line2 ? 21 + 14 + 6 + 16 : 21 + 16;
    const int x = (FB_W - w) / 2;
    fb_fill_rect(fb, x, MSG_Y, w, h, 0);
    fb_frame_rect(fb, x, MSG_Y, w, h, 2, 1);
    fb_draw_text(fb, (FB_W - w1) / 2, MSG_Y + 8, line1, 3, 1);
    if (line2) fb_draw_text(fb, (FB_W - w2) / 2, MSG_Y + 8 + 21 + 6, line2, 2, 1);
}

void iw_render(const iw_game_t *g, uint8_t *fb) {
    fb_clear(fb);
    char t[32];

    /* HUD: stage (lap-stage from lap 2), timer, score, balls left. */
    if (g->lap > 1) snprintf(t, sizeof t, "%u-%02u", (unsigned)g->lap, (unsigned)g->stage);
    else snprintf(t, sizeof t, "ST %u", (unsigned)g->stage);
    fb_draw_text(fb, 4, 3, t, 2, 1);
    snprintf(t, sizeof t, "TIME %u", (unsigned)((g->time_left + IW_TICK_HZ - 1) / IW_TICK_HZ));
    fb_draw_text(fb, 104, 3, t, 2, 1);
    snprintf(t, sizeof t, "%u", (unsigned)g->score);
    fb_draw_text(fb, 236, 3, t, 2, 1);
    for (int i = 0; i < g->balls && i < IW_BALLS; i++) fb_circle(fb, 392 - i * 12, 10, 4, 5, 1);

    /* Maze. */
    for (int r = 0; r < IW_ROWS; r++)
        for (int c = 0; c < IW_COLS; c++) {
            const int x = c * IW_TILE, y = IW_PF_Y + r * IW_TILE;
            switch (iw_tile(g->stage, c, r)) {
            case '#': fb_fill_rect(fb, x, y, IW_TILE, IW_TILE, 1); break;
            case 'O': draw_hole(fb, x + IW_TILE / 2, y + IW_TILE / 2); break;
            case 'G': draw_goal(fb, x, y); break;
            default: break;
            }
        }

    if (g->visible) fb_circle(fb, iw_ball_px(g), iw_ball_py(g), IW_BALL_R, IW_BALL_R + 1, 1);

    switch (g->state) {
    case IW_ST_READY:
        snprintf(t, sizeof t, "STAGE %u", (unsigned)g->stage);
        message(fb, t, NULL);
        break;
    case IW_ST_PAUSED: message(fb, "PAUSED", NULL); break;
    case IW_ST_OVER:
        snprintf(t, sizeof t, "SCORE %u", (unsigned)g->score);
        message(fb, "GAME OVER", t);
        break;
    case IW_ST_BREAK:
        if (g->next_stage) {
            snprintf(t, sizeof t, "NEXT: STAGE %u", (unsigned)g->stage);
            message(fb, "CLEAR", t);
        } else {
            message(fb, g->visible ? "TIME UP" : "INK WELL", NULL);
        }
        break;
    default: break;
    }
}
