#pragma once

/* PCF8563 RTC on I2C0 (D47): this firmware does not keep time; it only makes sure the RTC cannot hold the unit on or turn
 * it on. */

/* Every boot, right after the power latch: logs Control_2 as found, then disarms alarms and timer and clears the flags
 * (pcf8563_clear.c). I2C errors are logged and the boot goes on. */
#include <stdbool.h>
bool rtc_pcf8563_clear(void); /* true when every write went through */
