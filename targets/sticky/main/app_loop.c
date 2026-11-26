/* The device loop the games share — see app_loop.h. */
#include "app_loop.h"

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
#include "hal/accel.h"
#include "hal/display.h"
#include "hal/touch.h"
#include "ssd1677_display.h"

#define APP_MAX_RECTS 8
#define APP_MAX_STEPS 10 /* catch-up cap per loop (50 ms of game time at 200 Hz) */
#define APP_LOG_EVERY_MS 10000

/* The touch driver reuses its last sample when asked again within BOARD_TOUCH_POLL_MS. That must be well under the loop
 * period, or a loop that comes round a few µs early gets the old sample (regression: with both at 20 ms, about a third of
 * loops reused it and the paddle lagged a frame). */
_Static_assert(BOARD_TOUCH_POLL_MS * 2 <= LOOP_MS, "touch read interval must be well under the loop period");

static uint8_t s_prev[FB_SIZE], s_cur[FB_SIZE];

void app_play_sfx(const game_sfx_t *fx) {
    if (!fx->jingle && buzzer_seq_busy()) return; /* don't cut a jingle with a blip */
    if (!fx->jingle && fx->n == 1) {
        buzzer_tone(fx->notes[0].hz, fx->notes[0].ms, fx->duty_pct);
        return;
    }
    buzzer_note_t notes[GAME_SFX_NOTES_MAX]; /* a jingle, or a blip's crackle of a few short notes (fake noise) */
    for (int i = 0; i < fx->n; i++) notes[i] = (buzzer_note_t){fx->notes[i].hz, fx->notes[i].ms};
    buzzer_play(notes, fx->n, fx->duty_pct);
}

void app_draw_hint(uint8_t *fb, int y, const char *text, uint32_t ms_since_full, bool framed) {
    if (text == NULL || ms_since_full < APP_HINT_DELAY_MS) return;
    const int w = fb_text_width(text, 2), m = framed ? 6 : 4;
    fb_fill_rect(fb, (FB_W - w) / 2 - m, y - 4, w + 2 * m, FB_GLYPH_H * 2 + 8, 0);
    if (framed) fb_frame_rect(fb, (FB_W - w) / 2 - m, y - 4, w + 2 * m, FB_GLYPH_H * 2 + 8, 1, 1);
    fb_draw_text(fb, (FB_W - w) / 2, y, text, 2, 1);
}

bool app_present_changes(uint8_t *prev, const uint8_t *cur, const char *tag) {
    fb_rect_t r[APP_MAX_RECTS];
    int n = fb_dirty_rects(prev, cur, r, APP_MAX_RECTS);
    if (n == 0) return false;
    hal_rect_t h[APP_MAX_RECTS];
    for (int i = 0; i < n; i++) h[i] = (hal_rect_t){r[i].x, r[i].y, r[i].w, r[i].h};
    hal_err_t e = hal_display_present(cur, h, (size_t)n);
    if (e != HAL_OK) {
        ESP_LOGW(tag, "present failed %d", (int)e); /* prev unchanged: the next frame sends these changes again */
        return false;
    }
    memcpy(prev, cur, FB_SIZE);
    return true;
}

