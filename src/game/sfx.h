/* sfx.h — which sound each game event makes (pure C11, no target headers). The device buzzer and the PC frontend both
 * play these, so they sound the same.
 *
 * A sound is either a jingle (a few notes back to back; play it in full, replacing whatever plays) or a blip (one
 * short note; skip it while a jingle is still playing, so a bounce never cuts a jingle). */
#ifndef INKPULSE_SFX_H
#define INKPULSE_SFX_H

#include <stdbool.h>
#include <stdint.h>

#include "game.h"

#define GAME_SFX_NOTES_MAX 6

typedef struct {
    uint16_t hz, ms; /* hz 0 = rest */
} game_note_t;

typedef struct {
    game_note_t notes[GAME_SFX_NOTES_MAX];
    uint8_t n;        /* number of notes (1 for a blip) */
    uint8_t duty_pct; /* loudness on the buzzer, 1..50 */
    bool jingle;
} game_sfx_t;

/* Fills *out with n notes (clamped to GAME_SFX_NOTES_MAX), loudness and kind; returns true. The games' sound tables use
 * it. */
bool game_sfx_set(game_sfx_t *out, const game_note_t *notes, int n, int duty, bool jingle);

/* Fills *out with the sound for event e of game g (read after the game_step() that emitted it). Returns false if the
 * event makes no sound. */
bool game_sfx(const game_t *g, const game_event_t *e, game_sfx_t *out);

#endif
