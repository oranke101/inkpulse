/* sf_render.c — draws a STARFALL frame from the game state (whole frame each time; the app diffs it). */
#include <stdio.h>

#include "fb.h"
#include "starfall.h"

#define STARS 48

/* Fixed star field: single pixels, ~0.05 % ink, above the domes and below the HUD (D20: sparse static art is free). */
static void stars(uint8_t *fb) {
    uint32_t s = 0x5EEDu;
    for (int i = 0; i < STARS; i++) {
        s ^= s << 13, s ^= s >> 17, s ^= s << 5;
        int x = (int)(s % FB_W), y = SF_HUD_H + 6 + (int)((s >> 12) % 170u);
        fb_fill_rect(fb, x, y, 1, 1, 1);
        if ((s >> 24) % 8 == 0) /* a few brighter ones: a small plus */
            fb_fill_rect(fb, x - 1, y, 3, 1, 1), fb_fill_rect(fb, x, y - 1, 1, 3, 1);
    }
}

static void rubble(uint8_t *fb, int x) {
    fb_fill_rect(fb, x - 10, SF_GROUND_Y - 3, 5, 3, 1);
    fb_fill_rect(fb, x - 3, SF_GROUND_Y - 5, 4, 5, 1);
    fb_fill_rect(fb, x + 3, SF_GROUND_Y - 2, 7, 2, 1);
}

static void dome(uint8_t *fb, int x) {
    fb_circle(fb, x, SF_GROUND_Y, SF_DOME_R, 2, 1);           /* lower half sinks into the ground */
    fb_fill_rect(fb, x - 6, SF_GROUND_Y - 8, 12, 1, 1);         /* a ring of windows */
    fb_fill_rect(fb, x - 2, SF_GROUND_Y - 5, 4, 5, 1);          /* door */
}

static void tower(uint8_t *fb, const sf_game_t *g, int i) {
    int x = sf_tower_x(i);
    if (g->tower_up[i]) {
        fb_fill_rect(fb, x - 7, SF_GROUND_Y - 6, 14, 6, 1);
        fb_fill_rect(fb, x - 4, SF_GROUND_Y - 11, 8, 5, 1);
        fb_fill_rect(fb, x - 1, SF_TOWER_TOP_Y - 4, 2, 9, 1); /* barrel */
    } else {
        rubble(fb, x);
    }
    /* Shells left: white pips in the ground under the tower, up to two rows of 10. */
    for (int k = 0; k < g->shells[i]; k++)
        fb_fill_rect(fb, x - 14 + (k % 10) * 3, SF_GROUND_Y + 2 + (k / 10) * 3, 2, 2, 0);
}

static void drifter(uint8_t *fb, const sf_drifter_t *d) {
    int x = d->x / SF_FX, y = d->y;
    fb_fill_rect(fb, x + 5, y, 6, 2, 1);
    fb_fill_rect(fb, x + 2, y + 2, 12, 3, 1);
    fb_fill_rect(fb, x, y + 3, 16, 1, 1);
    fb_fill_rect(fb, x + 4, y + 3, 2, 1, 0); /* port lights */
    fb_fill_rect(fb, x + 10, y + 3, 2, 1, 0);
    fb_fill_rect(fb, x + 3, y + 5, 2, 2, 1);
    fb_fill_rect(fb, x + 11, y + 5, 2, 2, 1);
}

static void center_text(uint8_t *fb, int y, const char *s, int scale) {
    fb_draw_text(fb, (FB_W - fb_text_width(s, scale)) / 2, y, s, scale, 1);
}

#define BOX_Y 92
#define BOX_H 56

static void box(uint8_t *fb) {
    fb_fill_rect(fb, 70, BOX_Y, FB_W - 140, BOX_H, 0);
    fb_frame_rect(fb, 70, BOX_Y, FB_W - 140, BOX_H, 2, 1);
}

