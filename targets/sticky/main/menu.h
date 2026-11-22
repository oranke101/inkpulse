#pragma once

/* Start menu: n boxes side by side, each with a label and the button that picks it. Static screen: one full refresh,
 * nothing animates. A choice is a touch on a box or a button edge (a finger or button already down when the menu appears
 * does not choose); with no choice in timeout_ms, timeout_choice is taken. */

#include <stdint.h>

typedef struct {
    int n;                    /* boxes, left to right (1..4) */
    const char *const *label; /* n labels, big */
    const char *const *key;   /* n button names under the labels */
    const char *note;         /* a line under the boxes */
    uint32_t timeout_ms;
    int timeout_choice, up_choice, down_choice; /* what no choice, UP and DOWN pick */
} menu_t;

/* Draws the menu into fb (a FB_SIZE framebuffer), presents it in full and waits for a choice (the power button works).
 * Returns the chosen box's index. */
int menu_choose(const menu_t *m, uint8_t *fb);
