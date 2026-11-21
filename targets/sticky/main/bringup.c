/* Bring-up app (plan Phase 0, step A3 — passed 2026-11-20): proves the board works with the display, touch and buzzer drivers.
 *
 * - Panel: test pattern (border, corner L, three squares) through the scan driver (mode B by default).
 * - Touch: a 12×12 square follows the finger; down/up are logged with coordinates.
 * - Buttons: UP (GPIO5) and DOWN (GPIO6) beep at different pitches and are logged.
 * - Power button (GPIO4): hold 2 s to power off (battery: device turns off; USB: deep sleep, power button wakes).
 * - The driver logs an `epd:` statistics line every 10 s when something changed. */
#include <string.h>

#include "buzzer.h"
#include "common.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/touch.h"

static const char *TAG = "bringup";

#define DOT 12

static void draw_pattern(void) {
    memset(g_fb, 0, sizeof g_fb);
    fill_rect(0, 0, FB_W, 2, true); /* border */
    fill_rect(0, FB_H - 2, FB_W, 2, true);
    fill_rect(0, 0, 2, FB_H, true);
    fill_rect(FB_W - 2, 0, 2, FB_H, true);
    fill_rect(6, 6, 20, 4, true); /* top-left corner mark: an L, so orientation is obvious */
    fill_rect(6, 6, 4, 20, true);
    fill_rect(FB_W / 2 - 70, FB_H / 2 - 20, 40, 40, true); /* three squares, growing */
    fill_rect(FB_W / 2 - 15, FB_H / 2 - 15, 30, 30, true);
    fill_rect(FB_W / 2 + 40, FB_H / 2 - 10, 20, 20, true);
    present_all();
}

void bringup_run(void) {
    draw_pattern();
    bool was_down = false, up_was = false, down_was = false;
    int dot_x = -1, dot_y = -1;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LOOP_MS)); /* touch INT wakes us early */

        hal_touch_t t;
        if (hal_touch_read(&t) == HAL_OK) {
            if (t.down) {
                int nx = t.x - DOT / 2, ny = t.y - DOT / 2;
                /* keep the dot on screen: dot_x < 0 means "no dot yet" */
                if (nx < 0) nx = 0;
                if (nx > FB_W - DOT) nx = FB_W - DOT;
                if (ny < 0) ny = 0;
                if (ny > FB_H - DOT) ny = FB_H - DOT;
                if (!was_down) {
                    ESP_LOGI(TAG, "touch down %d,%d", t.x, t.y);
                    buzzer_tone(3500, 20, 40);
                }
                if (nx != dot_x || ny != dot_y) {
                    if (dot_x >= 0) fill_rect(dot_x, dot_y, DOT, DOT, false);
                    fill_rect(nx, ny, DOT, DOT, true);
                    int x0 = dot_x >= 0 && dot_x < nx ? dot_x : nx, y0 = dot_y >= 0 && dot_y < ny ? dot_y : ny;
                    int x1 = (dot_x > nx ? dot_x : nx) + DOT, y1 = (dot_y > ny ? dot_y : ny) + DOT;
                    present_rect(x0, y0, x1 - x0, y1 - y0);
                    dot_x = nx;
                    dot_y = ny;
                }
            } else if (was_down) {
                ESP_LOGI(TAG, "touch up");
            }
            was_down = t.down;
        }

        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        if (up && !up_was) {
            ESP_LOGI(TAG, "button UP");
            buzzer_tone(4000, 40, 50);
        }
        if (down && !down_was) {
            ESP_LOGI(TAG, "button DOWN");
            buzzer_tone(2000, 40, 50);
        }
        up_was = up;
        down_was = down;
        power_button_poll();
    }
}
