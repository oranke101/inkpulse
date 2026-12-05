#pragma once

/* Shared by the device apps (bring-up, soak, game, load): framebuffer, drawing, buttons, power off. */

#include <stdbool.h>
#include <stdint.h>

#include "board.h"

#include "fb.h" /* the game's 400×240 1bpp framebuffer layout (src/game) — the same as the board's logical screen */
_Static_assert(FB_W == BOARD_FB_W && FB_H == BOARD_FB_H, "game framebuffer must match the board's logical screen");
#define LOOP_MS 20
#define POWER_HOLD_MS 2000

/* Game scan shape (decided 2026-11-21, plan §10 shape A/B): 2 frames × 6 pulses — no grey where black turns white,
 * ~17.8 scans/s, full dark ~0.39 s. The driver's default stays 2 × 4. Applied with esp32s3_display_set_scan_shape(). */
#define GAME_SCAN_FRAMES 2
#define GAME_SCAN_PULSES 6

extern uint8_t g_fb[FB_SIZE]; /* 1 = ink, MSB = leftmost pixel */

static inline void fill_rect(int x, int y, int w, int h, bool ink) { fb_fill_rect(g_fb, x, y, w, h, ink); }
void present_rect(int x, int y, int w, int h);
void present_all(void);

void buttons_init(void);
bool btn_pressed(int gpio);

/* Call every loop: powers off after POWER_HOLD_MS of holding the power button (does not return then). */
void power_button_poll(void);

/* D48: on a panel controller without per-pixel scans (SSD2677), show the still notice (notice.c) and wait for power off.
 * Does not return. */
void notice_run(void);

/* The apps (one per build, main/CMakeLists.txt INKPULSE_APP). */
void bringup_run(void);
void soak_run(void);
void game_run(void);
void load_run(void); /* -DINKPULSE_APP=load: display load test for a second game (load_app.c) */
