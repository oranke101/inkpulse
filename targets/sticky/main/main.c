/* Device entry: board, RTC clear, buzzer, buttons, display, touch and accelerometer, then one app chosen at build time (main/CMakeLists.txt):
 *   -DINKPULSE_APP=bringup — bring-up (bringup.c)
 *   game (the default) — INKPULSE, STARFALL and INKWELL with a start screen and attract mode (front.c on app_loop.c);
 *                        demo / tour (INKPULSE), starfall (STARFALL demo) and iwtour (INKWELL
 *                        stage tour) go straight into one game
 *   -DINKPULSE_APP=soak — ball + paddle soak (soak.c; also gaps / shapes variants)
 *   -DINKPULSE_APP=load — automated display load test (load_app.c + load_scene.c) */
#include "board.h"
#include "buzzer.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "main_internal.h"
#include "ssd1677_display.h"
#include "touch_gt911.h"
#include "accel_lsm6.h"
#include "rtc_pcf8563.h"

static const char *TAG = "main";

TaskHandle_t s_main_task;

void app_main(void) {
    board_early_init(); /* first line: hold the power latch, peripheral and SD power, card CS high */
    s_main_task = xTaskGetCurrentTaskHandle();
    ESP_LOGI(TAG, "start");
    /* D47: an armed RTC alarm or timer would keep the unit on after power off; logs, never stops the boot */
    bool rtc_ok = rtc_pcf8563_clear();

    if (buzzer_init() == ESP_OK) buzzer_tone(2600, 60, 50);
    buttons_init();

    esp_err_t e = esp32s3_display_init();
    if (e != ESP_OK) ESP_LOGE(TAG, "display init failed: %s", esp_err_to_name(e));
    else ESP_LOGI(TAG, "display chip %s", esp32s3_display_chip_name());
    e = esp32s3_touch_init();
    if (e != ESP_OK) ESP_LOGE(TAG, "touch init failed: %s", esp_err_to_name(e));
    if (!rtc_ok) (void)rtc_pcf8563_clear(); /* once more: the I2C0 chips have had the display and touch init to power up */
    (void)esp32s3_accel_init(); /* logs its own result; without it the games play without tilt */

#if defined(APP_GAME) && APP_GAME
#if defined(APP_NOTICE_FORCE) && APP_NOTICE_FORCE
    notice_run(); /* -DINKPULSE_NOTICE=1: to look at the notice on an SSD1677 unit */
#endif
    if (!esp32s3_display_scans_supported()) notice_run(); /* D48: SSD2677 — no games; developer apps below still run */
    game_run();
#elif defined(APP_LOAD) && APP_LOAD
    load_run();
#elif defined(APP_SOAK) && APP_SOAK
    soak_run();
#else
    bringup_run();
#endif
}
