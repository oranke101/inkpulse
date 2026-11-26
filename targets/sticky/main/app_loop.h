#pragma once

/* The device loop the games share (INKPULSE, STARFALL, INKWELL): every LOOP_MS it reads touch, the UP/DOWN buttons and, for a
 * game that asks, the accelerometer, polls the power button, runs the game's fixed ticks for the time that passed (at most APP_MAX_STEPS per loop),
 * renders a whole frame and presents only the changed rectangles, in game mode with the game scan shape (common.h).
 *
 * Cleaning (clean_rule.h): when the game enters a natural stop (quiet() turns true) the frame goes out with a factory FULL;
 * after CLEAN_PRE_BACKSTOP_MS of play without one the game is asked for a break (request_break), and a stop that lasts
 * that long is cleaned again. render() gets the time since the last FULL, for a hint shown once the FULL is done.
 *
 * A game keeps its state static in its own file and hands the loop a table of functions. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sfx.h"

/* One loop's input. Edges (tap, up, down) are true only on the loop where the finger / button goes down; one already
 * down when app_run() starts counts only after it is released. */
typedef struct {
    bool touch;           /* a finger is down (x, y valid) */
    int16_t x, y;         /* logical coordinates */
    bool tap;             /* the finger went down on this loop (at x, y) */
    bool up, down;        /* UP / DOWN button pressed on this loop */
    bool accel;           /* ax, ay, az valid: read on this loop (only for a game with uses_accel) */
    int16_t ax, ay, az;   /* gravity in mg, screen axes (hal/accel.h) */
    int64_t dt_us;        /* time since the previous loop */
    uint32_t ms_since_full; /* time since the last FULL (the start picture counts as one) */
} app_input_t;

typedef struct {
    const char *name;                                /* log tag of the loop's lines */
    int tick_hz;                                     /* fixed ticks per second */
    bool uses_accel;                                 /* read the accelerometer every loop (tilt input, plan §14) */
    void (*start)(uint32_t seed, bool demo);         /* a fresh game; demo = the computer plays */
    void (*input)(const app_input_t *in);            /* once per loop, before the ticks */
    bool (*frozen)(void);                            /* optional: true = no game time passes on this loop */
    void (*tick)(void);                              /* one fixed tick; plays its sounds with app_play_sfx() */
    void (*render)(uint8_t *fb, uint32_t ms_since_full); /* the whole frame from the state, hint included */
    bool (*quiet)(void);                             /* in a natural stop: the panel may be cleaned */
    bool (*restarted)(void);                         /* optional: true once after a new game from GAME OVER (or lap) */
    void (*request_break)(void);                     /* make a stop soon (cleaning before the driver's backstop) */
    unsigned (*state)(void);                         /* state number for the "stop" log line */
    bool (*exit)(void);                              /* optional: true = leave app_run */
    /* The periodic log line (every APP_LOG_EVERY_MS), written whole by the game: t_s = seconds since app_run started,
     * fulls = FULLs the loop has made. */
    void (*log)(char *buf, size_t n, long long t_s, uint32_t fulls);
} app_game_t;

typedef enum { APP_END_EXIT, APP_END_TIME, APP_END_INPUT } app_end_t;

typedef enum {
    APP_MODE_PLAY, /* a person plays */
    APP_MODE_DEMO, /* the computer plays; input goes to the game as usual (power still works) */
    APP_MODE_SHOW, /* the computer plays for an audience (attract mode): any tap or button leaves (APP_END_INPUT) */
} app_mode_t;

#define APP_TIME_GRACE_MS 120000 /* a time budget waits this long at most for a natural stop */

/* Sets game mode and the scan shape, starts the game, presents its first frame in full (a FULL if the driver's first
 * picture, or after esp32s3_display_request_clean()), then loops. Returns when g->exit() says so, on input in
 * APP_MODE_SHOW, or when a natural stop begins once max_ms have passed (at the latest APP_TIME_GRACE_MS later; 0 = no
 * limit); otherwise never. */
app_end_t app_run(const app_game_t *g, app_mode_t mode, uint32_t max_ms);

/* Play a game sound: a jingle replaces whatever plays; a blip (one note, or a few very short ones) is skipped while a
 * jingle plays. */
void app_play_sfx(const game_sfx_t *fx);
/* Present what changed from prev to cur (fb_dirty_rects, at most 8 rectangles) and copy cur to prev. Returns true if a
 * present went out; on a failed present it logs under tag and leaves prev as it was. */
bool app_present_changes(uint8_t *prev, const uint8_t *cur, const char *tag);

#define APP_HINT_DELAY_MS 2300 /* a stop's FULL takes ~1.95 s; the "TAP …" hint comes right after it */
/* Draw text (scale 2) centred at row y on a white box, framed if asked, once ms_since_full >= APP_HINT_DELAY_MS.
 * text NULL draws nothing. */
void app_draw_hint(uint8_t *fb, int y, const char *text, uint32_t ms_since_full, bool framed);

/* Combined firmware (front.c): leave a game for the start screen on DOWN while paused, or a tap or UP at GAME OVER — once
 * the stop's hint shows, so a quick second DOWN resumes instead (as in the cores). The caller checks APP_FRONT and demo. */
static inline bool app_front_exit(const app_input_t *in, bool paused, bool over) {
    return in->ms_since_full >= APP_HINT_DELAY_MS && ((paused && in->down) || (over && (in->tap || in->up)));
}
