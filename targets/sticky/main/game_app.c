/* The game on the device (plan Phase 2): src/game (BREAKER core, working title) wired to the Sticky.
 *
 * - Display: the core renders whole frames; only the changed rectangles are presented (fb_dirty_rects). Refresh policy in
 *   game mode, scan shape 2 × 6 (common.h GAME_SCAN_*).
 * - Cleaning (plan §10, 2026-11-21 gap test: 8 min without a FULL showed no ghosting): one factory FULL when the game
 *   enters a natural stop (ball lost, level clear, pause, game over) — never during play. Before the driver's 10-min
 *   backstop could fire mid-play, the game is asked for a break at CLEAN_PRE_BACKSTOP_MS, and a stop that lasts that
 *   long is cleaned again while still stopped (clean_rule.h). The core's own 20 s auto break is off on the device
 *   (tune.auto_break_s = 0).
 * - After a FULL the driver's first update is a slow factory refresh (~0.5 s, measured). The "TAP TO …" hint appears once the
 *   FULL is done (HINT_DELAY_MS), so that slow refresh happens while the game waits, not when the ball launches.
 * - Input: touch drag = paddle x; a tap launches / resumes / restarts, and fires while the shooter item is active; UP = the
 *   same as a tap; DOWN = pause; hold power 2 s = off.
 * - Sound: core events → buzzer blips; jingles for ball lost, level clear, game over (blips don't cut a jingle).
 * - Start menu (-DBREAKER_APP=game; user, 2026-11-21: one firmware for both): PLAY or DEMO, chosen by touching that
 *   half of the screen or with UP (play) / DOWN (demo). With no choice in MENU_TIMEOUT_MS the demo starts, so a device
 *   left alone shows the game by itself. The choice holds until power off.
 * - Demo (menu, or -DBREAKER_APP=demo = APP_DEMO: straight into it): the computer player (src/game/demo.c) plays
 *   instead of touch with game_demo_tuning() — items with p = 1/2 and in turn (every item shows), faster speed creep —
 *   and the hint reads "DEMO". Hold power 2 s to switch off.
 * - Stage tour (-DBREAKER_APP=tour, APP_TOUR; a demo build): walks through every stage for the device check of the stage
 *   designs — each stage's picture comes up with a full refresh, the computer plays it for TOUR_PLAY_MS, then the next
 *   stage. On the stages in k_tour_photo it plays until TOUR_PHOTO_MS have passed since the last full refresh (a lost
 *   ball cleans the panel, so only time since then lets trails over the background build up; a real stage runs
 *   ~150 s between refreshes), then freezes with "PHOTO" in the HUD and two beeps until DOWN is pressed. So that the
 *   demo cannot clear the stage first (it did, in 38 and 49 s: three balls, the shooter, items at 1/2), the knocked-out
 *   bricks are put back whenever only TOUR_PHOTO_BRICKS are left — no refresh, the trails stay. Stage 5 (no pattern) is a
 *   stop too, as the baseline for the driver's `epd:` timing lines. After the last stage it starts over. */
#include "game.h"
#include "demo.h"
#include "sfx.h"

#include <inttypes.h>
#include <string.h>

#include "buzzer.h"
#include "clean_rule.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "hal/touch.h"
#include "ssd1677_display.h"

static const char *TAG = "game";

#define MAX_RECTS 8
#define MAX_STEPS 10             /* catch-up cap per loop (50 ms of game time) */
#define HINT_DELAY_MS 2300       /* FULL takes ~1.95 s — the hint comes right after it */
#define LOG_EVERY_MS 10000
/* Hint above the core's centre message box (GAME_MSG_Y = 162) and below the lowest brick row (bottom at y 133); its white
 * box covers y 136..157. Below the message box there is no room: the resting ball's top is at y 210. IMG_4074: an earlier
 * hint overlapped the box. */
#define HINT_Y 140
_Static_assert(HINT_Y - 4 >= GAME_BRICK_Y0 + GAME_BRICK_ROWS * (GAME_BRICK_H + GAME_BRICK_GAP) - GAME_BRICK_GAP,
               "hint must stay below the bricks");
