#pragma once

/* When the game app cleans the panel with a factory FULL (pure; tested on the PC in tests/test_clean_rule.c).
 *
 * - A natural stop begins (ball lost, stage clear, pause, game over): clean now, with that frame.
 * - Play has gone CLEAN_PRE_BACKSTOP_MS without a FULL: ask the game for a break (once); the break is a stop, so it cleans.
 * - A stop has lasted that long (a long pause, an idle GAME OVER screen): clean again while still stopped. Otherwise the
 *   driver's 10-minute backstop would fire on the first frame after the player resumes, freezing the moving picture. */

#include <stdbool.h>
#include <stdint.h>

#define CLEAN_PRE_BACKSTOP_MS 480000u /* 8 min, well before the driver's 10-min backstop FULL (EPD_GAME_SAFETY_MS) */

typedef enum { CLEAN_NONE, CLEAN_NOW, CLEAN_ASK_BREAK } clean_step_t;

/* quiet / was_quiet: game_wants_quiet() now and on the previous loop; ms_since_full: since the last FULL; break_asked: a
 * break was already requested since then. */
static inline clean_step_t clean_rule(bool quiet, bool was_quiet, uint32_t ms_since_full, bool break_asked) {
    if (quiet && !was_quiet) return CLEAN_NOW;
    if (ms_since_full < CLEAN_PRE_BACKSTOP_MS) return CLEAN_NONE;
    if (quiet) return CLEAN_NOW;
    return break_asked ? CLEAN_NONE : CLEAN_ASK_BREAK;
}
