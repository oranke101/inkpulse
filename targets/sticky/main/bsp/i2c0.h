#pragma once

/* The board's I2C0 bus (BOARD_I2C_SDA/SCL: RTC, accelerometer, fuel gauge, temperature sensor), opened once and shared. */

#include "driver/i2c_master.h"
#include "esp_err.h"

/* Opens the bus on the first call and returns it in *out; later calls return the same handle. On failure *out is NULL. */
esp_err_t board_i2c0(i2c_master_bus_handle_t *out);
