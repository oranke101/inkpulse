#ifndef SRC_HAL_ACCEL_H
#define SRC_HAL_ACCEL_H

/* Accelerometer: an optional interface (like touch.h); a board may have none.
 *
 * Seam: gravity in mg in the board's logical screen axes — x right, y down, z out of the screen (a unit standing upright
 * reads y ≈ +1000, one lying face up z ≈ −1000). The backend maps the
 * chip's axes (board header BOARD_ACCEL_*); the core knows no chip axes. Mapping to game input: src/game/tilt.h.
 *
 * Timing contract: a read is one short I2C transaction (well under 1 ms at 400 kHz); call only from the main loop.
 * Single-task use. Backends: LSM6DS3TR-C (targets/sticky). */

#include <stdint.h>

#include "hal/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t x, y, z; /* mg */
} hal_accel_t;

/* HAL_OK: *out filled. HAL_ERR_NOTSUP: no accelerometer (permanent, don't ask again). HAL_ERR_IO: this read failed
 * (temporary; *out unchanged). HAL_ERR_INVAL: out is NULL. */
hal_err_t hal_accel_read(hal_accel_t *out);

#ifdef __cplusplus
}
#endif

#endif /* SRC_HAL_ACCEL_H */
