/* Tilt mapping — see tilt.h. */
#include "tilt.h"

#include <string.h>

void tilt_init(tilt_t *t) { memset(t, 0, sizeof *t); }

void tilt_zero(tilt_t *t) {
    if (!t->have) {
        t->zero_pending = true;
        return;
    }
    t->level[0] = t->f[0];
    t->level[1] = t->f[1];
}

void tilt_feed(tilt_t *t, int16_t gx, int16_t gy, int16_t gz, uint32_t dt_ms) {
    const int32_t m2 = (int32_t)gx * gx + (int32_t)gy * gy + (int32_t)gz * gz;
    const bool jolt = m2 < (int32_t)TILT_JOLT_LO_MG * TILT_JOLT_LO_MG || m2 > (int32_t)TILT_JOLT_HI_MG * TILT_JOLT_HI_MG;
    if (jolt) {
        t->hold_ms = TILT_JOLT_HOLD_MS;
        t->n_dropped++;
        return;
    }
    if (t->hold_ms > 0) {
        t->hold_ms = dt_ms >= t->hold_ms ? 0 : t->hold_ms - dt_ms;
        t->n_dropped++;
        return;
    }
    const int32_t in[2] = {(int32_t)gx * TILT_SCALE, (int32_t)gy * TILT_SCALE};
    if (!t->have) {
        t->f[0] = in[0];
        t->f[1] = in[1];
        t->have = true;
        if (t->zero_pending) {
            t->zero_pending = false;
            tilt_zero(t);
        }
        return;
    }
    if (dt_ms > 1000) dt_ms = 1000; /* a long gap: the new sample nearly replaces the old */
    for (int i = 0; i < 2; i++) t->f[i] += (in[i] - t->f[i]) * (int32_t)dt_ms / (TILT_TAU_MS + (int32_t)dt_ms);
}

int16_t tilt_rate(const tilt_t *t, int axis) {
    if (!t->have || axis < 0 || axis > 1) return 0;
    int32_t d = t->f[axis] - t->level[axis];
    const bool neg = d < 0;
    if (neg) d = -d;
    d -= TILT_DEAD_MG * TILT_SCALE;
    if (d <= 0) return 0;
    int32_t r = d * 1000 / ((TILT_FULL_MG - TILT_DEAD_MG) * TILT_SCALE);
    if (r > 1000) r = 1000;
    return (int16_t)(neg ? -r : r);
}
