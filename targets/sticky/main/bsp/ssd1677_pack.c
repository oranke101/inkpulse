/* SSD1677 pure conversion: see ssd1677_pack.h. Compiled into the PC test tests/test_epd_scan.c. */
#include "ssd1677_pack.h"

#include <string.h>

/* Byte to double-width 16-bit table (256 x 2 B = 512 B). Filled on first use: only the refresh task calls it and the PC tests are single-threaded, so there is no race. */
static uint16_t s_expand[256];
static bool s_expand_ok;

static void expand_init(void) {
    for (int v = 0; v < 256; v++) {
        uint16_t w = 0;
        for (int i = 0; i < 8; i++)
            if (v & (0x80 >> i)) w |= (uint16_t)(3u << (14 - 2 * i));
        s_expand[v] = w;
    }
    s_expand_ok = true;
}

uint16_t ssd1677_expand_byte(uint8_t v) {
    if (!s_expand_ok) expand_init();
    return s_expand[v];
}

bool ssd1677_pack_rows(const uint8_t *src, size_t src_stride, int ly0, int ly1, bool invert, uint8_t *out) {
    if (src == NULL || out == NULL || src_stride < SSD1677_LWB || ly0 < 0 || ly1 > SSD1677_LH || ly0 >= ly1) return false;
    if (!s_expand_ok) expand_init();
    const uint16_t flip = invert ? 0x0000 : 0xFFFF; /* ink 1 -> panel 0 (black); kept as is when inverted */
    for (int ly = ly0; ly < ly1; ly++) {
        const uint8_t *s = src + (size_t)ly * src_stride;
        uint8_t *d0 = out + (size_t)(ly - ly0) * 2 * SSD1677_WB;
        for (int b = 0; b < SSD1677_LWB; b++) {
            uint16_t w = (uint16_t)(s_expand[s[b]] ^ flip);
            d0[2 * b] = (uint8_t)(w >> 8);
            d0[2 * b + 1] = (uint8_t)w;
        }
        memcpy(d0 + SSD1677_WB, d0, SSD1677_WB); /* vertical doubling: two identical rows */
    }
    return true;
}

bool ssd1677_window(int y, int h, ssd1677_window_t *w) { return ssd1677_window_x(y, h, 0, SSD1677_WB, w); }

bool ssd1677_window_x(int y, int h, int xb, int nb, ssd1677_window_t *w) {
    if (w == NULL || y < 0 || h < 1 || y + h > SSD1677_H || xb < 0 || nb < 1 || xb + nb > SSD1677_WB) return false;
    /* Panel RAM runs Y bottom to top (data entry 0x01, Y decreasing): screen rows y..y+h-1 = RAM rows (H-y-h)..(H-y-1), the counter starts at the top end */
    const int yw = SSD1677_H - y - h;
    const int top = yw + h - 1;
    const int x0 = 8 * xb, x1 = 8 * (xb + nb) - 1; /* X increasing: the counter starts at the left end */
    w->x_range[0] = (uint8_t)(x0 & 0xFF);
    w->x_range[1] = (uint8_t)(x0 >> 8);
    w->x_range[2] = (uint8_t)(x1 & 0xFF);
    w->x_range[3] = (uint8_t)(x1 >> 8);
    w->y_range[0] = (uint8_t)(top & 0xFF);
    w->y_range[1] = (uint8_t)(top >> 8);
    w->y_range[2] = (uint8_t)(yw & 0xFF);
    w->y_range[3] = (uint8_t)(yw >> 8);
    w->x_count[0] = (uint8_t)(x0 & 0xFF);
    w->x_count[1] = (uint8_t)(x0 >> 8);
    w->y_count[0] = (uint8_t)(top & 0xFF);
    w->y_count[1] = (uint8_t)(top >> 8);
    return true;
}

void ssd1677_du_lut(uint8_t lut[SSD1677_LUT_LEN], uint8_t frames, uint8_t fr) {
    memset(lut, 0, SSD1677_LUT_LEN);
    lut[10] = 0x80;   /* LUT1 black to white: phase A = VSL */
    lut[20] = 0x40;   /* LUT2 white to black: phase A = VSH1 */
    lut[50] = frames; /* group 0 TP A (frame count) */
    memset(lut + 100, fr, 5); /* frame rate (all 5 bytes) */
}

ssd1677_chip_t ssd1677_chip_from_busy(const uint8_t *idle_samples, size_t n) {
    if (idle_samples == NULL || n == 0) return SSD1677_CHIP_UNKNOWN;
    size_t ones = 0;
    for (size_t i = 0; i < n; i++) ones += idle_samples[i] != 0;
    if (ones == 0) return SSD1677_CHIP_SSD1677;
    if (ones == n) return SSD1677_CHIP_SSD2677;
    return SSD1677_CHIP_UNKNOWN;
}

const char *ssd1677_chip_name(ssd1677_chip_t c) {
    switch (c) {
    case SSD1677_CHIP_SSD1677: return "SSD1677";
    case SSD1677_CHIP_SSD2677: return "SSD2677";
    default: return "?";
    }
}

bool ssd1677_chip_runs_scans(ssd1677_chip_t c) { return c != SSD1677_CHIP_SSD2677; }
