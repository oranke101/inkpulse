/* util.h — small integer helpers shared by the game cores (pure C, no target headers). Header-only, so the cores that
 * link inkpulse_game get them without extra symbols. */
#ifndef INKPULSE_UTIL_H
#define INKPULSE_UTIL_H

#include <stdint.h>

/* Xorshift32 step: advances *s and returns the new value. *s must not be 0. Replays depend on this exact sequence. */
static inline uint32_t xorshift32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

/* One FNV-1a round over the four bytes of v, low byte first (start from 2166136261u). The state hashes use it. */
static inline uint32_t fnv_mix(uint32_t h, uint32_t v) {
    for (int i = 0; i < 4; i++, v >>= 8) h = (h ^ (v & 0xFFu)) * 16777619u;
    return h;
}

/* floor(sqrt(v)). */
static inline uint32_t isqrt64(uint64_t v) {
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

/* Clamp to -1000..1000 (tilt and stick rates). */
static inline int clamp1000(int v) { return v > 1000 ? 1000 : v < -1000 ? -1000 : v; }

#endif
