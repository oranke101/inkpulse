/* LSM6DS3TR-C accelerometer backend (hal/accel.h), plan §14. Bus, address and axis map: BOARD_ACCEL_* in board.h.
 *
 * Registers: WHO_AM_I 0x0F (0x6A for this chip; the LSM6DSL reads the same and has the same accelerometer registers),
 * CTRL1_XL 0x10 (0x40 = 104 Hz, ±2 g; 0 = power-down), CTRL3_C 0x12 (0x44 = block data update + address
 * auto-increment), OUTX_L_XL 0x28..0x2D (x, y, z, little-endian, 0.061 mg per LSB at ±2 g). The gyro stays off (reset
 * default). I2C0 also carries the fuel gauge (0x55), RTC (0x51) and a temperature sensor (0x44), which this firmware
 * does not use. */
#include "accel_lsm6.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "hal/accel.h"

static const char *TAG = "accel";

#define REG_WHO_AM_I 0x0F
#define REG_CTRL1_XL 0x10
#define REG_CTRL3_C 0x12
#define REG_OUTX_L_XL 0x28
#define WHO_AM_I_VAL 0x6A
#define I2C_HZ 400000
#define TIMEOUT_MS 5 /* a stuck bus must not stall the 20 ms loop */

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool s_ok;

static esp_err_t rd(uint8_t reg, uint8_t *d, size_t n) { return i2c_master_transmit_receive(s_dev, &reg, 1, d, n, TIMEOUT_MS); }
static esp_err_t wr8(uint8_t reg, uint8_t v) {
    const uint8_t b[2] = {reg, v};
    return i2c_master_transmit(s_dev, b, 2, TIMEOUT_MS);
}

esp_err_t esp32s3_accel_init(void) {
    i2c_master_bus_config_t bc = {.i2c_port = BOARD_ACCEL_I2C_PORT, .sda_io_num = BOARD_I2C_SDA, .scl_io_num = BOARD_I2C_SCL,
                                  .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                  .flags.enable_internal_pullup = true};
    esp_err_t e = i2c_new_master_bus(&bc, &s_bus);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus failed %s", esp_err_to_name(e));
        return e;
    }
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = BOARD_ACCEL_I2C_ADDR,
                              .scl_speed_hz = I2C_HZ};
    e = i2c_master_bus_add_device(s_bus, &dc, &s_dev);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "I2C device failed %s - no tilt", esp_err_to_name(e));
        return e;
    }
    uint8_t id = 0;
    e = rd(REG_WHO_AM_I, &id, 1);
    if (e != ESP_OK || id != WHO_AM_I_VAL) {
        ESP_LOGE(TAG, "no accelerometer at 0x%02X (id 0x%02X, %s) - no tilt", BOARD_ACCEL_I2C_ADDR, id, esp_err_to_name(e));
        return e != ESP_OK ? e : ESP_ERR_NOT_FOUND;
    }
    e = wr8(REG_CTRL3_C, 0x44);
    if (e == ESP_OK) e = wr8(REG_CTRL1_XL, 0x40);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "setup failed %s - no tilt", esp_err_to_name(e));
        return e;
    }
    s_ok = true;
    ESP_LOGI(TAG, "LSM6DS3TR-C id 0x%02X at 0x%02X, 104 Hz ±2 g", id, BOARD_ACCEL_I2C_ADDR);
    return ESP_OK;
}

void esp32s3_accel_off(void) {
    if (s_ok) (void)wr8(REG_CTRL1_XL, 0);
}

static int16_t mg(const uint8_t *p) { return (int16_t)((int32_t)(int16_t)(p[0] | p[1] << 8) * 61 / 1000); }

hal_err_t hal_accel_read(hal_accel_t *out) {
    if (out == NULL) return HAL_ERR_INVAL;
    if (!s_ok) return HAL_ERR_NOTSUP;
    uint8_t d[6];
    if (rd(REG_OUTX_L_XL, d, sizeof d) != ESP_OK) return HAL_ERR_IO;
    const int16_t rx = mg(d), ry = mg(d + 2), rz = mg(d + 4);
    out->x = BOARD_ACCEL_SCREEN_X(rx, ry, rz);
    out->y = BOARD_ACCEL_SCREEN_Y(rx, ry, rz);
    out->z = BOARD_ACCEL_SCREEN_Z(rx, ry, rz);
    return HAL_OK;
}
