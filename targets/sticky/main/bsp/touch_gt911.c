/* GT911 touch backend (hal/touch.h). Pins, bus, address, rotation and raw range come from the BOARD_TOUCH_* macros in the board
 * header.
 *
 * Facts (measured with probe firmware): the chip answers about 280 ms after the enable pin goes high. INT must be held low
 * during reset to select address 0x5D; without a reset it comes up at 0x14, where the ID reads fine but the configuration is
 * 0 and no coordinates are reported. Status register 0x814E: bit 7 = ready, low 4 bits = point count (write 0 after reading,
 * otherwise the next frame is not filled). Point 1 is 8 bytes from 0x814F (id, x, y, size). INT idles high and goes low on
 * every frame.
 *
 * Timing: initialization (esp32s3_touch_init, once from app_main at boot) blocks about 0.5 s. A read (hal_touch_read, from the
 * main loop) returns the last state if called more often than BOARD_TOUCH_POLL_MS; a real I2C read at 400 kHz takes about
 * 0.2 ms for the status byte (plus 1.1 ms for a point). A falling INT notifies the main task (at most once per
 * BOARD_TOUCH_POLL_MS); only the bring-up loop waits on it, the game loops poll every LOOP_MS. In deep sleep, enable, RST
 * and INT are held low (board_sleep_hold); touch does not wake the device. */
#include "board.h"

#if BOARD_HAS_TOUCH

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/touch.h"
#include "main_internal.h"
#include "touch_gt911.h"

static const char *TAG = "touch";

#define GT_REG_PRODUCT 0x8140
#define GT_REG_STATUS 0x814E
#define GT_REG_POINT1 0x814F
#define GT_I2C_HZ 400000
#define GT_TIMEOUT_MS 20

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool s_ok;
static hal_touch_t s_last;
static int64_t s_last_read_us;
static int64_t s_last_frame_us; /* last ready frame: no frame for a long time while pressed counts as a release */
static volatile int64_t s_isr_us;

static esp_err_t gt_rd(uint16_t reg, uint8_t *d, size_t n) {
    uint8_t r[2] = {(uint8_t)(reg >> 8), (uint8_t)reg};
    return i2c_master_transmit_receive(s_dev, r, 2, d, n, GT_TIMEOUT_MS);
}

static esp_err_t gt_wr8(uint16_t reg, uint8_t v) {
    uint8_t b[3] = {(uint8_t)(reg >> 8), (uint8_t)reg, v};
    return i2c_master_transmit(s_dev, b, 3, GT_TIMEOUT_MS);
}

static void out_pin(int pin, int lvl) {
    gpio_set_level((gpio_num_t)pin, lvl);
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)pin, lvl);
}

/* Falling INT wakes the main loop (at most once per BOARD_TOUCH_POLL_MS; INT falls on every frame while a finger is down) */
static void IRAM_ATTR int_isr(void *arg) {
    (void)arg;
    int64_t now = esp_timer_get_time();
    if (now - s_isr_us < (int64_t)BOARD_TOUCH_POLL_MS * 1000 || s_main_task == NULL) {
        return;
    }
    s_isr_us = now;
    BaseType_t w = pdFALSE;
    vTaskNotifyGiveFromISR(s_main_task, &w);
    if (w) {
        portYIELD_FROM_ISR();
    }
}

