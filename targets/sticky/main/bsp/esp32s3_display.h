#ifndef BSP_ESP32S3_DISPLAY_H
#define BSP_ESP32S3_DISPLAY_H

/* Display calls used by the apps, beyond the hal_display_* operations of src/hal/display.h. Implemented by
 * ssd1677_display.c; panel policy stays inside this directory. */

#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

/* Initialize the SPI bus and the panel (controller init sequence). Returns an error on failure. */
esp_err_t esp32s3_display_init(void);

/* Wait until all issued transfers have finished (for measurement and observation; present itself returns without waiting). */
void esp32s3_display_wait_idle(void);

/* Wait until the last present is fully visible on the panel (before restart, sleep or power off). On the e-paper backend
 * wait_idle only covers the copy into the shadow buffer (immediate), so this waits until the refresh task has finished all
 * accumulated work (up to a few seconds). */
void esp32s3_display_wait_shown(void);

/* Just before deep sleep: wait for pending transfers, then freeze the panel pins (DC, SCK, MOSI, CS, RST) at their current
 * levels (kept through deep sleep). Nothing is drawn after this; the next esp32s3_display_init releases the hold. */
void esp32s3_display_hold_pins(void);

#endif /* BSP_ESP32S3_DISPLAY_H */