void sf_render(const sf_game_t *g, uint8_t *fb) {
    char buf[32];
    fb_clear(fb);
    stars(fb);
    fb_fill_rect(fb, 0, SF_GROUND_Y, FB_W, FB_H - SF_GROUND_Y, 1);
    for (int i = 0; i < SF_DOMES; i++)
        g->dome_up[i] ? dome(fb, sf_dome_x(i)) : rubble(fb, sf_dome_x(i));
    for (int i = 0; i < SF_TOWERS; i++)
        tower(fb, g, i);

    for (int i = 0; i < SF_METEOR_MAX; i++) {
        const sf_meteor_t *m = &g->meteors[i];
        if (!m->state)
            continue;
        int head = m->pos / SF_FX;
        if (head > m->n)
            head = m->n;
        fb_line_part(fb, m->x0, m->y0, m->x1, m->y1, m->tail, head, 1);
        if (m->state == 1) {
            int x, y;
            sf_meteor_head(m, &x, &y);
            fb_fill_rect(fb, x - 1, y - 1, 3, 3, 1);
        }
    }
    for (int i = 0; i < SF_SHELL_MAX; i++) {
        const sf_shell_t *s = &g->shellv[i];
        if (!s->state)
            continue;
        int head = s->pos / SF_FX;
        for (int k = s->tail + (3 - s->tail % 3) % 3; g->tune.shell_trail && k <= head && k <= s->n; k += 3) {
            int x, y;
            fb_line_point(s->x0, s->y0, s->x1, s->y1, k, &x, &y);
            fb_fill_rect(fb, x, y, 1, 1, 1);
        }
        if (s->state == 1) {
            int x, y;
            sf_shell_head(s, &x, &y);
            fb_fill_rect(fb, x - 1, y - 1, 2, 2, 1);
            /* Crosshair on the aim point until the shell bursts. */
            fb_line(fb, s->x1 - 3, s->y1 - 3, s->x1 - 1, s->y1 - 1, 1);
            fb_line(fb, s->x1 + 1, s->y1 + 1, s->x1 + 3, s->y1 + 3, 1);
            fb_line(fb, s->x1 - 3, s->y1 + 3, s->x1 - 1, s->y1 + 1, 1);
            fb_line(fb, s->x1 + 1, s->y1 - 1, s->x1 + 3, s->y1 - 3, 1);
        }
    }
    if (g->drifter.active)
        drifter(fb, &g->drifter);
    for (int i = 0; i < SF_BURST_MAX; i++) {
        int r = sf_burst_radius(&g->bursts[i]);
        if (r)
            fb_circle(fb, g->bursts[i].x, g->bursts[i].y, r, SF_RING_T, 1);
    }

    /* HUD: score left, wave right (white band so trails never cross it). */
    fb_fill_rect(fb, 0, 0, FB_W, SF_HUD_H, 0);
    snprintf(buf, sizeof buf, "%lu", (unsigned long)g->score);
    fb_draw_text(fb, 3, 2, buf, 1, 1);
    snprintf(buf, sizeof buf, "WAVE %u", (unsigned)g->wave);
    fb_draw_text(fb, FB_W - 3 - fb_text_width(buf, 1), 2, buf, 1, 1);

    switch (g->state) {
    case SF_ST_READY:
        box(fb);
        snprintf(buf, sizeof buf, "WAVE %u", (unsigned)g->wave);
        center_text(fb, BOX_Y + 17, buf, 3);
        break;
    case SF_ST_BONUS: {
        box(fb);
        snprintf(buf, sizeof buf, "WAVE %u CLEAR", (unsigned)g->wave);
        center_text(fb, BOX_Y + 8, buf, 2);
        /* Counted domes as small dome icons, shells as a number. */
        for (int i = 0; i < g->bonus_domes; i++)
            fb_circle(fb, FB_W / 2 - 60 + i * 24, BOX_Y + 40, 7, 2, 1), fb_fill_rect(fb, FB_W / 2 - 68 + i * 24, BOX_Y + 40, 17, 2, 1);
        if (g->bonus_shells) {
            snprintf(buf, sizeof buf, "%u", (unsigned)g->bonus_shells);
            fb_draw_text(fb, FB_W / 2 + 84, BOX_Y + 34, buf, 1, 1);
        }
        break;
    }
    case SF_ST_PAUSED:
        box(fb);
        center_text(fb, BOX_Y + 17, "PAUSED", 3);
        break;
    case SF_ST_OVER:
        box(fb);
        center_text(fb, BOX_Y + 17, "GAME OVER", 3);
        break;
    case SF_ST_PLAY:
        break;
    }
}
