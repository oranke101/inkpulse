/* Soak app (plan Phase 0, step A4): a synthetic ball + paddle + bricks animation that loads the display like the game will,
 * so we can measure scan rate and photograph ghosting before writing game code. Not the game — no input, no score.
 *
 * - Ball 12×12 at BALL_SPEED px/s bounces through 4×8 bricks (hit bricks vanish; all gone → refill) and off a 48×6 paddle
 *   that tracks the ball automatically, so the scan band spans bricks to paddle and the paddle rows change constantly.
 * - Two refresh policies, UP toggles (marker bottom-right, below the paddle: one square = default policy, two = game mode):
 *     default — the driver's general-purpose policy (big-change PART, idle wash, FULL every 200 accepts).
 *     game  — esp32s3_display_set_game_mode(true); a break every BREAK_EVERY_MS requests a FULL and freezes the ball until
 *             it is shown (that is the only cleaning; backstop FULL after EPD_GAME_SAFETY_DU accepts).
 * - DOWN freezes / unfreezes the ball for photos (no presents while frozen; the default policy will idle-wash, game mode won't).
 * - Power button: hold 2 s to power off.
 * - Logs a `soak:` line every 10 s next to the driver's `epd:` lines.
 * - Gap test (-DINKPULSE_APP=gaps, SOAK_GAPS): see k_gap_s below — starts in game mode, freezes itself before each cleaning.
 * - Shape test (-DINKPULSE_APP=shapes): same flow, 2-min rounds, each round with the next scan shape in k_shape (number = shape). */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "buzzer.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "ssd1677_display.h"

static const char *TAG = "soak";

#define BALL 12
#define BALL_SPEED 50.0f /* px/s — plan §5 starting point */
#define PAD_W 48
#define PAD_H 6
#define PAD_Y 206 /* bottom strip y 220–237 holds the marker and gap number — the ball never goes below the paddle */
#define PAD_MAX_SPEED 140.0f
#define BORDER 2
#define BR_COLS 8
#define BR_ROWS 4
#define BR_W 46
#define BR_H 10
#define BR_GAP 3
#define BR_X0 ((FB_W - (BR_COLS * BR_W + (BR_COLS - 1) * BR_GAP)) / 2)
#define BR_Y0 24
#define STEP_S 0.005f /* physics substep — 0.25 px at 50 px/s, no tunneling */
#define BREAK_EVERY_MS 20000
#define LOG_EVERY_MS 10000
#define MAX_RECTS 12
#define LABEL_SETTLE_MS 1500 /* let the number's pixels reach full black before calling the user */

/* Gap test (-DINKPULSE_APP=gaps): starts in game mode; after each gap the ball freezes before any cleaning, the gap number
 * appears next to the marker and the device beeps twice; DOWN = photo taken → number cleared, FULL, play resumes. */
#ifndef SOAK_GAPS
#define SOAK_GAPS 0
#endif
/* Shape test (-DINKPULSE_APP=shapes, SOAK_SHAPES — also sets SOAK_GAPS): every gap is SHAPE_GAP_S long and round N runs with
 * scan shape k_shape[N-1] (frames per pulse × pulses), cycling; the gap number on screen is the shape number. */
#ifndef SOAK_SHAPES
#define SOAK_SHAPES 0
#endif
#define SHAPE_GAP_S 120
static const struct { uint8_t frames, budget; } k_shape[] = {{2, 4}, {2, 5}, {2, 6}, {3, 4}};
#define N_SHAPES (sizeof k_shape / sizeof k_shape[0])
static const uint32_t k_gap_s[] = {60, 120, 240, 480}; /* then the last one repeats */
#define N_GAPS (sizeof k_gap_s / sizeof k_gap_s[0])

static uint32_t gap_len_s(unsigned gap) { return SOAK_SHAPES ? SHAPE_GAP_S : k_gap_s[gap < N_GAPS ? gap : N_GAPS - 1]; }

