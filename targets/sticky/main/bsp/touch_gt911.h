#ifndef BSP_TOUCH_GT911_H
#define BSP_TOUCH_GT911_H

/* Initialization of the GT911 touch backend (touch_gt911.c); the common contract is src/hal/touch.h. app_main calls it once at
 * boot on boards with BOARD_HAS_TOUCH (blocks about 0.5 s: power-on, reset, 0x5D check). If it fails, hal_touch_read returns
 * NOTSUP (continue without touch). */

#include "esp_err.h"

esp_err_t esp32s3_touch_init(void);

#endif /* BSP_TOUCH_GT911_H */
