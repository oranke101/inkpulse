/* Shared I2C0 bus; see i2c0.h. Only app_main's task calls it (boot), so no lock. */
#include "i2c0.h"

#include <stddef.h>

#include "board.h"
#include "esp_log.h"

static const char *TAG = "i2c0";
static i2c_master_bus_handle_t s_bus;

esp_err_t board_i2c0(i2c_master_bus_handle_t *out) {
    if (s_bus == NULL) {
        i2c_master_bus_config_t bc = {.i2c_port = BOARD_I2C0_PORT, .sda_io_num = BOARD_I2C_SDA, .scl_io_num = BOARD_I2C_SCL,
                                      .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                      .flags.enable_internal_pullup = true};
        esp_err_t e = i2c_new_master_bus(&bc, &s_bus);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "bus failed %s", esp_err_to_name(e));
            s_bus = NULL;
            *out = NULL;
            return e;
        }
    }
    *out = s_bus;
    return ESP_OK;
}
