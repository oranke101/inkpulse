/* pc_sdl.h — what the three SDL3 frontends share: the window, sound, e-ink simulator, fixed-tick clock and the keys and
 * options that mean the same in every game.
 *
 * Keys handled here: E = simulator on/off, 1 / 2 = 9 / 18 scans/s, M = mute, Esc = quit.
 * Options handled here: --sim / --raw (simulator on / off), --scans N, --pulses P (default 6 = the game's 2 × 6 shape),
 * -v (log events), --frames N (quit after N frames; for smoke tests).
 *
 * A frame:  n = pc_sdl_due(a, tick_ns);  n times { step the game; play its sounds with pc_sdl_play; render into a->fb if
 * a->sim_on; pc_sdl_tick(a, tick_ns, quiet) }  then render into a->fb if !a->sim_on, and pc_sdl_frame_end(). */
#ifndef INKPULSE_PC_SDL_H
#define INKPULSE_PC_SDL_H

#include <SDL3/SDL.h>

#include <stdbool.h>
#include <stdint.h>

#include "eink_sim.h"
#include "fb.h"
#include "sfx.h"

typedef struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    SDL_AudioStream *audio;
    bool muted, verbose, sim_on;
    uint32_t phase; /* square-wave phase, carried from beep to beep */
    int scans_per_s, pulses;
    long max_frames, frames;
    uint64_t t0, sim_ns, now, last_title; /* ns; sim_ns = game time simulated so far */
    bool drop_time, was_quiet;
    uint8_t fb[FB_SIZE]; /* the game renders here */
    eink_sim_t sim;
    uint32_t pixels[FB_W * FB_H];
} pc_sdl_t;

/* Defaults: 18 scans/s, 6 pulses, simulator as given, no frame limit. */
void pc_sdl_defaults(pc_sdl_t *a, bool sim_on);
/* Parses argv[*i] (and its value) if it is a shared option: returns true and advances *i past a value. */
bool pc_sdl_option(pc_sdl_t *a, int argc, char **argv, int *i);
/* Window (400×240 scaled 3×), renderer, texture and sound (optional). false with a message if the window fails. */
bool pc_sdl_open(pc_sdl_t *a, const char *title);
/* After the first render into a->fb: starts the simulator with that picture as the clean panel. */
void pc_sdl_start(pc_sdl_t *a);
/* A shared key: returns true if handled; *quit set on Esc. */
bool pc_sdl_key(pc_sdl_t *a, SDL_Keycode key, bool *quit);
/* Plays a game sound as square-wave beeps (the device buzzer's tones). Blips are skipped while more than 200 ms of sound
 * is queued; jingles always play in full. */
void pc_sdl_play(pc_sdl_t *a, const game_sfx_t *fx);
/* Ticks to run this frame (at most 50; beyond that the lost time is dropped at pc_sdl_frame_end). */
int pc_sdl_due(pc_sdl_t *a, uint64_t tick_ns);
/* After one tick: advances game time and, with the simulator on, presents a->fb to it; a natural stop beginning (quiet
 * turning true) gets the device's clean full refresh first. */
void pc_sdl_tick(pc_sdl_t *a, uint64_t tick_ns, bool quiet);
/* Draws the frame. Returns false once --frames is reached. *title_due is true every 250 ms. */
bool pc_sdl_frame_end(pc_sdl_t *a, bool *title_due);
void pc_sdl_close(pc_sdl_t *a);

#endif
