/* sf_sfx.h — which sound each STARFALL event makes (pure C11). Same note types and play rules as INKPULSE's table
 * (src/game/sfx.h): a jingle plays in full and replaces whatever plays; a blip (here up to three very short notes, used
 * for fake noise) is skipped while a jingle plays. The tap is a one-note jingle, so it always sounds at once. */
#ifndef SF_SFX_H
#define SF_SFX_H

#include <stdbool.h>

#include "sfx.h"
#include "starfall.h"

/* Fills *out with the sound for event e of game g (read after the sf_step() that emitted it). False = no sound. */
bool sf_sfx(const sf_game_t *g, const sf_event_t *e, game_sfx_t *out);

#endif
