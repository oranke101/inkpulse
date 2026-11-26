/* Tilt mapping — see tilt.h. */
#include "tilt.h"

#include <string.h>

void tilt_init(tilt_t *t) { memset(t, 0, sizeof *t); }

void tilt_zero(tilt_t *t) {
    if (!t->have) {
        t->zero_pending = true;
        return;
    }
    for (int i = 0; i < 3; i++) t->level[i] = t->f[i];
}

void tilt_feed(tilt_t *t, int16_t gx, int16_t gy, int16_t gz, uint32_t dt_ms) {
    /* 64-bit: three int16 squares can pass INT32_MAX (3 * 32768^2). */
    const int64_t m2 = (int64_t)gx * gx + (int64_t)gy * gy + (int64_t)gz * gz;
    const bool jolt = m2 < (int64_t)TILT_JOLT_LO_MG * TILT_JOLT_LO_MG || m2 > (int64_t)TILT_JOLT_HI_MG * TILT_JOLT_HI_MG;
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
    const int32_t in[3] = {(int32_t)gx * TILT_SCALE, (int32_t)gy * TILT_SCALE, (int32_t)gz * TILT_SCALE};
    if (!t->have) {
        for (int i = 0; i < 3; i++) t->f[i] = in[i];
        t->have = true;
        if (t->zero_pending) {
            t->zero_pending = false;
            tilt_zero(t);
        }
        return;
    }
    if (dt_ms > 1000) dt_ms = 1000; /* a long gap: the new sample nearly replaces the old */
    for (int i = 0; i < 3; i++) t->f[i] += (in[i] - t->f[i]) * (int32_t)dt_ms / (TILT_TAU_MS + (int32_t)dt_ms);
}

static uint32_t isqrt64(uint64_t v) {
    uint64_t r = 0, bit = 1ull << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

/* Pitch as 1000 × sin(angle from level to now about the x axis), in 1/TILT_SCALE mg: the cross product of the level and
 * current (y, z) over their lengths. Positive = bottom edge down. 0 while either (y, z) is too short (unit on its side). */
static int32_t pitch(const tilt_t *t) {
    const int64_t ly = t->level[1], lz = t->level[2], fy = t->f[1], fz = t->f[2];
    const int64_t nl = isqrt64((uint64_t)(ly * ly + lz * lz)), nf = isqrt64((uint64_t)(fy * fy + fz * fz));
    const int64_t min = 300 * TILT_SCALE;
    if (nl < min || nf < min) return 0;
    return (int32_t)((ly * fz - lz * fy) * 1000 * TILT_SCALE / (nl * nf));
}

int16_t tilt_rate(const tilt_t *t, int axis) {
    if (!t->have || axis < 0 || axis > 1) return 0;
    int32_t d = axis == 0 ? t->f[0] - t->level[0] : pitch(t);
    const bool neg = d < 0;
    if (neg) d = -d;
    d -= TILT_DEAD_MG * TILT_SCALE;
    if (d <= 0) return 0;
    int32_t r = d * 1000 / ((TILT_FULL_MG - TILT_DEAD_MG) * TILT_SCALE);
    if (r > 1000) r = 1000;
    return (int16_t)(neg ? -r : r);
}