_Static_assert(HINT_Y + FB_GLYPH_H * 2 + 4 <= GAME_MSG_Y, "hint must stay above the message box");

#ifndef APP_DEMO
#define APP_DEMO 0
#endif
#ifndef APP_TOUR
#define APP_TOUR 0
#endif
#define MENU_TIMEOUT_MS 30000
#define TOUR_PLAY_MS 5000
#define TOUR_PHOTO_MS 120000
#define TOUR_PHOTO_BRICKS 2 /* refill the stage before the demo clears it (a clear would clean the panel) */
/* Photo stops, one per background pattern: the first stage of each zone (dots, crosses, masonry, diagonal, waves; from
 * 21 on also the zone's new brick type) and the stages with the three extra patterns (diamonds, rain, chevrons). */
static const uint8_t k_tour_photo[] = {1, 5, 10, 11, 20, 21, 30, 31, 41};

/* The touch driver reuses its last sample when asked again within BOARD_TOUCH_POLL_MS. That must be well under the loop
 * period, or a loop that comes round a few µs early gets the old sample (regression: with both at 20 ms, about a third of
 * loops reused it and the paddle lagged a frame). */
_Static_assert(BOARD_TOUCH_POLL_MS * 2 <= LOOP_MS, "touch read interval must be well under the loop period");

static game_t s_g;
static game_demo_t s_demo;
static bool s_demo_on = APP_DEMO; /* the computer plays (build flag, or chosen in the start menu) */
static uint32_t s_caught[GAME_ITEM_COUNT], s_shots, s_levels, s_max_balls;
static uint8_t s_prev[FB_SIZE], s_cur[FB_SIZE];

static void sound(const game_event_t *e) {
    game_sfx_t fx;
    if (!game_sfx(&s_g, e, &fx)) return;
    if (fx.jingle) {
        buzzer_note_t notes[GAME_SFX_NOTES_MAX];
        for (int i = 0; i < fx.n; i++) notes[i] = (buzzer_note_t){fx.notes[i].hz, fx.notes[i].ms};
        buzzer_play(notes, fx.n, fx.duty_pct);
    } else if (!buzzer_seq_busy()) { /* don't cut a jingle with a blip */
        buzzer_tone(fx.notes[0].hz, fx.notes[0].ms, fx.duty_pct);
    }
}

/* "TAP TO …" under the centre message, once the stop's FULL is done (see the header comment). */
static void draw_hint(uint8_t *fb, uint32_t ms_since_full) {
    const char *t = NULL;
    if (APP_TOUR) return; /* the tour shows the bare stage */
    if (s_demo_on && (s_g.state == GAME_ST_READY || s_g.state == GAME_ST_OVER || s_g.state == GAME_ST_WON)) t = "DEMO";
    else if (s_g.state == GAME_ST_READY) t = "TAP TO START";
    else if (s_g.state == GAME_ST_PAUSED) t = "TAP TO RESUME";
    else if (s_g.state == GAME_ST_OVER) t = "TAP TO PLAY AGAIN";
    else if (s_g.state == GAME_ST_WON) t = "TAP TO GO ON";
    if (t == NULL || ms_since_full < HINT_DELAY_MS) return;
    int w = fb_text_width(t, 2);
    fb_fill_rect(fb, (FB_W - w) / 2 - 4, HINT_Y - 4, w + 8, FB_GLYPH_H * 2 + 8, 0);
    fb_draw_text(fb, (FB_W - w) / 2, HINT_Y, t, 2, 1);
}

static void present_changes(void) {
    fb_rect_t r[MAX_RECTS];
    int n = fb_dirty_rects(s_prev, s_cur, r, MAX_RECTS);
    if (n == 0) return;
    hal_rect_t h[MAX_RECTS];
    for (int i = 0; i < n; i++) h[i] = (hal_rect_t){r[i].x, r[i].y, r[i].w, r[i].h};
    hal_err_t e = hal_display_present(s_cur, h, (size_t)n);
    if (e != HAL_OK) ESP_LOGW(TAG, "present failed %d", (int)e);
    memcpy(s_prev, s_cur, sizeof s_prev);
}

