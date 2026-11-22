/* Start menu — see menu.h. */
#include "menu.h"

#include "common.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "hal/touch.h"

int menu_choose(const menu_t *m, uint8_t *fb) {
    fb_clear(fb);
    for (int i = 0; i < m->n; i++) {
        const int bx = 30 + i * (FB_W / m->n), by = 60, bw = FB_W / m->n - 60, bh = 90;
        fb_frame_rect(fb, bx, by, bw, bh, 3, 1);
        fb_draw_text(fb, bx + (bw - fb_text_width(m->label[i], 4)) / 2, by + 18, m->label[i], 4, 1);
        fb_draw_text(fb, bx + (bw - fb_text_width(m->key[i], 2)) / 2, by + 60, m->key[i], 2, 1);
    }
    fb_draw_text(fb, (FB_W - fb_text_width(m->note, 2)) / 2, 190, m->note, 2, 1);
    (void)hal_display_present(fb, NULL, 0);
    /* Edges only: a finger or button already down when the menu appears does not choose. */
    bool was_down = true, up_was = true, down_was = true;
    const int64_t t0 = esp_timer_get_time();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
        power_button_poll();
        hal_touch_t t;
        if (hal_touch_read(&t) == HAL_OK) {
            if (t.down && !was_down) {
                int i = t.x * m->n / FB_W;
                return i < 0 ? 0 : i >= m->n ? m->n - 1 : i;
            }
            was_down = t.down;
        }
        bool up = btn_pressed(BOARD_BTN_KEY_GPIO), down = btn_pressed(BOARD_BTN_BOOT_GPIO);
        if (up && !up_was) return m->up_choice;
        if (down && !down_was) return m->down_choice;
        up_was = up;
        down_was = down;
        if (esp_timer_get_time() - t0 >= (int64_t)m->timeout_ms * 1000) return m->timeout_choice;
    }
}
