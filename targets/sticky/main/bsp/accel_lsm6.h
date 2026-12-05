#pragma once

/* LSM6DS3TR-C accelerometer backend (hal/accel.h) on I2C0. */

#include "esp_err.h"

/* Once at boot: on the shared I2C0 bus (i2c0.h), checks WHO_AM_I, turns the accelerometer on (104 Hz, ±2 g). On failure the HAL reports
 * NOTSUP and the games play without tilt. */
esp_err_t esp32s3_accel_init(void);
/* Before power-off / deep sleep: accelerometer to power-down. Harmless if init failed. */
void esp32s3_accel_off(void);
