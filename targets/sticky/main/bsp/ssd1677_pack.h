#ifndef BSP_SSD1677_PACK_H
#define BSP_SSD1677_PACK_H

/* SSD1677 (reTerminal Sticky 3.97", 800x480) pure conversion: stretch the logical 400x240 screen (1bpp, 1 = ink) to 2x as panel
 * rows (1 = white), and build window addresses and the bytes of the own DU waveform. SPI and BUSY belong to ssd1677_display.c
 * (target); this file also compiles on the PC (tests/test_epd_scan.c links it). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SSD1677_W 800
#define SSD1677_H 480
#define SSD1677_WB (SSD1677_W / 8) /* 100 bytes per panel row */
#define SSD1677_SCALE 2
#define SSD1677_LW (SSD1677_W / SSD1677_SCALE) /* logical screen 400x240 */
#define SSD1677_LH (SSD1677_H / SSD1677_SCALE)
#define SSD1677_LWB (SSD1677_LW / 8)           /* 50 bytes per logical row */
#define SSD1677_LUT_LEN 105                    /* 0x32 waveform table (datasheet rev 1.0, section 6.7) */

/* Expand one byte (8 pixels, MSB = left) to 16 bits at double width: two bits per bit. */
uint16_t ssd1677_expand_byte(uint8_t v);

/* Write logical rows [ly0, ly1) as panel rows [2*ly0, 2*ly1) to out (SSD1677_WB bytes per row; out starts at the first row of
 * that window). src is the logical picture (1 = ink, row pitch src_stride >= SSD1677_LWB). Panel polarity is 1 = white, so the
 * bits are inverted by default; with invert (screen inversion setting) they are not. If the range is not 0 <= ly0 < ly1 <=
 * SSD1677_LH, nothing is written and the result is false. */
bool ssd1677_pack_rows(const uint8_t *src, size_t src_stride, int ly0, int ly1, bool invert, uint8_t *out);

/* Window address for panel rows [y, y+h) (data entry 0x11 = 0x01: X increasing, Y decreasing; the panel is mounted upside
 * down). Bytes for 0x44 (X start/end), 0x45 (Y start/end), 0x4E (X counter) and 0x4F (Y counter). False unless 0 <= y,
 * 1 <= h and y + h <= SSD1677_H. ssd1677_window covers the full width; ssd1677_window_x only panel bytes [xb, xb+nb) (X
 * addresses are in pixels: 8*xb .. 8*(xb+nb)-1), false unless also 0 <= xb, 1 <= nb and xb + nb <= SSD1677_WB. */
typedef struct {
    uint8_t x_range[4]; /* 0x44 */
    uint8_t y_range[4]; /* 0x45 */
    uint8_t x_count[2]; /* 0x4E */
    uint8_t y_count[2]; /* 0x4F */
} ssd1677_window_t;

bool ssd1677_window(int y, int h, ssd1677_window_t *w);
bool ssd1677_window_x(int y, int h, int xb, int nb, ssd1677_window_t *w);

/* Own DU waveform: only changing pixels are driven, in group 0 phase A for `frames` frames (black to white: VSL, white to black:
 * VSH1); unchanged pixels and VCOM are not driven. fr is the frame-rate byte (all 5 bytes; 0x22 = 50 Hz). Other bytes are 0. */
void ssd1677_du_lut(uint8_t lut[SSD1677_LUT_LEN], uint8_t frames, uint8_t fr);

#define SSD1677_DU_FRAMES 5    /* 5 frames at 50 Hz = 100 ms of drive, about 183 ms per refresh */
#define SSD1677_DU_FR 0x22     /* 50Hz */

/* Chip detection: BUSY idle polarity after reset. The SSD1677 idles LOW, the SSD2677 (UltraChip) HIGH. Neither (fluctuating) gives
 * UNKNOWN. */
typedef enum { SSD1677_CHIP_SSD1677 = 0, SSD1677_CHIP_SSD2677, SSD1677_CHIP_UNKNOWN } ssd1677_chip_t;

ssd1677_chip_t ssd1677_chip_from_busy(const uint8_t *idle_samples, size_t n);
const char *ssd1677_chip_name(ssd1677_chip_t c);
/* Whether the games may run on this chip (D48): not on the SSD2677 (no waveform write, so no per-pixel scans). UNKNOWN counts
 * as the SSD1677 — the driver assumes it too, and an SSD2677's BUSY idles steadily HIGH. */
bool ssd1677_chip_runs_scans(ssd1677_chip_t c);

#endif /* BSP_SSD1677_PACK_H */
