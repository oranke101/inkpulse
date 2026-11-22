#pragma once

/* When the game app cleans the panel with a factory FULL (pure; tested on the PC in tests/test_clean_rule.c).
 *
 * - A natural stop begins (ball lost, stage clear, pause, game over, a restart from game over): clean now, with that
 *   frame.
 * - Play has gone CLEAN_PRE_BACKSTOP_MS without a FULL: ask the game for a break (once); the break is a stop, so it cleans.
 * - A stop has lasted that long (a long pause, an idle GAME OVER screen): clean again while still stopped. Otherwise the
 *   driver's 10-minute backstop would fire on the first frame after the player resumes, freezing the moving picture. */

#include <stdbool.h>
#include <stdint.h>

#define CLEAN_PRE_BACKSTOP_MS 480000u /* 8 min, well before the driver's 10-min backstop FULL (EPD_GAME_SAFETY_MS) */

typedef enum { CLEAN_NONE, CLEAN_NOW, CLEAN_ASK_BREAK } clean_step_t;

/* quiet / was_quiet: game_wants_quiet() now and on the previous loop; restarted: the game restarted from GAME OVER on this
 * loop (a new stop although both screens are quiet); ms_since_full: since the last FULL; break_asked: a break was already
 * requested since then. */
static inline bool clean_stop_begins(bool quiet, bool was_quiet, bool restarted) {
    return quiet && (!was_quiet || restarted);
}

static inline clean_step_t clean_rule(bool quiet, bool was_quiet, bool restarted, uint32_t ms_since_full,
                                      bool break_asked) {
    if (clean_stop_begins(quiet, was_quiet, restarted)) return CLEAN_NOW;
    if (ms_since_full < CLEAN_PRE_BACKSTOP_MS) return CLEAN_NONE;
    if (quiet) return CLEAN_NOW;
    return break_asked ? CLEAN_NONE : CLEAN_ASK_BREAK;
}

/* The time since a FULL to draw this loop's frame with: a frame that goes out with a FULL is drawn as just after one, so
 * a stop's hint (shown once the FULL is done, D12) is not in it. */
static inline uint32_t clean_render_ms(clean_step_t step, uint32_t ms_since_full) {
    return step == CLEAN_NOW ? 0 : ms_since_full;
}
