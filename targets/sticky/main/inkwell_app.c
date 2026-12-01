/* INKWELL on the device (plan §15, D44): src/inkwell wired to the Sticky as ops of the shared loop (app_loop.c).
 *
 * - Input: tilt (both axes of src/game/tilt.c; level is re-taken on every loop outside play, so the pose at the start
 *   tap is level); a tap or UP starts, resumes or restarts; DOWN = pause. Touch does nothing else.
 * - Cleaning: the loop's rule — one factory FULL when a stop begins (hole, goal, time up, pause, game over, a restart
 *   from game over). The core's break lasts 2.2 s; the "TAP …" hint appears after APP_HINT_DELAY_MS, and taps (also the
 *   demo's) before it do not start the ball, so the driver's slow first update after the FULL is over first (D12).
 * - Combined firmware (APP_FRONT, front.c): pause and then DOWN, or a tap at GAME OVER, goes back to the start screen —
 *   both once the hint shows.
 * - Log every 10 s: state, stage, lap, balls, score, walls/holes/goals, the raw accelerometer and the tilt rates.
 * - Stage tour (-DINKPULSE_APP=iwtour, APP_IW_TOUR; a demo build) for the device check of the stage designs: from stage
 *   IW_TOUR_FIRST on, each stage comes up with a full refresh and stays still for IW_TOUR_HOLD_MS (one beep when the
 *   picture is done: photograph it), then the demo plays it until the goal, IW_TOUR_PLAY_MS of play, or game over, then
 *   the next stage (after the last, stage 1). DOWN skips to the next stage at once. */
#include <inttypes.h>
#include <stdio.h>

#include "app_loop.h"
#include "buzzer.h"
#include "common.h"
#include "esp_log.h"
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
#ifndef APP_IW_TOUR
#define APP_IW_TOUR 0
#endif
#ifndef IW_TOUR_FIRST
#define IW_TOUR_FIRST 11 /* the stages not yet seen on the device (plan §15) */
#endif
#define IW_TOUR_HOLD_MS 8000  /* the stage picture stays still this long after its FULL */
#define IW_TOUR_PLAY_MS 30000 /* then the demo plays at most this long */

static const char *TAG = "iwtour";

#define HINT_Y 146         /* below the core's centre message (y 100..137) */

static iw_game_t s_g;
static iw_demo_t s_bot;
static iw_input_t s_in;
static tilt_t s_tilt;
static hal_accel_t s_acc_last;
static bool s_demo_on, s_exit, s_restarted, s_hint_up;
static int s_tour_stage;       /* tour: the stage on show */
static int64_t s_tour_play_us; /* tour: play time on it */
static bool s_tour_hold, s_tour_beeped;

static void tour_next(void) {
    s_tour_stage = s_tour_stage % iw_stage_count() + 1;
    iw_start_at(&s_g, s_tour_stage);
    iw_demo_init(&s_bot, esp_random());
    s_tour_play_us = 0;
    s_tour_beeped = false;
    s_restarted = true; /* a new stop although the screen may be quiet already: the loop cleans with this stage */
    ESP_LOGI(TAG, "stage %d", s_tour_stage);
}

/* Once per loop: hold the fresh stage for its photo, then let the demo play; move on when the time is up, at game over or
 * on DOWN. A goal loads the next stage in the core (its maze comes with the goal's FULL). */
static void tour_step(const app_input_t *in) {
    if (s_g.stage != s_tour_stage) { /* the demo reached the goal */
        s_tour_stage = s_g.stage;
        s_tour_play_us = 0;
        s_tour_beeped = false;
        ESP_LOGI(TAG, "stage %d (goal)", s_tour_stage);
    }
    const bool fresh = s_g.state == IW_ST_READY && s_tour_play_us == 0; /* not after a ball lost on this stage */
    s_tour_hold = fresh && in->ms_since_full < IW_TOUR_HOLD_MS;
    if (fresh && !s_tour_beeped && in->ms_since_full >= APP_HINT_DELAY_MS) {
        s_tour_beeped = true;
        buzzer_tone(3000, 120, 60); /* the stage picture is done */
    }
    if (s_g.state == IW_ST_PLAY) s_tour_play_us += in->dt_us;
    if (in->down || s_g.state == IW_ST_OVER || s_tour_play_us >= IW_TOUR_PLAY_MS * 1000LL) tour_next();
}

static void iw_app_start(uint32_t seed, bool demo) {
    s_demo_on = demo;
    s_tour_stage = APP_IW_TOUR ? IW_TOUR_FIRST : 1;
    iw_start_at(&s_g, s_tour_stage);
    iw_demo_init(&s_bot, seed);
    tilt_init(&s_tilt);
    tilt_zero(&s_tilt);
    s_exit = s_restarted = s_hint_up = false;
    s_tour_play_us = 0;
    s_tour_hold = s_tour_beeped = false;
    if (APP_IW_TOUR) ESP_LOGI(TAG, "stage %d (first)", s_tour_stage);
}

static void iw_app_input(const app_input_t *in) {
    s_in = (iw_input_t){0};
    s_hint_up = in->ms_since_full >= APP_HINT_DELAY_MS;
    if (in->accel) {
        tilt_feed(&s_tilt, in->ax, in->ay, in->az, (uint32_t)(in->dt_us / 1000));
        s_acc_last = (hal_accel_t){in->ax, in->ay, in->az};
    }
    if (s_g.state != IW_ST_PLAY) tilt_zero(&s_tilt); /* the pose when play begins is level */
    if (APP_FRONT && !s_demo_on && app_front_exit(in, s_g.state == IW_ST_PAUSED, s_g.state == IW_ST_OVER)) {
        s_exit = true;
        return;
    }
    if (!s_demo_on) {
        s_in.tx = tilt_rate(&s_tilt, 0);
        s_in.ty = tilt_rate(&s_tilt, 1);
    }
    s_in.tap = (in->tap || in->up) && (s_g.state == IW_ST_PLAY || s_hint_up);
    s_in.pause = in->down;
    if (APP_IW_TOUR) {
        s_in.tap = s_in.pause = false; /* the tour's demo plays; DOWN means the next stage */
        tour_step(in);
    }
}

static void iw_app_tick(void) {
    if (s_demo_on) {
        iw_demo_input(&s_bot, &s_g, &s_in);
        if (s_g.state != IW_ST_PLAY && !s_hint_up) s_in.tap = false; /* the demo waits for the hint as a player does */
        if (s_tour_hold) s_in.tap = false;                            /* tour: the stage picture stays still */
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
    case IW_ST_READY: t = APP_IW_TOUR ? NULL : s_demo_on ? "DEMO" : "HOLD IT LEVEL - TAP"; break;
    case IW_ST_PAUSED: t = s_demo_on ? NULL : APP_FRONT ? "TAP: RESUME  DOWN: MENU" : "TAP TO RESUME"; break;
    case IW_ST_OVER: t = s_demo_on ? "DEMO" : APP_FRONT ? "TAP FOR MENU" : "TAP TO PLAY AGAIN"; break;
    default: break;
    }
    app_draw_hint(fb, HINT_Y, t, ms_since_full, true);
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
