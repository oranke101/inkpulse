#ifndef SRC_HAL_DISPLAY_H
#define SRC_HAL_DISPLAY_H

/* Display interface.
 *
 * - Resolution independent: width/height are queried at run time, not interface constants.
 * - Backends: SDL (targets/pc) and the SSD1677 e-paper (targets/sticky).
 * - One instance per target, no handle. Creation and initialization belong to the backend; this header only declares the
 *   operations.
 *
 * Framebuffer contract: linear 1bpp, 8 pixels per byte horizontally, MSB first (leftmost pixel = most significant bit),
 * row-major, stride = (width + 7) / 8. 1 = ink (black), 0 = background. The caller owns the buffer. */

#include "hal/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Screen width and height in pixels. */
int hal_display_width(void);
int hal_display_height(void);

/* Show fb on the screen. dirty is an array of n changed rectangles (in pixels, any order allowed); n == 0 means draw the whole
 * screen. A backend may expand and merge them to its chip's grid before sending (an implementation detail); the SDL backend
 * ignores dirty and draws everything. Returns immediately (asynchronous write queue; never poll for the refresh to complete).
 * After present returns the backend does not touch fb again (it copies what it needs). */
hal_err_t hal_display_present(const uint8_t *fb, const hal_rect_t *dirty, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* SRC_HAL_DISPLAY_H */
