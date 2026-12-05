#include "common.h"

#include <string.h>

#include "accel_lsm6.h"
#include "buzzer.h"
#include "credit.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "notice.h"
#include "ssd1677_display.h"

static const char *TAG = "app";

uint8_t g_fb[FB_SIZE];

void present_rect(int x, int y, int w, int h) {
    hal_rect_t r = {.x = x, .y = y, .w = w, .h = h};
    hal_err_t e = hal_display_present(g_fb, &r, 1);
    if (e != HAL_OK) ESP_LOGW(TAG, "present failed %d", (int)e);
}

void present_all(void) {
    hal_err_t e = hal_display_present(g_fb, NULL, 0);
    if (e != HAL_OK) ESP_LOGW(TAG, "present failed %d", (int)e);
}

void buttons_init(void) {
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << BOARD_POWER_BTN_GPIO) | (1ULL << BOARD_BTN_KEY_GPIO) | (1ULL << BOARD_BTN_BOOT_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    esp_err_t e = gpio_config(&io);
    if (e != ESP_OK) ESP_LOGE(TAG, "buttons: %s", esp_err_to_name(e));
}

bool btn_pressed(int gpio) { return gpio_get_level((gpio_num_t)gpio) == 0; }

/* Power-off order: picture shown → panel asleep and pins held → wake source →
 * cut the latch. On battery the device dies at the cut; on USB it keeps running, so it continues into deep sleep. */
static void power_off(void) {
    ESP_LOGW(TAG, "power off");
    buzzer_tone(1500, 150, 30);
    memset(g_fb, 0, sizeof g_fb);
    /* What stays on the panel while off: the name, a bar ("off"), the credit. */
    static const char *const title = "INKPULSE";
    fb_draw_text(g_fb, (FB_W - fb_text_width(title, 3)) / 2, 72, title, 3, 1);
    fill_rect(FB_W / 2 - 30, FB_H / 2 - 2, 60, 4, true);
    fb_draw_text(g_fb, (FB_W - fb_text_width(APP_CREDIT, 2)) / 2, 146, APP_CREDIT, 2, 1);
    present_all();
    esp32s3_display_wait_shown();
    esp32s3_display_hold_pins();
    while (btn_pressed(BOARD_POWER_BTN_GPIO)) vTaskDelay(pdMS_TO_TICKS(LOOP_MS)); /* else it wakes at once on USB */
    const gpio_num_t p = (gpio_num_t)BOARD_POWER_BTN_GPIO;
    (void)rtc_gpio_pulldown_dis(p);
    (void)rtc_gpio_pullup_en(p);
    esp_err_t e = esp_sleep_enable_ext1_wakeup_io(1ULL << BOARD_POWER_BTN_GPIO, ESP_EXT1_WAKEUP_ANY_LOW);
    if (e != ESP_OK) ESP_LOGE(TAG, "ext1: %s", esp_err_to_name(e));
    esp32s3_accel_off();
    board_power_cut();
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGW(TAG, "still powered (USB) — deep sleep, power button wakes");
    vTaskDelay(pdMS_TO_TICKS(50));
    board_sleep_hold();
    esp_deep_sleep_start();
}

void power_button_poll(void) {
    static int64_t since;
    if (!btn_pressed(BOARD_POWER_BTN_GPIO)) {
        since = 0;
        return;
    }
    int64_t now = esp_timer_get_time();
    if (since == 0) {
        since = now;
        ESP_LOGI(TAG, "power button down");
    } else if (now - since >= (int64_t)POWER_HOLD_MS * 1000) {
        power_off();
    }
}

void notice_run(void) {
    ESP_LOGW(TAG, "display chip %s: no per-pixel scans - notice instead of the games (D48)", esp32s3_display_chip_name());
    notice_draw(g_fb);
    esp32s3_display_request_clean(); /* one factory full refresh, then nothing more is drawn */
    present_all();
    esp32s3_display_wait_shown();
    for (;;) {
        power_button_poll(); /* hold 2 s = off */
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
}
