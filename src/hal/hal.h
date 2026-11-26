#ifndef SRC_HAL_HAL_H
#define SRC_HAL_HAL_H

/* Types shared by the hardware abstraction headers (display, touch, accel). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HAL_OK = 0,
    HAL_ERR_IO,     /* read or write failed */
    HAL_ERR_NOENT,  /* no such item */
    HAL_ERR_NOMEM,
    HAL_ERR_INVAL,  /* bad argument or state */
    HAL_ERR_BUSY,   /* resource busy (queue full, ...) */
    HAL_ERR_NOTSUP, /* not supported by this backend */
    HAL_ERR_NOSPC,  /* out of space */
} hal_err_t;

/* Pixel rectangle; y grows downwards. */
typedef struct {
    int x, y, w, h;
} hal_rect_t;

#ifdef __cplusplus
}
#endif

#endif /* SRC_HAL_HAL_H */
