/* Start screen — see menu.h. Static except for the highlight, which moves with UP, and the SOUND box (small changes,
 * scanned). */
#include "menu.h"

#include "buzzer.h"
#include "common.h"
#include "credit.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "hal/touch.h"
#include "ssd1677_display.h"

#define ROW_Y0 30
#define ROW_H 56 /* three games: rows at y 30, 86, 142, boxes end at 190 */
#define BOX_X0 172
#define BOX_W 104
#define BOX_H 48
#define BOX_GAP 12
/* SOUND box: bottom left, under the game names; the hints sit to its right, under the PLAY/DEMO boxes. */
#define SND_X 12
#define SND_Y 196
#define SND_W 148
#define SND_H 36

_Static_assert(ROW_Y0 + 2 * ROW_H + BOX_H + 6 <= SND_Y, "three rows of boxes must end above the SOUND box");

static const char *const k_cols[2] = {"PLAY", "DEMO"};

static void box_rect(int i, int *x, int *y) {
    *x = BOX_X0 + (i % 2) * (BOX_W + BOX_GAP);
    *y = ROW_Y0 + (i / 2) * ROW_H;
}

/* A box with centred text at the given scale; the highlighted one is filled, its text white. */
static void draw_box(uint8_t *fb, int x, int y, int w, int h, const char *text, int scale, bool hi) {
    if (hi) fb_fill_rect(fb, x, y, w, h, 1);
    else fb_frame_rect(fb, x, y, w, h, 3, 1);
    fb_draw_text(fb, x + (w - fb_text_width(text, scale)) / 2, y + (h - FB_GLYPH_H * scale) / 2, text, scale, hi ? 0 : 1);
}

static void draw(uint8_t *fb, const char *const *rows, int n_rows, int sel) {
    fb_clear(fb);
    for (int r = 0; r < n_rows; r++)
        fb_draw_text(fb, 12, ROW_Y0 + (BOX_H - FB_GLYPH_H * 3) / 2 + r * ROW_H, rows[r], 3, 1);
    for (int i = 0; i < n_rows * 2; i++) {
        int x, y;
        box_rect(i, &x, &y);
        draw_box(fb, x, y, BOX_W, BOX_H, k_cols[i % 2], 3, i == sel);
    }
    draw_box(fb, SND_X, SND_Y, SND_W, SND_H, buzzer_muted() ? "SOUND OFF" : "SOUND ON", 2, sel == n_rows * 2);
    fb_draw_text(fb, (FB_W - fb_text_width(APP_CREDIT, 2)) / 2, 10, APP_CREDIT, 2, 1); /* above the boxes */
    const int hint_x0 = BOX_X0 - BOX_GAP / 2, hint_w = FB_W - hint_x0; /* centred under the PLAY/DEMO boxes */
    static const char *const note = "TOUCH A BOX - UP: NEXT - DOWN: START";
    fb_draw_text(fb, hint_x0 + (hint_w - fb_text_width(note, 1)) / 2, 203, note, 1, 1);
    static const char *const note2 = "NO CHOICE IN 30 S: DEMOS TAKE TURNS";
    fb_draw_text(fb, hint_x0 + (hint_w - fb_text_width(note2, 1)) / 2, 217, note2, 1, 1);
}

/* SOUND box: switch the mute, redraw, and a beep when sound comes back on. */
static void toggle_sound(uint8_t *fb, const char *const *rows, int n_rows, int sel) {
    buzzer_set_muted(!buzzer_muted());
    if (!buzzer_muted()) buzzer_tone(3500, 60, 45);
    draw(fb, rows, n_rows, sel);
    (void)hal_display_present(fb, NULL, 0);
}

int menu_grid(const char *const *rows, int n_rows, int first, uint32_t timeout_ms, uint8_t *fb) {
    const int n = n_rows * 2, n_sel = n + 1; /* the game boxes, then the SOUND box */
    int sel = first < 0 || first >= n ? 0 : first;
    draw(fb, rows, n_rows, sel);
    (void)hal_display_present(fb, NULL, 0);
    /* The games' refresh policy (bsp/README.md): no idle wash of the rows the highlight moves over (repeated washes of
     * the same rows left permanent marks). Later start screens had it already, left on by app_run(); this covers the
     * first one after boot. Set after the present: before the driver's first picture, a mode change wakes the refresh
     * task, which would then make its boot FULL of a blank image. The present's FULL (boot or requested) still comes. */
    esp32s3_display_set_game_mode(true);
    (void)esp32s3_display_set_scan_shape(GAME_SCAN_FRAMES, GAME_SCAN_PULSES);
    bool was_down = true, up_was = true, down_was = true;
    int64_t t0 = esp_timer_get_time(); /* the timeout counts from the last UP */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
        power_button_poll();
        hal_touch_t t;
        if (hal_touch_read(&t) == HAL_OK) {
            if (t.down && !was_down) {
                for (int i = 0; i < n; i++) {
                    int x, y;
                    box_rect(i, &x, &y);
                    if (t.x >= x - BOX_GAP / 2 && t.x < x + BOX_W + BOX_GAP / 2 && t.y >= y - (ROW_H - BOX_H) / 2 &&
                        t.y < y + BOX_H + (ROW_H - BOX_H) / 2)
                        return i;
                }
                if (t.x < SND_X + SND_W + BOX_GAP / 2 && t.y >= SND_Y - 10) {
                    toggle_sound(fb, rows, n_rows, sel);
                    t0 = esp_timer_get_time();
                }
            }
            was_down = t.down;
        }
        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        if (up && !up_was) {
            sel = (sel + 1) % n_sel;
            t0 = esp_timer_get_time();
            draw(fb, rows, n_rows, sel);
            (void)hal_display_present(fb, NULL, 0);
        }
        if (down && !down_was) {
            if (sel < n) return sel;
            toggle_sound(fb, rows, n_rows, sel);
            t0 = esp_timer_get_time();
        }
        up_was = up;
        down_was = down;
        if (timeout_ms != 0 && esp_timer_get_time() - t0 >= (int64_t)timeout_ms * 1000) return -1;
    }
}
