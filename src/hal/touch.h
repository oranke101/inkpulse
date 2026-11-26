#ifndef SRC_HAL_TOUCH_H
#define SRC_HAL_TOUCH_H

/* Touch screen: an optional interface (like accel.h): a device that may be absent, so everything is wrapped in this one header.
 *
 * Seam: the core reads HAL_ERR_NOTSUP only as "there is no touch, do not ask again". It does not know the board. Chip code
 * lives only under targets/ (the GT911 driver in targets/sticky/main/bsp/touch_gt911.c; pins, address and rotation come
 * from the board header BOARD_TOUCH_*). The backend converts coordinates to the board's logical screen size
 * (hal_display_width/height); the core knows no raw coordinates or rotation.
 *
 * This reads state: each call returns the finger state the backend saw last. Press, release and tap detection are done by
 * the core. Timing contract: an I2C read can block for about 1 ms, so call only from the main loop tick (never overlapping the
 * refresh task). The backend thins out calls that are too frequent (GT911: 20 ms). Single-task use is assumed (no re-entrancy
 * protection).
 *
 * Backends: GT911 (targets/sticky), SDL left mouse button (pc). */

#include <stdbool.h>
#include <stdint.h>

#include "hal/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool down;     /* a finger is touching */
    int16_t x, y;  /* logical coordinates (meaningful only while down): 0 <= x < screen width, 0 <= y < screen height */
    uint16_t size; /* contact area (chip units, 0 = unknown, e.g. a mouse); used to filter thumbs at the edge */
} hal_touch_t;

/* Current finger state. HAL_OK: *out filled. HAL_ERR_NOTSUP: this board has no touch (permanent). HAL_ERR_IO: this read failed
 * (temporary; *out unchanged). HAL_ERR_INVAL: out is NULL. */
hal_err_t hal_touch_read(hal_touch_t *out);

#ifdef __cplusplus
}
#endif

#endif /* SRC_HAL_TOUCH_H */