app_end_t app_run(const app_game_t *g, app_mode_t mode, uint32_t max_ms) {
    const char *TAG = g->name;
    esp32s3_display_set_game_mode(true);
    if (!esp32s3_display_set_scan_shape(GAME_SCAN_FRAMES, GAME_SCAN_PULSES)) ESP_LOGE(TAG, "scan shape rejected");
    g->start(esp_random(), mode != APP_MODE_PLAY);
    g->render(s_cur, 0); /* 0 ms since a FULL: no hint on the first picture */
    memcpy(s_prev, s_cur, sizeof s_prev);
    (void)hal_display_present(s_cur, NULL, 0); /* first picture (the driver's initial FULL, or a requested clean) */
    /* Start the clock once that FULL is on the panel: after a quick pick it may queue behind the start screen's FULL, and
     * the hint (and a launch) must come after it, not during the driver's slow first update (D12). */
    esp32s3_display_wait_shown();
    int64_t t0 = esp_timer_get_time(), last_full = t0, next_log = t0 + APP_LOG_EVERY_MS * 1000LL, last = t0;

    const int64_t tick_us = 1000000 / g->tick_hz;
    int64_t acc = 0;
    /* Edges start "held": the finger or button that picked this run on the start screen counts only after release
     * (otherwise a DEMO pick would leave the demo on its first loop). */
    bool was_quiet = true, was_down = true, up_was = true, down_was = true, break_asked = false;
    uint32_t fulls = 0;
    bool accel_ok = true;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(LOOP_MS));
        int64_t now = esp_timer_get_time();

        app_input_t in = {.dt_us = now - last, .ms_since_full = (uint32_t)((now - last_full) / 1000)};
        hal_touch_t t;
        if (hal_touch_read(&t) == HAL_OK) {
            in.touch = t.down;
            if (t.down) in.x = t.x, in.y = t.y;
            in.tap = t.down && !was_down;
            was_down = t.down;
        }
        if (g->uses_accel && accel_ok) {
            hal_accel_t a;
            const hal_err_t ae = hal_accel_read(&a);
            if (ae == HAL_OK) in.accel = true, in.ax = a.x, in.ay = a.y, in.az = a.z;
            else if (ae == HAL_ERR_NOTSUP) accel_ok = false; /* no chip: don't ask again */
        }
        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        in.up = up && !up_was;
        in.down = down && !down_was;
        up_was = up;
        down_was = down;
        power_button_poll();
        if (mode == APP_MODE_SHOW && (in.tap || in.up || in.down)) return APP_END_INPUT;
        g->input(&in);

        const bool frozen = g->frozen != NULL && g->frozen();
        if (frozen) acc = 0; /* no game time passes */
        acc += frozen ? 0 : now - last;
        last = now;
        int steps = 0;
        while (acc >= tick_us && steps < APP_MAX_STEPS) {
            g->tick();
            acc -= tick_us;
            steps++;
        }
        if (steps == APP_MAX_STEPS) acc = 0; /* fell behind (a long refresh) — don't jump the ball */

        bool quiet = g->quiet();
        const bool restarted = g->restarted != NULL && g->restarted();
        /* Time is up when a natural stop begins: leave before its clean, so the caller's next picture gets the one FULL
         * (a stop already under way was cleaned; leaving then would add a second FULL). */
        if (max_ms != 0 && now - t0 >= (int64_t)max_ms * 1000 &&
            (clean_stop_begins(quiet, was_quiet, restarted) ||
             now - t0 >= ((int64_t)max_ms + APP_TIME_GRACE_MS) * 1000))
            return APP_END_TIME;
        const uint32_t ms_since_full = (uint32_t)((now - last_full) / 1000);
        const clean_step_t clean = clean_rule(quiet, was_quiet, restarted, ms_since_full, break_asked);
        g->render(s_cur, clean_render_ms(clean, ms_since_full)); /* a frame sent with a FULL has no hint */
        if (clean == CLEAN_NOW) { /* a natural stop begins, or a stop has lasted long: clean now, with this frame */
            esp32s3_display_request_clean();
            (void)hal_display_present(s_cur, NULL, 0);
            memcpy(s_prev, s_cur, sizeof s_prev);
            last_full = now;
            break_asked = false;
            fulls++;
            ESP_LOGI(TAG, "stop (state %u) — full refresh %" PRIu32, g->state(), fulls);
        } else {
            app_present_changes(s_prev, s_cur, TAG);
        }
        was_quiet = quiet;

        if (clean == CLEAN_ASK_BREAK) {
            g->request_break();
            break_asked = true;
            ESP_LOGI(TAG, "8 min since the last full refresh — asking the game for a break");
        }
        if (now >= next_log) {
            next_log = now + APP_LOG_EVERY_MS * 1000LL;
            static char line[320]; /* static: the main task's stack is the default 3.5 KB */
            g->log(line, sizeof line, (long long)((now - t0) / 1000000), fulls);
            ESP_LOGI(TAG, "%s", line);
        }
        if (g->exit != NULL && g->exit()) return APP_END_EXIT;

    }
}
