#pragma once

/* The still notice shown instead of the games on an SSD2677 panel controller (D48). Plain C on the game's framebuffer
 * (tests/test_game_fb.c checks the layout); notice_run in common.c shows it on the device. */

#include <stdint.h>

typedef struct {
    int y;     /* top of the line */
    int scale; /* font scale (glyph 5x7 × scale) */
    const char *text;
} notice_line_t;

const notice_line_t *notice_lines(int *n);
/* Clears fb and draws every line centred. */
void notice_draw(uint8_t *fb);