static bool tour_photo_stage(int stage) {
    for (size_t i = 0; i < sizeof k_tour_photo; i++)
        if (k_tour_photo[i] == stage) return true;
    return false;
}

/* Is a ball on or next to brick cell (r, c)? A brick put back there would swallow the ball and throw it to the brick's
 * edge in one tick. */
static bool tour_ball_near(int r, int c) {
    const int m = 2; /* px of clearance */
    const int bx = game_brick_x(c), by = game_brick_y(r);
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        const game_ball_t *b = &s_g.balls[i];
        if (!b->active) continue;
        const int x = b->x / GAME_FX, y = b->y / GAME_FX;
        if (x < bx + GAME_BRICK_W + m && x + GAME_BALL_SIZE + m > bx && y < by + GAME_BRICK_H + m &&
            y + GAME_BALL_SIZE + m > by)
            return true;
    }
    return false;
}

/* Tour only: put the stage's knocked-out bricks back (as one-hit bricks where the layout has a breakable brick), without
 * a new serve or a refresh, so play goes on over the same background. */
static void tour_refill(void) {
    const game_stage_t *st = game_stage(s_g.level);
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            char ch = st->rows[r][c];
            if (ch == '.' || ch == '#' || s_g.brick_hp[r][c] || tour_ball_near(r, c)) continue;
            s_g.brick_hp[r][c] = 1;
            s_g.bricks_left++;
        }
    ESP_LOGI(TAG, "tour: bricks put back (%d)", (int)s_g.bricks_left);
}

/* Start menu: two boxes, PLAY on the left (touch it, or UP) and DEMO on the right (touch it, or DOWN). Returns true for
 * the demo, also when nothing is chosen for MENU_TIMEOUT_MS. Static screen: one full refresh, nothing animates. */
static bool menu_choose_demo(void) {
    static const char *const label[2] = {"PLAY", "DEMO"}, *const key[2] = {"UP", "DOWN"};
    fb_clear(s_cur);
    for (int i = 0; i < 2; i++) {
        const int bx = 30 + i * (FB_W / 2), by = 60, bw = FB_W / 2 - 60, bh = 90;
        fb_frame_rect(s_cur, bx, by, bw, bh, 3, 1);
        fb_draw_text(s_cur, bx + (bw - fb_text_width(label[i], 4)) / 2, by + 18, label[i], 4, 1);
        fb_draw_text(s_cur, bx + (bw - fb_text_width(key[i], 2)) / 2, by + 60, key[i], 2, 1);
    }
    const char *note = "NO CHOICE: DEMO STARTS";
    fb_draw_text(s_cur, (FB_W - fb_text_width(note, 2)) / 2, 190, note, 2, 1);
    (void)hal_display_present(s_cur, NULL, 0);
    /* Edges only: a finger or button already down when the menu appears does not choose. */
    bool was_down = true, up_was = true, down_was = true;
    const int64_t t0 = esp_timer_get_time();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
        power_button_poll();
        hal_touch_t t;
        if (hal_touch_read(&t) == HAL_OK) {
            if (t.down && !was_down) return t.x >= FB_W / 2;
            was_down = t.down;
        }
        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        if (up && !up_was) return false;
        if (down && !down_was) return true;
        up_was = up;
        down_was = down;
        if (esp_timer_get_time() - t0 >= MENU_TIMEOUT_MS * 1000LL) return true;
    }
}

