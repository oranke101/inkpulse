#ifndef BSP_ESP32S3_DISPLAY_H
#define BSP_ESP32S3_DISPLAY_H

/* Display backend contract for the target: the hal_display_* operations follow src/hal/display.h. The implementation (SSD1677
 * e-paper) lives in ssd1677_display.c; panel policy stays inside this directory. */

#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

/* Initialize the SPI bus and the panel (controller init sequence). Returns an error on failure. */
esp_err_t esp32s3_display_init(void);

/* Is the next hal_display_present a wide change? Set once and consumed by that present; a present that did not go through this
 * function (boot, deep-sleep picture) is treated as not wide. On e-paper a wide change selects the factory partial refresh. */
void esp32s3_display_vsync_next(bool wide);

/* Wait until all issued transfers have finished (for measurement and observation; present itself returns without waiting). */
void esp32s3_display_wait_idle(void);

/* Wait until the last present is fully visible on the panel (before restart, sleep or power off). On the e-paper backend
 * wait_idle only covers the copy into the shadow buffer (immediate), so this waits until the refresh task has finished all
 * accumulated work (up to a few seconds). */
void esp32s3_display_wait_shown(void);

/* Panel power mode request: true = low-power mode, false = normal. Nothing is sent if the value is unchanged. Drawing still
 * works in low-power mode. Normal mode right after initialization. */
void esp32s3_display_set_lpm(bool lpm);
bool esp32s3_display_lpm(void);

/* Panel inversion: true = the whole screen is shown inverted, false = normal. Only a change triggers work; the framebuffer is
 * untouched. Always turned off before deep sleep (esp32s3_display_hold_pins). */
void esp32s3_display_set_invert(bool on);

/* Just before deep sleep: wait for pending transfers, then freeze the panel pins (DC, SCK, MOSI, CS, RST) at their current
 * levels (kept through deep sleep). Nothing is drawn after this; the next esp32s3_display_init releases the hold. */
void esp32s3_display_hold_pins(void);

/* Measurement byproducts (main logs them). Task/ISR sharing relies on u32 atomicity. */
typedef struct {
    uint32_t last_xfer_us; /* last transfer, issue to completion (including queue wait) */
    uint32_t color_tx;     /* total transactions issued */
    uint32_t done_tx;      /* total transactions completed */
    uint32_t errors;       /* total SPI transfer errors */
    /* Phases of the last present, all in microseconds; phases not taken are 0 */
    uint32_t convert_us;   /* total time of the pure conversion */
    uint32_t pipe_us;      /* whole chunk pipeline (leading conversion, buffer wait, conversion, queueing) */
    uint32_t cmd_us;       /* sending the address and write commands */
    uint32_t te_wait_us;   /* waiting for the tearing-effect (V-blank) signal */
    uint32_t te_late_us;   /* wake-up time after the TE wait minus the TE ISR edge time (wake-up latency) */
    uint32_t done_late_us; /* wake-up time after the completion wait (wait_idle) minus the completion ISR time */
} esp32s3_display_stats_t;

void esp32s3_display_get_stats(esp32s3_display_stats_t *out);

#endif /* BSP_ESP32S3_DISPLAY_H */
