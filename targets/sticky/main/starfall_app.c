/* STARFALL on the device (plan §13): src/starfall wired to the Sticky as ops of the shared loop (app_loop.c).
 *
 * - Input: a tap fires a shell at the touched point (starts a wave / resumes / restarts when stopped); UP = start /
 *   resume; DOWN = pause. The tap's beep is the core's tap event, played in the same loop before the frame is presented.
 * - Cleaning: the loop's rule — one factory FULL when a stop begins (wave cleared, pause, game over, a restart from game
 *   over: the demo's next WAVE 1 screen). The bonus count waits
 *   2.6 s, so the FULL and the driver's slow first update after it are over before anything moves (D12); the "TAP TO …"
 *   hint appears after HINT_DELAY_MS, and taps before it do not start the wave.
 * - Combined firmware (APP_FRONT, front.c): pause and then DOWN, or a tap at GAME OVER, goes back to the start screen —
 *   both once the hint shows.
 * - Log every 10 s: state, wave, score, and the load: objects alive now and at peak (falling, rings, shells) — the device
 *   check reads these next to the driver's `epd:` line. */
#include <inttypes.h>
#include <stdio.h>

#include "app_loop.h"
#include "common.h"
#include "esp_random.h"
#include "fb.h"
#include "sf_demo.h"
#include "sf_sfx.h"
#include "starfall.h"

#ifndef APP_FRONT
#define APP_FRONT 0
#endif

#define HINT_DELAY_MS 2300 /* the FULL takes ~1.95 s; the hint comes right after it */
#define HINT_Y 66          /* above the message box (y 92..147), below the drifter's lane */

static sf_game_t s_g;
static sf_demo_t s_bot;
static sf_input_t s_in;
static bool s_demo_on, s_exit, s_restarted; /* s_restarted: a new game began from GAME OVER (read once) */
static uint16_t s_peak_load; /* falling + rings + shells at once, since the last log line */

static void sf_app_start(uint32_t seed, bool demo) {
    s_demo_on = demo;
    sf_tuning_t t = sf_default_tuning();
    t.auto_start = demo;
    sf_start(&s_g, seed, &t);
    sf_demo_init(&s_bot, esp_random());
    s_exit = s_restarted = false;
    s_peak_load = 0;
}

static void sf_app_input(const app_input_t *in) {
    s_in = (sf_input_t){0};
    const bool hint_up = in->ms_since_full >= HINT_DELAY_MS;
    if (APP_FRONT && !s_demo_on) {
        /* Both wait for the hint: a quick second DOWN resumes, as in the core, instead of leaving the game. */
        if ((s_g.state == SF_ST_PAUSED && in->down && hint_up) ||
            (s_g.state == SF_ST_OVER && (in->tap || in->up) && hint_up)) {
            s_exit = true;
            return;
        }
    }
    if (in->tap && (s_g.state == SF_ST_PLAY || hint_up)) { /* a stop's tap counts once the hint shows */
        s_in.tap = true;
        s_in.x = in->x;
        s_in.y = in->y;
    }
    s_in.start = in->up && (s_g.state == SF_ST_PLAY || hint_up);
    s_in.pause = in->down;
}

static void sf_app_tick(void) {
    if (s_demo_on) sf_demo_input(&s_bot, &s_g, &s_in);
    const bool was_over = s_g.state == SF_ST_OVER;
    sf_step(&s_g, &s_in);
    if (was_over && s_g.state != SF_ST_OVER) s_restarted = true;
    for (int i = 0; i < s_g.n_events; i++) {
        game_sfx_t fx;
        if (sf_sfx(&s_g, &s_g.events[i], &fx)) app_play_sfx(&fx);
    }
    int load = sf_falling(&s_g) + sf_live_bursts(&s_g) + sf_live_shells(&s_g);
    if (load > s_peak_load) s_peak_load = (uint16_t)load;
    s_in = (sf_input_t){0}; /* edges count once */
}

static void sf_app_render(uint8_t *fb, uint32_t ms_since_full) {
    sf_render(&s_g, fb);
    const char *t = NULL;
    switch (s_g.state) {
    case SF_ST_READY: t = s_demo_on ? "DEMO" : "TAP TO START"; break;
    case SF_ST_PAUSED: t = s_demo_on ? NULL : APP_FRONT ? "TAP: RESUME  DOWN: MENU" : "TAP TO RESUME"; break;
    case SF_ST_OVER: t = s_demo_on ? "DEMO" : APP_FRONT ? "TAP FOR MENU" : "TAP TO PLAY AGAIN"; break;
    default: break;
    }
    if (t == NULL || ms_since_full < HINT_DELAY_MS) return;
    int w = fb_text_width(t, 2);
    fb_fill_rect(fb, (FB_W - w) / 2 - 4, HINT_Y - 4, w + 8, FB_GLYPH_H * 2 + 8, 0);
    fb_draw_text(fb, (FB_W - w) / 2, HINT_Y, t, 2, 1);
}

static bool sf_app_quiet(void) { return sf_wants_quiet(&s_g); }
static bool sf_app_restarted(void) {
    const bool r = s_restarted;
    s_restarted = false;
    return r;
}
static void sf_app_break(void) { sf_request_break(&s_g); }
static unsigned sf_app_state(void) { return (unsigned)s_g.state; }
static bool sf_app_exit(void) { return s_exit; }

static void sf_app_log(char *buf, size_t n, long long t_s, uint32_t fulls) {
    snprintf(buf, n,
             "t=%lld s state=%u wave=%u score=%" PRIu32 " fulls=%" PRIu32 " domes=%d load now falling/rings/shells=%d/%d/%d"
             " peak load %u (game peaks %u/%u/%u) down=%" PRIu32 " shots=%" PRIu32 " impacts=%" PRIu32,
             t_s, (unsigned)s_g.state, (unsigned)s_g.wave, s_g.score, fulls, sf_domes_left(&s_g), sf_falling(&s_g),
             sf_live_bursts(&s_g), sf_live_shells(&s_g), (unsigned)s_peak_load, (unsigned)s_g.peak_falling,
             (unsigned)s_g.peak_bursts, (unsigned)s_g.peak_shells, s_g.meteors_down, s_g.shots, s_g.impacts);
    s_peak_load = 0;
}

static const app_game_t k_starfall = {
    .name = "starfall",
    .tick_hz = SF_TICK_HZ,
    .start = sf_app_start,
    .input = sf_app_input,
    .tick = sf_app_tick,
    .render = sf_app_render,
    .quiet = sf_app_quiet,
    .restarted = sf_app_restarted,
    .request_break = sf_app_break,
    .state = sf_app_state,
    .exit = sf_app_exit,
    .log = sf_app_log,
};

const app_game_t *starfall_game(void) { return &k_starfall; }