void game_run(void) {
    if (!APP_DEMO) {
        s_demo_on = menu_choose_demo();
        buzzer_tone(s_demo_on ? 2600 : 3500, 60, 45);
        ESP_LOGI(TAG, "menu: %s", s_demo_on ? "demo" : "play");
    }
    game_tuning_t tune = s_demo_on ? game_demo_tuning() : game_default_tuning();
    if (APP_TOUR) tune.speedup_hits = game_default_tuning().speedup_hits, tune.speedup_step = game_default_tuning().speedup_step;
    tune.auto_break_s = 0; /* the app cleans on its own schedule (clean_rule.h) */
    esp32s3_display_set_game_mode(true);
    if (!esp32s3_display_set_scan_shape(GAME_SCAN_FRAMES, GAME_SCAN_PULSES)) ESP_LOGE(TAG, "scan shape rejected");
    int tour_stage = 1;          /* tour: the stage on show */
    int64_t tour_play_us = 0;    /* tour: time played on it */
    bool tour_wait = false;      /* tour: frozen for a photo, waiting for DOWN */
    game_start_tuned(&s_g, esp_random(), tour_stage, &tune);
    game_demo_init(&s_demo, esp_random());
    game_render(&s_g, s_cur);
    memcpy(s_prev, s_cur, sizeof s_prev);
    if (!APP_DEMO) esp32s3_display_request_clean(); /* the menu was the driver's initial FULL; wipe it with another */
    (void)hal_display_present(s_cur, NULL, 0);      /* first picture (without a menu: the driver's initial FULL) */
    int64_t t0 = esp_timer_get_time(), last_full = t0, next_log = t0 + LOG_EVERY_MS * 1000LL, last = t0;
    ESP_LOGI(TAG, "start%s — scan %u×%u, ball %d px at %d px/s, %d levels, item drop 1/%d", s_demo_on ? " (demo)" : "",
             GAME_SCAN_FRAMES, GAME_SCAN_PULSES, GAME_BALL_SIZE, GAME_BALL_SPEED_BASE, game_level_count(),
             (int)tune.item_one_in);

    const int64_t tick_us = 1000000 / GAME_TICK_HZ;
    int64_t acc = 0;
    bool was_quiet = true, was_down = false, up_was = false, down_was = false, break_asked = false;
    uint32_t fulls = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(LOOP_MS));
        int64_t now = esp_timer_get_time();

        game_input_t in = {.target_x = GAME_NO_TARGET};
        hal_touch_t t;
        if (hal_touch_read(&t) == HAL_OK) {
            if (t.down) in.target_x = t.x;
            if (t.down && !was_down) { /* a tap: launch, resume, restart or fire, whichever applies */
                if (s_g.state == GAME_ST_PAUSED) in.pause = true;
                else if (s_g.state == GAME_ST_PLAY && game_shooter_active(&s_g)) in.fire = true;
                else in.launch = true;
            }
            was_down = t.down;
        }
        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        if (up && !up_was) {
            if (s_g.state == GAME_ST_PLAY && game_shooter_active(&s_g)) in.fire = true;
            else in.launch = true;
        }
        if (down && !down_was) in.pause = true;
        const bool down_was_prev = down_was;
        up_was = up;
        down_was = down;
        power_button_poll();

        if (APP_TOUR) {
            bool next = false;
            if (tour_wait) {
                next = down && !down_was_prev; /* photo taken */
            } else if (s_g.level != tour_stage || s_g.state == GAME_ST_WON) {
                next = true; /* the demo cleared it early */
            } else if (s_g.state == GAME_ST_PLAY) {
                tour_play_us += now - last;
                if (tour_photo_stage(tour_stage)) {
                    if (s_g.bricks_left <= TOUR_PHOTO_BRICKS) tour_refill();
                    if ((now - last_full) / 1000 >= TOUR_PHOTO_MS) {
                        static const buzzer_note_t call[] = {{3000, 120}, {0, 80}, {3000, 120}};
                        tour_wait = true;
                        buzzer_play(call, 3, 60);
                        ESP_LOGI(TAG, "tour: stage %d frozen for a photo — %lld s since the last full refresh, %lld s played, "
                                      "%d bricks left — press DOWN",
                                 tour_stage, (long long)((now - last_full) / 1000000), (long long)(tour_play_us / 1000000),
                                 (int)s_g.bricks_left);
                    }
                } else if (tour_play_us >= TOUR_PLAY_MS * 1000LL) {
                    next = true;
                }
            }
            if (next) {
                tour_stage = tour_stage % game_level_count() + 1;
                tour_play_us = 0;
                tour_wait = false;
                game_start_tuned(&s_g, esp_random(), tour_stage, &tune);
                game_demo_init(&s_demo, esp_random());
                ESP_LOGI(TAG, "tour: stage %d (%d hits to clear)", tour_stage, s_g.bricks_left);
            }
            if (tour_wait) acc = 0; /* frozen: no game time passes */
        }
        acc += tour_wait ? 0 : now - last;
        last = now;
        int steps = 0;
        while (acc >= tick_us && steps < MAX_STEPS) {
            if (s_demo_on) game_demo_input(&s_demo, &s_g, &in); /* the computer plays; power button still works */
            game_step(&s_g, &in);
            for (int i = 0; i < s_g.n_events; i++) {
                const game_event_t *e = &s_g.events[i];
                sound(e);
                if (e->type == GAME_EV_ITEM_CATCH && e->arg < GAME_ITEM_COUNT) s_caught[e->arg]++;
                if (e->type == GAME_EV_SHOT) s_shots++;
                if (e->type == GAME_EV_LEVEL_CLEAR) s_levels++;
            }
            if ((uint32_t)game_ball_count(&s_g) > s_max_balls) s_max_balls = (uint32_t)game_ball_count(&s_g);
            /* Edges count once. A tap during a break is dropped on purpose (unlike the PC): the break (GAME_BREAK_MS) ends
             * before the hint (HINT_DELAY_MS), and a launch must wait for the driver's slow first update after a FULL (D12). */
            in.launch = in.pause = in.fire = false;
            acc -= tick_us;
            steps++;
        }
        if (steps == MAX_STEPS) acc = 0; /* fell behind (a long refresh) — don't jump the ball */

        bool quiet = game_wants_quiet(&s_g);
        game_render(&s_g, s_cur);
        draw_hint(s_cur, (uint32_t)((now - last_full) / 1000));
        if (tour_wait) fb_draw_text(s_cur, 262, 2, "PHOTO", 2, 1); /* HUD, between the stage number and the lives */
        const uint32_t ms_since_full = (uint32_t)((now - last_full) / 1000);
        const clean_step_t clean = clean_rule(quiet, was_quiet, ms_since_full, break_asked);
        if (clean == CLEAN_NOW) { /* a natural stop begins, or a stop has lasted long: clean now, with this frame */
            esp32s3_display_request_clean();
            (void)hal_display_present(s_cur, NULL, 0);
            memcpy(s_prev, s_cur, sizeof s_prev);
            last_full = now;
            break_asked = false;
            fulls++;
            ESP_LOGI(TAG, "stop (state %u) — full refresh %" PRIu32, (unsigned)s_g.state, fulls);
        } else {
            present_changes();
        }
        was_quiet = quiet;

        if (clean == CLEAN_ASK_BREAK) {
            game_request_break(&s_g);
            break_asked = true;
            ESP_LOGI(TAG, "8 min since the last full refresh — asking the game for a break");
        }
        if (now >= next_log) {
            next_log = now + LOG_EVERY_MS * 1000LL;
            ESP_LOGI(TAG, "t=%lld s state=%u level=%u lives=%u score=%" PRIu32 " fulls=%" PRIu32 " balls=%d (max %" PRIu32
                          ") caught split/wide/narrow/shoot=%" PRIu32 "/%" PRIu32 "/%" PRIu32 "/%" PRIu32 " shots=%" PRIu32
                          " levels=%" PRIu32,
                     (long long)((now - t0) / 1000000), (unsigned)s_g.state, (unsigned)s_g.level, (unsigned)s_g.lives,
                     s_g.score, fulls, game_ball_count(&s_g), s_max_balls, s_caught[GAME_ITEM_SPLIT],
                     s_caught[GAME_ITEM_WIDE], s_caught[GAME_ITEM_NARROW], s_caught[GAME_ITEM_SHOOT], s_shots, s_levels);
        }
    }
}
