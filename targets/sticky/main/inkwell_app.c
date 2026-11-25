/* INKWELL on the device (plan §15, D44): src/inkwell wired to the Sticky as ops of the shared loop (app_loop.c).
 *
 * - Input: tilt (both axes of src/game/tilt.c; level is re-taken on every loop outside play, so the pose at the start
 *   tap is level); a tap or UP starts, resumes or restarts; DOWN = pause. Touch does nothing else.
 * - Cleaning: the loop's rule — one factory FULL when a stop begins (hole, goal, time up, pause, game over, a restart
 *   from game over). The core's break lasts 2.2 s; the "TAP …" hint appears after HINT_DELAY_MS, and taps (also the
 *   demo's) before it do not start the ball, so the driver's slow first update after the FULL is over first (D12).
 * - Combined firmware (APP_FRONT, front.c): pause and then DOWN, or a tap at GAME OVER, goes back to the start screen —
 *   both once the hint shows.
 * - Log every 10 s: state, stage, lap, balls, score, walls/holes/goals, the raw accelerometer and the tilt rates. */
#include <inttypes.h>
#include <stdio.h>

#include "app_loop.h"
#include "common.h"
#include "esp_random.h"
#include "fb.h"
#include "hal/accel.h"
#include "inkwell.h"
#include "iw_demo.h"
#include "iw_sfx.h"
#include "tilt.h"

#ifndef APP_FRONT
#define APP_FRONT 0
#endif

#define HINT_DELAY_MS 2300 /* the FULL takes ~1.95 s; the hint comes right after it */
#define HINT_Y 146         /* below the core's centre message (y 100..137) */

static iw_game_t s_g;
static iw_demo_t s_bot;
static iw_input_t s_in;
static tilt_t s_tilt;
static hal_accel_t s_acc_last;
static bool s_demo_on, s_exit, s_restarted, s_hint_up;

static void iw_app_start(uint32_t seed, bool demo) {
    s_demo_on = demo;
    iw_start(&s_g);
    iw_demo_init(&s_bot, seed);
    tilt_init(&s_tilt);
    tilt_zero(&s_tilt);
    s_exit = s_restarted = s_hint_up = false;
}

static void iw_app_input(const app_input_t *in) {
    s_in = (iw_input_t){0};
    s_hint_up = in->ms_since_full >= HINT_DELAY_MS;
    if (in->accel) {
        tilt_feed(&s_tilt, in->ax, in->ay, in->az, (uint32_t)(in->dt_us / 1000));
        s_acc_last = (hal_accel_t){in->ax, in->ay, in->az};
    }
    if (s_g.state != IW_ST_PLAY) tilt_zero(&s_tilt); /* the pose when play begins is level */
    if (APP_FRONT && !s_demo_on) {
        if ((s_g.state == IW_ST_PAUSED && in->down && s_hint_up) ||
            (s_g.state == IW_ST_OVER && (in->tap || in->up) && s_hint_up)) {
            s_exit = true;
            return;
        }
    }
    if (!s_demo_on) {
        s_in.tx = tilt_rate(&s_tilt, 0);
        s_in.ty = tilt_rate(&s_tilt, 1);
    }
    s_in.tap = (in->tap || in->up) && (s_g.state == IW_ST_PLAY || s_hint_up);
    s_in.pause = in->down;
}

static void iw_app_tick(void) {
    if (s_demo_on) {
        iw_demo_input(&s_bot, &s_g, &s_in);
        if (s_g.state != IW_ST_PLAY && !s_hint_up) s_in.tap = false; /* the demo waits for the hint as a player does */
    }
    const bool was_over = s_g.state == IW_ST_OVER;
    iw_step(&s_g, &s_in);
    if (was_over && s_g.state != IW_ST_OVER) s_restarted = true;
    for (int i = 0; i < s_g.n_events; i++) {
        game_sfx_t fx;
        if (iw_sfx(&s_g.events[i], &fx)) app_play_sfx(&fx);
    }
    s_in.tap = s_in.pause = false; /* edges count once */
}

static void iw_app_render(uint8_t *fb, uint32_t ms_since_full) {
    iw_render(&s_g, fb);
    const char *t = NULL;
    switch (s_g.state) {
    case IW_ST_READY: t = s_demo_on ? "DEMO" : "HOLD IT LEVEL - TAP"; break;
    case IW_ST_PAUSED: t = s_demo_on ? NULL : APP_FRONT ? "TAP: RESUME  DOWN: MENU" : "TAP TO RESUME"; break;
    case IW_ST_OVER: t = s_demo_on ? "DEMO" : APP_FRONT ? "TAP FOR MENU" : "TAP TO PLAY AGAIN"; break;
    default: break;
    }
    if (t == NULL || ms_since_full < HINT_DELAY_MS) return;
    const int w = fb_text_width(t, 2);
    fb_fill_rect(fb, (FB_W - w) / 2 - 6, HINT_Y - 4, w + 12, FB_GLYPH_H * 2 + 8, 0);
    fb_frame_rect(fb, (FB_W - w) / 2 - 6, HINT_Y - 4, w + 12, FB_GLYPH_H * 2 + 8, 1, 1);
    fb_draw_text(fb, (FB_W - w) / 2, HINT_Y, t, 2, 1);
}

static bool iw_app_quiet(void) { return iw_wants_quiet(&s_g); }
static bool iw_app_restarted(void) {
    const bool r = s_restarted;
    s_restarted = false;
    return r;
}
static void iw_app_break(void) { iw_request_break(&s_g); }
static unsigned iw_app_state(void) { return (unsigned)s_g.state; }
static bool iw_app_exit(void) { return s_exit; }

static void iw_app_log(char *buf, size_t n, long long t_s, uint32_t fulls) {
    snprintf(buf, n,
             "t=%lld s state=%u stage=%u lap=%u balls=%u score=%" PRIu32 " fulls=%" PRIu32 " walls=%" PRIu32
             " holes=%" PRIu32 " goals=%" PRIu32 " accel=%d/%d/%d mg tilt=%d/%d dropped=%" PRIu32,
             t_s, (unsigned)s_g.state, (unsigned)s_g.stage, (unsigned)s_g.lap, (unsigned)s_g.balls, s_g.score, fulls,
             s_g.walls, s_g.holes, s_g.goals, s_acc_last.x, s_acc_last.y, s_acc_last.z, tilt_rate(&s_tilt, 0),
             tilt_rate(&s_tilt, 1), s_tilt.n_dropped);
}

static const app_game_t k_inkwell = {
    .name = "inkwell",
    .tick_hz = IW_TICK_HZ,
    .uses_accel = true,
    .start = iw_app_start,
    .input = iw_app_input,
    .tick = iw_app_tick,
    .render = iw_app_render,
    .quiet = iw_app_quiet,
    .restarted = iw_app_restarted,
    .request_break = iw_app_break,
    .state = iw_app_state,
    .exit = iw_app_exit,
    .log = iw_app_log,
};

const app_game_t *inkwell_game(void) { return &k_inkwell; }
