#pragma once

/* Start screen of the combined firmware: one row per game, each with a PLAY and a DEMO box (D32), and a SOUND ON/OFF box
 * (buzzer_set_muted; not stored). A touch on a box picks it; UP moves the highlight to the next box, DOWN starts the
 * highlighted one. The SOUND box switches the sound and stays on the screen. A finger or button already down when the
 * screen appears does not count. With no choice in timeout_ms (counted from the last UP) it returns -1 (the caller starts the attract mode);
 * timeout_ms 0 waits for a choice however long it takes. */

#include <stdint.h>

/* rows: the games' names (≤ 3); the boxes are numbered row × 2 + column (0 = PLAY, 1 = DEMO). first = box highlighted
 * at the start. Draws into fb (FB_SIZE) and presents it in full (request a clean first for a FULL), then turns on the
 * driver's game mode and the game scan shape (D35). */
int menu_grid(const char *const *rows, int n_rows, int first, uint32_t timeout_ms, uint8_t *fb);