static void apply_shape(unsigned gap) {
    if (!SOAK_SHAPES) { /* soak and gap test run with the game's shape */
        if (gap == 0 && !esp32s3_display_set_scan_shape(GAME_SCAN_FRAMES, GAME_SCAN_PULSES)) ESP_LOGE(TAG, "soak: shape rejected");
        return;
    }
    unsigned i = gap % N_SHAPES;
    if (!esp32s3_display_set_scan_shape(k_shape[i].frames, k_shape[i].budget)) ESP_LOGE(TAG, "soak: shape rejected");
    ESP_LOGI(TAG, "soak: round %u uses shape %u — %u frames × %u pulses", gap + 1, i + 1, (unsigned)k_shape[i].frames,
             (unsigned)k_shape[i].budget);
}

typedef struct { int x, y, w, h; } rect_t;

static float s_bx, s_by, s_vx, s_vy, s_px, s_aim;
static bool s_brick[BR_ROWS][BR_COLS];
static int s_bricks_left;
static int s_draw_bx, s_draw_by, s_draw_px; /* where the ball and paddle are drawn now */
static rect_t s_dirty[MAX_RECTS];
static int s_ndirty;
static bool s_game, s_frozen;
static uint32_t s_breaks, s_paddle_hits, s_brick_hits, s_refills;

static void dirty(int x, int y, int w, int h) {
    if (s_ndirty < MAX_RECTS) {
        s_dirty[s_ndirty++] = (rect_t){x, y, w, h};
        return;
    }
    rect_t *r = &s_dirty[MAX_RECTS - 1]; /* full: merge into the last one */
    int x1 = r->x + r->w > x + w ? r->x + r->w : x + w, y1 = r->y + r->h > y + h ? r->y + r->h : y + h;
    r->x = r->x < x ? r->x : x;
    r->y = r->y < y ? r->y : y;
    r->w = x1 - r->x;
    r->h = y1 - r->y;
}

static void flush(void) {
    if (s_ndirty == 0) return;
    hal_rect_t r[MAX_RECTS];
    for (int i = 0; i < s_ndirty; i++) r[i] = (hal_rect_t){s_dirty[i].x, s_dirty[i].y, s_dirty[i].w, s_dirty[i].h};
    hal_err_t e = hal_display_present(g_fb, r, (size_t)s_ndirty);
    if (e != HAL_OK) ESP_LOGW(TAG, "present failed %d", (int)e);
    s_ndirty = 0;
}

static int brick_x(int c) { return BR_X0 + c * (BR_W + BR_GAP); }
static int brick_y(int r) { return BR_Y0 + r * (BR_H + BR_GAP); }

/* Bottom-right, below the paddle — the ball never gets there, so it can't erase the marker or the gap number. */
#define MARK_Y 225
static void draw_marker(void) {
    fill_rect(FB_W - 30, MARK_Y, 24, 8, false);
    fill_rect(FB_W - 14, MARK_Y, 8, 8, true);
    if (s_game) fill_rect(FB_W - 26, MARK_Y, 8, 8, true);
    dirty(FB_W - 30, MARK_Y, 24, 8);
}

/* Gap number left of the marker: 2× text (14 px tall), right-aligned at LABEL_X1. */
#define LABEL_X1 (FB_W - 36)
#define LABEL_Y 222
#define LABEL_W 60

static void draw_label(unsigned n) { /* n == 0 clears */
    fill_rect(LABEL_X1 - LABEL_W, LABEL_Y, LABEL_W, 14, false);
    if (n > 0) {
        char buf[8];
        snprintf(buf, sizeof buf, "%u", n % 100000u);
        fb_draw_text(g_fb, LABEL_X1 - fb_text_width(buf, 2), LABEL_Y, buf, 2, 1);
    }
    dirty(LABEL_X1 - LABEL_W, LABEL_Y, LABEL_W, 14);
}