esp_err_t esp32s3_touch_init(void) {
    static const int pins[] = {BOARD_TOUCH_EN_GPIO, BOARD_TOUCH_RST_GPIO, BOARD_TOUCH_INT_GPIO};
    for (unsigned i = 0; i < sizeof pins / sizeof pins[0]; i++) {
        (void)gpio_hold_dis((gpio_num_t)pins[i]); /* held in deep sleep (board_sleep_hold): release before starting */
    }
    /* Start with RST and INT low while the chip is off, then power it on, so the unpowered chip is not fed through the signal lines */
    out_pin(BOARD_TOUCH_RST_GPIO, 0);
    out_pin(BOARD_TOUCH_INT_GPIO, 0);
    out_pin(BOARD_TOUCH_EN_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(BOARD_TOUCH_POWER_MS));
    /* Reset: raising RST while INT is low selects 0x5D. Hold INT 60 ms longer, then release it (the chip drives it afterwards) */
    vTaskDelay(pdMS_TO_TICKS(11));
    gpio_set_level((gpio_num_t)BOARD_TOUCH_RST_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(60));
    gpio_set_direction((gpio_num_t)BOARD_TOUCH_INT_GPIO, GPIO_MODE_INPUT);
    gpio_set_pull_mode((gpio_num_t)BOARD_TOUCH_INT_GPIO, GPIO_PULLUP_ONLY);
    vTaskDelay(pdMS_TO_TICKS(50));

    i2c_master_bus_config_t bc = {.i2c_port = BOARD_TOUCH_I2C_PORT, .sda_io_num = BOARD_TOUCH_SDA_GPIO,
                                  .scl_io_num = BOARD_TOUCH_SCL_GPIO, .clk_source = I2C_CLK_SRC_DEFAULT,
                                  .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true};
    esp_err_t e = i2c_new_master_bus(&bc, &s_bus);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus failed %s", esp_err_to_name(e));
        return e;
    }
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = BOARD_TOUCH_I2C_ADDR,
                              .scl_speed_hz = GT_I2C_HZ};
    e = i2c_master_bus_add_device(s_bus, &dc, &s_dev);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "I2C device failed %s - continuing without touch", esp_err_to_name(e));
        (void)i2c_del_master_bus(s_bus);
        s_bus = NULL;
        return e;
    }
    uint8_t id[4] = {0};
    e = gt_rd(GT_REG_PRODUCT, id, sizeof id);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "GT911 not responding (0x%02X) %s - continuing without touch", BOARD_TOUCH_I2C_ADDR, esp_err_to_name(e));
        (void)i2c_master_bus_rm_device(s_dev);
        (void)i2c_del_master_bus(s_bus);
        s_dev = NULL;
        s_bus = NULL;
        return e;
    }
    (void)gt_wr8(GT_REG_STATUS, 0);
    gpio_set_intr_type((gpio_num_t)BOARD_TOUCH_INT_GPIO, GPIO_INTR_NEGEDGE);
    e = gpio_install_isr_service(0);
    if (e == ESP_OK || e == ESP_ERR_INVALID_STATE) e = gpio_isr_handler_add((gpio_num_t)BOARD_TOUCH_INT_GPIO, int_isr, NULL);
    if (e != ESP_OK) /* touch still works by polling; only the bring-up loop's early wake is lost */
        ESP_LOGW(TAG, "touch INT handler failed %s", esp_err_to_name(e));
    s_ok = true;
    ESP_LOGI(TAG, "GT911 id='%c%c%c%c' 0x%02X", id[0] ? id[0] : '.', id[1] ? id[1] : '.', id[2] ? id[2] : '.',
             id[3] ? id[3] : '.', BOARD_TOUCH_I2C_ADDR);
    return ESP_OK;
}

/* raw (chip orientation) to logical (board screen) */
static void map_xy(int rx, int ry, int16_t *x, int16_t *y) {
    int u = BOARD_TOUCH_SWAP_XY ? ry : rx, v = BOARD_TOUCH_SWAP_XY ? rx : ry;
    int uw = BOARD_TOUCH_SWAP_XY ? BOARD_TOUCH_RAW_H : BOARD_TOUCH_RAW_W;
    int vh = BOARD_TOUCH_SWAP_XY ? BOARD_TOUCH_RAW_W : BOARD_TOUCH_RAW_H;
    if (BOARD_TOUCH_INVERT_X) {
        u = uw - 1 - u;
    }
    if (BOARD_TOUCH_INVERT_Y) {
        v = vh - 1 - v;
    }
    int lx = u * BOARD_FB_W / uw, ly = v * BOARD_FB_H / vh;
    *x = (int16_t)(lx < 0 ? 0 : lx >= BOARD_FB_W ? BOARD_FB_W - 1 : lx);
    *y = (int16_t)(ly < 0 ? 0 : ly >= BOARD_FB_H ? BOARD_FB_H - 1 : ly);
}

hal_err_t hal_touch_read(hal_touch_t *out) {
    if (out == NULL) {
        return HAL_ERR_INVAL;
    }
    if (!s_ok) {
        return HAL_ERR_NOTSUP;
    }
    int64_t now = esp_timer_get_time();
    if (now - s_last_read_us < (int64_t)BOARD_TOUCH_POLL_MS * 1000) {
        *out = s_last;
        return HAL_OK;
    }
    s_last_read_us = now;
    uint8_t st = 0;
    if (gt_rd(GT_REG_STATUS, &st, 1) != ESP_OK) {
        return HAL_ERR_IO;
    }
    if (!(st & 0x80) && s_last.down && now - s_last_frame_us > (int64_t)BOARD_TOUCH_STALE_MS * 1000) {
        s_last.down = false; /* while touched the chip emits a frame every 10 ms; none for a long time means the release frame was missed */
    }
    if (st & 0x80) {
        s_last_frame_us = now;
        int n = st & 0x0F;
        if (n > 0) {
            uint8_t p[8];
            if (gt_rd(GT_REG_POINT1, p, sizeof p) != ESP_OK) {
                (void)gt_wr8(GT_REG_STATUS, 0);
                return HAL_ERR_IO;
            }
            s_last.down = true;
            map_xy(p[1] | (p[2] << 8), p[3] | (p[4] << 8), &s_last.x, &s_last.y);
            s_last.size = (uint16_t)(p[5] | (p[6] << 8));
        } else {
            s_last.down = false;
        }
        (void)gt_wr8(GT_REG_STATUS, 0); /* writing 0 lets the chip fill the next frame */
    }
    *out = s_last;
    return HAL_OK;
}

#endif /* BOARD_HAS_TOUCH */
