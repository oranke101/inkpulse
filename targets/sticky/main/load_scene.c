/* Synthetic STARFALL-like display load (see load_scene.h). Pure C, integer only. */
#include "load_scene.h"

#include <stdio.h>
#include <string.h>

/* Matrix: line count, then rings, then trail erase (scene 5 is the "erase off" twin of scene 7), then a worst case.
 * Rings: radius 4 -> 16 by 3 px every 150 ms, held 300 ms (0.9 s per ring). Scenes 5 and 7 share a seed (erase draws no
 * random numbers), so they show the same lines and rings and differ only in the erasing. */
#define RING_STD 4, 16, 3, 150, 300
const load_scene_params_t load_scene_matrix[] = {
    {4, 20, 0, RING_STD, 0, 101},  {8, 20, 0, RING_STD, 0, 102},  {12, 20, 0, RING_STD, 0, 103},
    {8, 20, 2, RING_STD, 0, 104},  {8, 20, 4, RING_STD, 0, 105},  {8, 20, 6, RING_STD, 0, 106},
    {8, 20, 4, RING_STD, 60, 105}, {12, 20, 6, RING_STD, 60, 108},
};
const int load_scene_matrix_n = (int)(sizeof load_scene_matrix / sizeof load_scene_matrix[0]);

static uint32_t rnd(load_scene_t *s) { /* xorshift32 */
    uint32_t x = s->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return s->rng = x;
}
static int rnd_range(load_scene_t *s, int lo, int hi) { return lo + (int)(rnd(s) % (uint32_t)(hi - lo + 1)); } /* [lo, hi] */

static uint32_t isqrt(uint32_t v) {
    uint32_t r = 0;
    while ((r + 1) * (r + 1) <= v) r++;
    return r;
}

static int rdiv(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); } /* b > 0, rounds half away */
static int iabs(int v) { return v < 0 ? -v : v; }

static void px(uint8_t *fb, int x, int y) { fb_fill_rect(fb, x, y, 1, 1, 1); }

/* Path points k = 0..N (N = longer axis) from distance a to distance b px along the line (a <= b <= len). */
static void draw_span(uint8_t *fb, const load_scene_line_t *l, int a, int b) {
    int dx = l->x1 - l->x0, dy = l->y1 - l->y0, n = iabs(dx) > iabs(dy) ? iabs(dx) : iabs(dy);
    if (n == 0 || l->len == 0 || b <= a) return;
    int k0 = a * n / l->len, k1 = b * n / l->len;
    for (int k = k0; k <= k1; k++) px(fb, l->x0 + rdiv(dx * k, n), l->y0 + rdiv(dy * k, n));
}