static void refill(void) {
    for (int r = 0; r < BR_ROWS; r++)
        for (int c = 0; c < BR_COLS; c++) {
            s_brick[r][c] = true;
            fill_rect(brick_x(c), brick_y(r), BR_W, BR_H, true);
        }
    s_bricks_left = BR_ROWS * BR_COLS;
    dirty(BR_X0, BR_Y0, FB_W - 2 * BR_X0, BR_ROWS * (BR_H + BR_GAP));
}

static void serve(void) {
    s_bx = s_px + PAD_W / 2 - BALL / 2;
    s_by = PAD_Y - BALL - 1;
    float a = ((float)(esp_random() % 61) - 30.0f) * (float)M_PI / 180.0f; /* ±30° from vertical */
    s_vx = BALL_SPEED * sinf(a);
    s_vy = -BALL_SPEED * cosf(a);
}

static bool overlap(float ax, float ay, int aw, int ah, int bx, int by, int bw, int bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

static void step(void) {
    /* paddle: chase the ball centre plus a per-bounce aim offset, speed-limited */
    float target = s_bx + BALL / 2 - PAD_W / 2 + s_aim;
    float d = target - s_px, lim = PAD_MAX_SPEED * STEP_S;
    s_px += d > lim ? lim : d < -lim ? -lim : d;
    if (s_px < BORDER) s_px = BORDER;
    if (s_px > FB_W - BORDER - PAD_W) s_px = FB_W - BORDER - PAD_W;

    s_bx += s_vx * STEP_S;
    s_by += s_vy * STEP_S;
    if (s_bx < BORDER) { s_bx = BORDER; s_vx = fabsf(s_vx); }
    if (s_bx > FB_W - BORDER - BALL) { s_bx = FB_W - BORDER - BALL; s_vx = -fabsf(s_vx); }
    if (s_by < BORDER) { s_by = BORDER; s_vy = fabsf(s_vy); }

    for (int r = 0; r < BR_ROWS; r++)
        for (int c = 0; c < BR_COLS; c++) {
            if (!s_brick[r][c] || !overlap(s_bx, s_by, BALL, BALL, brick_x(c), brick_y(r), BR_W, BR_H)) continue;
            s_brick[r][c] = false;
            s_bricks_left--;
            s_brick_hits++;
            fill_rect(brick_x(c), brick_y(r), BR_W, BR_H, false);
            dirty(brick_x(c), brick_y(r), BR_W, BR_H);
            float ox = fminf(s_bx + BALL - brick_x(c), brick_x(c) + BR_W - s_bx);
            float oy = fminf(s_by + BALL - brick_y(r), brick_y(r) + BR_H - s_by);
            if (ox < oy) s_vx = -s_vx;
            else s_vy = -s_vy;
            buzzer_tone(3500 + 400 * (BR_ROWS - 1 - r), 25, 40);
            if (s_bricks_left == 0) {
                s_refills++;
                refill();
            }
            return; /* one brick per substep */
        }

    if (s_vy > 0 && s_by + BALL >= PAD_Y && s_by + BALL <= PAD_Y + PAD_H &&
        overlap(s_bx, s_by, BALL, BALL, (int)s_px, PAD_Y, PAD_W, PAD_H)) {
        float off = (s_bx + BALL / 2 - (s_px + PAD_W / 2)) / (PAD_W / 2 + BALL / 2);
        off = off > 1 ? 1 : off < -1 ? -1 : off;
        float a = off * 60.0f * (float)M_PI / 180.0f;
        s_vx = BALL_SPEED * sinf(a);
        s_vy = -BALL_SPEED * cosf(a);
        s_by = PAD_Y - BALL;
        s_aim = (float)(esp_random() % 41) - 20.0f; /* vary the next bounce angle */
        s_paddle_hits++;
        buzzer_tone(2600, 20, 40);
    }
    if (s_by > FB_H) serve(); /* missed (shouldn't happen — the paddle is faster than the ball) */
}

/* Move the drawn ball and paddle to the physics positions; record dirty rects. */
static void redraw_moving(void) {
    int bx = (int)lroundf(s_bx), by = (int)lroundf(s_by), px = (int)lroundf(s_px);
    bool ball_moved = bx != s_draw_bx || by != s_draw_by, pad_moved = px != s_draw_px;
    if (!ball_moved && !pad_moved) return;
    if (ball_moved) fill_rect(s_draw_bx, s_draw_by, BALL, BALL, false);
    if (pad_moved) fill_rect(s_draw_px, PAD_Y, PAD_W, PAD_H, false);
    for (int r = 0; r < BR_ROWS; r++) /* restore any brick edge the old ball covered */
        for (int c = 0; c < BR_COLS; c++)
            if (s_brick[r][c] && overlap((float)s_draw_bx, (float)s_draw_by, BALL, BALL, brick_x(c), brick_y(r), BR_W, BR_H))
                fill_rect(brick_x(c), brick_y(r), BR_W, BR_H, true);
    fill_rect(px, PAD_Y, PAD_W, PAD_H, true);
    fill_rect(bx, by, BALL, BALL, true);
    if (ball_moved) {
        int x0 = bx < s_draw_bx ? bx : s_draw_bx, y0 = by < s_draw_by ? by : s_draw_by;
        int x1 = (bx > s_draw_bx ? bx : s_draw_bx) + BALL, y1 = (by > s_draw_by ? by : s_draw_by) + BALL;
        dirty(x0, y0, x1 - x0, y1 - y0);
    }
    if (pad_moved) {
        int x0 = px < s_draw_px ? px : s_draw_px, x1 = (px > s_draw_px ? px : s_draw_px) + PAD_W;
        dirty(x0, PAD_Y, x1 - x0, PAD_H);
    }
    s_draw_bx = bx;
    s_draw_by = by;
    s_draw_px = px;
}

static void do_break(void) {
    int64_t t0 = esp_timer_get_time();
    esp32s3_display_request_clean();
    present_all(); /* same picture — carries the FULL request */
    esp32s3_display_wait_shown();
    s_breaks++;
    ESP_LOGI(TAG, "soak: break %" PRIu32 " — full refresh shown after %lld ms", s_breaks,
             (long long)((esp_timer_get_time() - t0) / 1000));
}

void soak_run(void) {
    memset(g_fb, 0, sizeof g_fb);
    fill_rect(0, 0, FB_W, BORDER, true);
    fill_rect(0, 0, BORDER, FB_H, true);
    fill_rect(FB_W - BORDER, 0, BORDER, FB_H, true);
    s_px = FB_W / 2 - PAD_W / 2;
    refill();
    serve();
    s_draw_bx = (int)lroundf(s_bx);
    s_draw_by = (int)lroundf(s_by);
    s_draw_px = (int)lroundf(s_px);
    fill_rect(s_draw_px, PAD_Y, PAD_W, PAD_H, true);
    fill_rect(s_draw_bx, s_draw_by, BALL, BALL, true);
    s_game = SOAK_GAPS;
    esp32s3_display_set_game_mode(s_game);
    apply_shape(0);
    draw_marker();
    s_ndirty = 0;
    present_all();
    ESP_LOGI(TAG, "soak: start — %s, ball %d px at %.0f px/s, paddle %d×%d at y %d",
             SOAK_GAPS ? "gap test (game mode)" : "policy default", BALL, (double)BALL_SPEED, PAD_W, PAD_H, PAD_Y);

    bool up_was = false, down_was = false;
    int64_t t_start = esp_timer_get_time(), last = t_start, next_log = t_start + LOG_EVERY_MS * 1000LL;
    int64_t next_break = 0;
    unsigned gap = 0;                  /* gap test: index of the gap running now */
    bool waiting = false;              /* gap test: frozen with the number shown, waiting for DOWN */
    int64_t beep1 = 0, beep2 = 0;      /* gap test: pending double beep times (0 = none) */
    int64_t gap_from = t_start;        /* gap test: last full refresh (boot picture counts) */
    int64_t next_gap = SOAK_GAPS ? t_start + (int64_t)gap_len_s(0) * 1000000LL : 0;
    float acc = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(LOOP_MS));
        int64_t now = esp_timer_get_time();

        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        if (up && !up_was && !SOAK_GAPS) {
            s_game = !s_game;
            esp32s3_display_set_game_mode(s_game);
            draw_marker();
            buzzer_tone(s_game ? 4000 : 2000, 60, 50);
            next_break = s_game ? now + BREAK_EVERY_MS * 1000LL : 0;
            ESP_LOGI(TAG, "soak: policy %s at %lld s", s_game ? "game" : "default", (long long)((now - t_start) / 1000000));
        }
        if (down && !down_was && SOAK_GAPS) {
            if (waiting) { /* photo taken: clear the number, clean, resume */
                buzzer_tone(3000, 40, 50);
                draw_label(0);
                flush();
                ESP_LOGI(TAG, "soak: gap %u photo done at %lld s — full refresh, resume", gap + 1,
                         (long long)((now - t_start) / 1000000));
                apply_shape(gap + 1); /* before the FULL: the refresh task applies it once the batch is gone */
                do_break();
                waiting = false;
                s_frozen = false;
                beep1 = beep2 = 0;
                gap++;
                now = esp_timer_get_time();
                gap_from = now;
                next_gap = now + (int64_t)gap_len_s(gap) * 1000000LL;
                last = now; /* the ball stood still */
            }
        } else if (down && !down_was) {
            s_frozen = !s_frozen;
            buzzer_tone(3000, 40, 50);
            ESP_LOGI(TAG, "soak: %s at %lld s", s_frozen ? "frozen" : "running", (long long)((now - t_start) / 1000000));
        }
        up_was = up;
        down_was = down;
        power_button_poll();

        float dt = (float)(now - last) / 1e6f;
        last = now;
        if (!s_frozen) {
            acc += dt > 0.1f ? 0.1f : dt; /* after a break or stall, don't jump */
            while (acc >= STEP_S) {
                step();
                acc -= STEP_S;
            }
            redraw_moving();
        }
        flush();

        if (SOAK_GAPS && !s_frozen && now >= next_gap) { /* end of a gap: freeze BEFORE any cleaning */
            s_frozen = true;
            waiting = true;
            draw_label(SOAK_SHAPES ? gap % N_SHAPES + 1 : gap + 1);
            flush();
            beep1 = now + LABEL_SETTLE_MS * 1000LL;
            beep2 = beep1 + 250000LL;
            ESP_LOGI(TAG, "soak: gap %u — %lld s since the last full refresh — frozen, number shown, waiting for photo",
                     gap + 1, (long long)((now - gap_from) / 1000000));
        }
        if (beep1 && now >= beep1) { buzzer_tone(3500, 90, 50); beep1 = 0; }
        if (beep2 && now >= beep2) { buzzer_tone(3500, 90, 50); beep2 = 0; }
        if (!SOAK_GAPS && s_game && !s_frozen && now >= next_break) {
            do_break();
            last = esp_timer_get_time(); /* the ball stood still during the break */
            next_break = last + BREAK_EVERY_MS * 1000LL;
        }
        if (now >= next_log) {
            next_log = now + LOG_EVERY_MS * 1000LL;
            ESP_LOGI(TAG, "soak: t=%lld s policy=%s%s breaks=%" PRIu32 " paddle_hits=%" PRIu32 " brick_hits=%" PRIu32
                          " refills=%" PRIu32 " bricks_left=%d",
                     (long long)((now - t_start) / 1000000), s_game ? "game" : "default", s_frozen ? " (frozen)" : "",
                     s_breaks, s_paddle_hits, s_brick_hits, s_refills, s_bricks_left);
        }
    }
}
