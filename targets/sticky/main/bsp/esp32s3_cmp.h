/* esp32s3_cmp.h: ascending uint32_t comparison for qsort, shared by the diagnostics that sort for medians and percentiles. */
#pragma once

#include <stdint.h>

static inline int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}