static void draw_circle(uint8_t *fb, int cx, int cy, int r) { /* midpoint circle, 1-px outline */
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        px(fb, cx + x, cy + y), px(fb, cx - x, cy + y), px(fb, cx + x, cy - y), px(fb, cx - x, cy - y);
        px(fb, cx + y, cy + x), px(fb, cx - y, cy + x), px(fb, cx + y, cy - x), px(fb, cx - y, cy - x);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

static uint32_t ring_steps(const load_scene_params_t *p) {
    return p->ring_step && p->ring_rmax > p->ring_r0 ? (uint32_t)(p->ring_rmax - p->ring_r0) / p->ring_step : 0;
}
static uint32_t ring_life(const load_scene_params_t *p) { return ring_steps(p) * p->ring_step_ms + p->ring_hold_ms; }

static void ring_place(load_scene_t *s, int i) {
    s->ring_x[i] = (int16_t)rnd_range(s, 20, FB_W - 21);
    s->ring_y[i] = (int16_t)rnd_range(s, 20, FB_H * 3 / 4);
}

static int free_line(load_scene_t *s) {
    int oldest = -1;
    for (int i = 0; i < LOAD_SCENE_MAX_TRAILS; i++) {
        if (s->ln[i].state == 0) return i;
        if (s->ln[i].state == 2 && (oldest < 0 || s->ln[i].dead_ms < s->ln[oldest].dead_ms)) oldest = i;
    }
    if (oldest >= 0) s->dropped++; /* no slot: the oldest erasing trail vanishes at once */
    return oldest;
}

static void launch(load_scene_t *s, int slot, uint32_t born) {
    int i = free_line(s);
    if (i < 0) return; /* only when every slot is growing — cannot happen with LOAD_SCENE_MAX_LINES < MAX_TRAILS */
    load_scene_line_t *l = &s->ln[i];
    l->x0 = (int16_t)rnd_range(s, 8, FB_W - 9);
    l->y0 = LOAD_SCENE_TOP_Y;
    l->x1 = (int16_t)rnd_range(s, 8, FB_W - 9);
    l->y1 = LOAD_SCENE_BOTTOM_Y;
    int dx = l->x1 - l->x0, dy = l->y1 - l->y0;
    l->len = (uint16_t)isqrt((uint32_t)(dx * dx + dy * dy));
    int hit = rnd(s) % 4 != 0;
    l->stop = hit ? (uint16_t)(l->len * rnd_range(s, 25, 90) / 100) : l->len;
    if (l->stop == 0) l->stop = 1;
    l->born_ms = born;
    l->dead_ms = born + ((uint32_t)l->stop * 1000u + s->p.line_speed - 1) / s->p.line_speed;
    l->state = 1;
    s->slot_line[slot] = (int8_t)i;
    s->launched++;
    if (hit) s->hits++;
    else s->landed++;
}

static void tick(load_scene_t *s, uint32_t t);

void load_scene_init(load_scene_t *s, const load_scene_params_t *p) {
    memset(s, 0, sizeof *s);
    s->p = *p;
    if (s->p.lines > LOAD_SCENE_MAX_LINES) s->p.lines = LOAD_SCENE_MAX_LINES;
    if (s->p.rings > LOAD_SCENE_MAX_RINGS) s->p.rings = LOAD_SCENE_MAX_RINGS;
    if (s->p.line_speed == 0) s->p.line_speed = 1;
    s->rng = p->seed ? p->seed : 0x9E3779B9u;
    for (int i = 0; i < LOAD_SCENE_MAX_LINES; i++) {
        s->slot_line[i] = -1;
        s->slot_next_ms[i] = s->p.lines ? (uint32_t)i * 1500u / s->p.lines : 0;
    }
    uint32_t life = ring_life(&s->p);
    for (int i = 0; i < s->p.rings; i++) {
        ring_place(s, i);
        s->ring_born[i] = life * (uint32_t)i / s->p.rings;
    }
    tick(s, 0);
}

static void tick(load_scene_t *s, uint32_t t) {
    for (int i = 0; i < LOAD_SCENE_MAX_TRAILS; i++) { /* deaths first: a launcher relaunches in the same tick */
        load_scene_line_t *l = &s->ln[i];
        if (l->state == 1 && t >= l->dead_ms) {
            for (int k = 0; k < s->p.lines; k++)
                if (s->slot_line[k] == i) {
                    s->slot_line[k] = -1;
                    s->slot_next_ms[k] = l->dead_ms;
                }
            if (s->p.erase_speed) {
                l->state = 2;
            } else {
                draw_span(s->bg, l, 0, l->stop);
                l->state = 0;
            }
        } else if (l->state == 2 && (t - l->dead_ms) * s->p.erase_speed / 1000u >= l->stop) {
            l->state = 0;
        }
    }
    for (int k = 0; k < s->p.lines; k++)
        if (s->slot_line[k] < 0 && t >= s->slot_next_ms[k]) launch(s, k, s->slot_next_ms[k]);
    uint32_t life = ring_life(&s->p);
    for (int i = 0; i < s->p.rings; i++)
        if (life && t >= s->ring_born[i] + life) {
            s->ring_born[i] += life;
            ring_place(s, i);
            s->rings_shown++;
        }
}

void load_scene_render(load_scene_t *s, uint8_t *fb, uint32_t t_ms) {
    uint32_t target = t_ms / LOAD_SCENE_TICK_MS * LOAD_SCENE_TICK_MS;
    while (s->now_ms < target) {
        s->now_ms += LOAD_SCENE_TICK_MS;
        tick(s, s->now_ms);
    }
    if (fb == NULL) return;
    uint32_t t = s->now_ms;
    memcpy(fb, s->bg, FB_SIZE);
    for (int i = 0; i < LOAD_SCENE_MAX_TRAILS; i++) {
        const load_scene_line_t *l = &s->ln[i];
        if (l->state == 1) {
            uint32_t head = (t - l->born_ms) * s->p.line_speed / 1000u;
            draw_span(fb, l, 0, (int)(head < l->stop ? head : l->stop));
        } else if (l->state == 2) {
            uint32_t tail = (t - l->dead_ms) * s->p.erase_speed / 1000u;
            draw_span(fb, l, (int)tail, l->stop);
        }
    }
    uint32_t steps = ring_steps(&s->p);
    for (int i = 0; i < s->p.rings; i++) {
        if (t < s->ring_born[i]) continue;
        uint32_t k = s->p.ring_step_ms ? (t - s->ring_born[i]) / s->p.ring_step_ms : steps;
        if (k > steps) k = steps;
        draw_circle(fb, s->ring_x[i], s->ring_y[i], s->p.ring_r0 + (int)k * s->p.ring_step);
    }
}

void load_scene_draw_label(uint8_t *fb, int n) {
    char buf[8];
    snprintf(buf, sizeof buf, "S%d", n % 1000);
    fb_draw_text(fb, 2, 2, buf, 1, 1);
}

int load_scene_describe(const load_scene_params_t *p, char *buf, size_t n) {
    return snprintf(buf, n, "L%u v%u R%u r%u-%u/%u/%u+%u erase%u", (unsigned)p->lines, (unsigned)p->line_speed,
                    (unsigned)p->rings, (unsigned)p->ring_r0, (unsigned)p->ring_rmax, (unsigned)p->ring_step,
                    (unsigned)p->ring_step_ms, (unsigned)p->ring_hold_ms, (unsigned)p->erase_speed);
}
