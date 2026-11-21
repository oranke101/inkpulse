/* esp32s3_uptime.h: milliseconds since boot (uint32_t, wraps about every 49.7 days). Used throughout the main component. */
#pragma once

#include <stdint.h>

#include "esp_timer.h"

/* Milliseconds since boot. Compare with unsigned subtraction so the wrap-around is harmless. */
static inline uint32_t uptime_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}
