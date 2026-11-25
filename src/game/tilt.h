#ifndef INKPULSE_TILT_H
#define INKPULSE_TILT_H

/* Tilt mapping (plan §14, D43): accelerometer samples in → a signed rate per screen axis out. Plain C, no target code.
 *
 * - Samples are gravity in mg in screen axes (x right, y down, z out of the screen), as hal/accel.h gives them.
 * - Gate: a sample whose size is far from 1 g (a tap, a button press, a knock) is dropped, and so are the samples of the
 *   next TILT_JOLT_HOLD_MS.
 * - Low-pass with time constant TILT_TAU_MS.
 * - tilt_zero() takes the current pose as level; before the first sample it takes the first one.
 * - tilt_rate(): offset from level, dead zone TILT_DEAD_MG → 0, full rate at TILT_FULL_MG, in permille (-1000..1000).
 *   Axis 0 (x) is the raw x offset. Axis 1 (y) is the angle turned about the screen's x axis, as 1000 × its sine (y and z
 *   together): held upright y is near 1 g and can hardly grow, so a raw y offset would be weak and one-sided. */

#include <stdbool.h>
#include <stdint.h>

#define TILT_TAU_MS 80
#define TILT_JOLT_LO_MG 750
#define TILT_JOLT_HI_MG 1250
#define TILT_JOLT_HOLD_MS 150
#define TILT_DEAD_MG 60  /* ~3.4 degrees */
#define TILT_FULL_MG 350 /* ~20 degrees */
#define TILT_SCALE 16    /* filter state in 1/16 mg */

typedef struct {
    int32_t f[3];       /* filtered x, y, z in 1/TILT_SCALE mg */
    int32_t level[3];   /* neutral x, y, z, same unit */
    bool have;          /* a sample has been taken */
    bool zero_pending;  /* tilt_zero() before the first sample */
    uint32_t hold_ms;   /* jolt hold left */
    uint32_t n_dropped; /* samples dropped by the gate (for the log) */
} tilt_t;

void tilt_init(tilt_t *t);
/* One sample, dt_ms since the previous one. */
void tilt_feed(tilt_t *t, int16_t gx, int16_t gy, int16_t gz, uint32_t dt_ms);
/* The current pose becomes level. */
void tilt_zero(tilt_t *t);
/* Rate for axis 0 (x, positive = right edge down) or 1 (y, positive = bottom edge down), -1000..1000. 0 without
 * samples. */
int16_t tilt_rate(const tilt_t *t, int axis);

#endif /* INKPULSE_TILT_H */
