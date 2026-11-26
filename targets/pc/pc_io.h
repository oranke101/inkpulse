/* pc_io.h — pure helpers of the PC frontends (no SDL): square-wave beeps, how presses reach the game, image files. */
#ifndef INKPULSE_PC_IO_H
#define INKPULSE_PC_IO_H

#include <stdbool.h>
#include <stdint.h>

#include "game.h"

#define PC_AUDIO_RATE 22050

/* n samples of a square wave at hz (0 = silence), amplitude ±amp. *phase carries the position between calls (start at 0),
 * so the pitch is exact even when a period is not a whole number of samples. */
void pc_square(int16_t *buf, int n, int hz, int16_t amp, uint32_t *phase);

/* Presses from the keyboard or mouse, handed to the next game tick. */
typedef struct {
    bool launch, pause, fire;
} pc_press_t;

/* Space or click: fire while the shooter is active in play, else launch / resume / restart. */
void pc_press_action(pc_press_t *p, const game_t *g);
/* P. */
void pc_press_pause(pc_press_t *p, const game_t *g);
/* Copy the presses into the input for the next tick of g and clear them. */
void pc_press_take(pc_press_t *p, const game_t *g, game_input_t *in);

/* Write a 1bpp framebuffer (FB layout) as a binary PBM. false (with perror) if the file cannot be written. */
bool pc_write_pbm(const char *path, const uint8_t *fb);

#endif
