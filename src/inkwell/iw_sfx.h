/* iw_sfx.h — which sound each INKWELL event makes (pure C11). Same note types and play rules as INKPULSE's table
 * (src/game/sfx.h): a jingle plays in full and replaces whatever plays; a blip is skipped while a jingle plays. */
#ifndef IW_SFX_H
#define IW_SFX_H

#include <stdbool.h>

#include "inkwell.h"
#include "sfx.h"

/* Fills *out with the sound for event e (read after the iw_step() that emitted it). False = no sound. */
bool iw_sfx(const iw_event_t *e, game_sfx_t *out);

#endif
