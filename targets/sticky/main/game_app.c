/* The game on the device (plan Phase 2): src/game (INKPULSE core) wired to the Sticky as the INKPULSE ops
 * of the shared loop (app_loop.c: frame loop, dirty rectangles, game mode and scan shape, cleaning, log cadence).
 *
 * - Cleaning (plan §10, 2026-11-21 gap test: 8 min without a FULL showed no ghosting): one factory FULL when the game
 *   enters a natural stop (ball lost, level clear, pause, game over, a new game from GAME OVER or the next lap from ALL
 *   CLEAR: game_restart_step) — never during play; the rule is in app_loop.c and clean_rule.h. The core's own 20 s auto break is off on the device (tune.auto_break_s = 0).
 * - After a FULL the driver's first update is a slow factory refresh (~0.5 s, measured). The "TAP TO …" hint appears once the
 *   FULL is done (HINT_DELAY_MS), so that slow refresh happens while the game waits, not when the ball launches.
 * - Input: touch drag = paddle x; a tap launches / resumes / restarts, and fires while the shooter item is active; UP = the
 *   same as a tap; DOWN = pause; hold power 2 s = off. Tilt (plan §14, D43): tilting sideways moves the paddle by
 *   velocity (src/game/tilt.c); level is re-taken on every loop outside play, so the pose at the launch is level; a
 *   touch wins; the demo ignores tilt.
 * - Sound: core events → src/game/sfx.c → app_play_sfx(): blips; jingles for ball lost, level clear, game over (blips
 *   don't cut a jingle).
 * - Combined firmware (-DINKPULSE_APP=game, APP_FRONT; front.c, D32): started from the start screen; in play, pause and
 *   then DOWN, or a tap at GAME OVER, goes back to it — both once the hint shows.
 * - Demo (menu, or -DINKPULSE_APP=demo = APP_DEMO: straight into it): the computer player (src/game/demo.c) plays
 *   instead of touch with game_demo_tuning() — items with p = 1/2 and in turn (every item shows), a faster ball and speed creep (D37) —
 *   and the hint reads "DEMO". Hold power 2 s to switch off.
 * - Stage tour (-DINKPULSE_APP=tour, APP_TOUR; a demo build): walks through every stage for the device check of the stage
 *   designs — each stage's picture comes up with a full refresh, the computer plays it for TOUR_PLAY_MS, then the next
 *   stage. On the stages in k_tour_photo it plays until TOUR_PHOTO_MS have passed since the last full refresh (a lost
 *   ball cleans the panel, so only time since then lets trails over the background build up; a real stage runs
 *   ~150 s between refreshes), then freezes with "PHOTO" in the HUD and two beeps until DOWN is pressed. So that the
 *   demo cannot clear the stage first (it did, in 38 and 49 s: three balls, the shooter, items at 1/2), the knocked-out
 *   bricks are put back whenever only TOUR_PHOTO_BRICKS are left — no refresh, the trails stay. Stage 5 (no pattern) is a
 *   stop too, as the baseline for the driver's `epd:` timing lines. After the last stage it starts over. */
#include "game.h"
#include "demo.h"
#include "sfx.h"
#include "tilt.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "app_loop.h"
#include "buzzer.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "esp_random.h"
#include "hal/accel.h"
#include "ssd1677_display.h"

static const char *TAG = "game";

#define HINT_DELAY_MS 2300       /* FULL takes ~1.95 s — the hint comes right after it */
/* Hint above the core's centre message box (GAME_MSG_Y = 162) and below the lowest brick row (bottom at y 133); its white
 * box covers y 136..157. Below the message box there is no room: the resting ball's top is at y 210. IMG_4074: an earlier
 * hint overlapped the box. */
#define HINT_Y 140
_Static_assert(HINT_Y - 4 >= GAME_BRICK_Y0 + GAME_BRICK_ROWS * (GAME_BRICK_H + GAME_BRICK_GAP) - GAME_BRICK_GAP,
               "hint must stay below the bricks");
_Static_assert(HINT_Y + FB_GLYPH_H * 2 + 4 <= GAME_MSG_Y, "hint must stay above the message box");

#ifndef APP_DEMO
#define APP_DEMO 0
#endif
#ifndef APP_TOUR
#define APP_TOUR 0
#endif
#ifndef APP_FRONT
#define APP_FRONT 0 /* the combined firmware (front.c): natural stops can lead back to the start screen */
#endif
#define TOUR_PLAY_MS 5000
#define TOUR_PHOTO_MS 120000
#define TOUR_PHOTO_BRICKS 2 /* refill the stage before the demo clears it (a clear would clean the panel) */
/* Photo stops, one per background pattern: the first stage of each zone (dots, crosses, masonry, diagonal, waves; from
 * 21 on also the zone's new brick type) and the stages with the three extra patterns (diamonds, rain, chevrons). */
static const uint8_t k_tour_photo[] = {1, 5, 10, 11, 20, 21, 30, 31, 41};

static game_t s_g;
static game_demo_t s_demo;
static game_tuning_t s_tune;
static game_input_t s_in;         /* this loop's input, rebuilt in inkpulse_input(); edges cleared after the first tick */
static bool s_demo_on = APP_DEMO; /* the computer plays (build flag, or chosen in the start menu) */
static uint32_t s_caught[GAME_ITEM_COUNT], s_shots, s_levels, s_max_balls;
static int s_tour_stage = 1;   /* tour: the stage on show */
static int64_t s_tour_play_us; /* tour: time played on it */
static bool s_tour_wait;       /* tour: frozen for a photo, waiting for DOWN */
static bool s_exit;            /* front: back to the start screen (pause + DOWN, or a tap at game over) */
static bool s_restarted;       /* a new game (from GAME OVER) or lap (from ALL CLEAR) began; read once by the loop */
static tilt_t s_tilt;
static hal_accel_t s_acc_last;  /* last sample, for the log */
static uint32_t s_acc_reads, s_tilt_loops; /* samples read; loops in which tilt moved the paddle */

static void sound(const game_event_t *e) {
    game_sfx_t fx;
    if (game_sfx(&s_g, e, &fx)) app_play_sfx(&fx);
}

/* "TAP TO …" under the centre message, once the stop's FULL is done (see the header comment). */
static void draw_hint(uint8_t *fb, uint32_t ms_since_full) {
    const char *t = NULL;
    if (APP_TOUR) return; /* the tour shows the bare stage */
    if (s_demo_on && (s_g.state == GAME_ST_READY || s_g.state == GAME_ST_OVER || s_g.state == GAME_ST_WON)) t = "DEMO";
    else if (s_g.state == GAME_ST_READY) t = "TAP TO START";
    else if (s_g.state == GAME_ST_PAUSED) t = APP_FRONT ? "TAP: RESUME  DOWN: MENU" : "TAP TO RESUME";
    else if (s_g.state == GAME_ST_OVER) t = APP_FRONT ? "TAP FOR MENU" : "TAP TO PLAY AGAIN";
    else if (s_g.state == GAME_ST_WON) t = "TAP TO GO ON";
    if (t == NULL || ms_since_full < HINT_DELAY_MS) return;
    int w = fb_text_width(t, 2);
    fb_fill_rect(fb, (FB_W - w) / 2 - 4, HINT_Y - 4, w + 8, FB_GLYPH_H * 2 + 8, 0);
    fb_draw_text(fb, (FB_W - w) / 2, HINT_Y, t, 2, 1);
}

static bool tour_photo_stage(int stage) {
    for (size_t i = 0; i < sizeof k_tour_photo; i++)
        if (k_tour_photo[i] == stage) return true;
    return false;
}

/* Is a ball on or next to brick cell (r, c)? A brick put back there would swallow the ball and throw it to the brick's
 * edge in one tick. */
static bool tour_ball_near(int r, int c) {
    const int m = 2; /* px of clearance */
    const int bx = game_brick_x(c), by = game_brick_y(r);
    for (int i = 0; i < GAME_BALL_MAX; i++) {
        const game_ball_t *b = &s_g.balls[i];
        if (!b->active) continue;
        const int x = b->x / GAME_FX, y = b->y / GAME_FX;
        if (x < bx + GAME_BRICK_W + m && x + GAME_BALL_SIZE + m > bx && y < by + GAME_BRICK_H + m &&
            y + GAME_BALL_SIZE + m > by)
            return true;
    }
    return false;
}

/* Tour only: put the stage's knocked-out bricks back (as one-hit bricks where the layout has a breakable brick), without
 * a new serve or a refresh, so play goes on over the same background. */
static void tour_refill(void) {
    const game_stage_t *st = game_stage(s_g.level);
    for (int r = 0; r < GAME_BRICK_ROWS; r++)
        for (int c = 0; c < GAME_BRICK_COLS; c++) {
            char ch = st->rows[r][c];
            if (ch == '.' || ch == '#' || s_g.brick_hp[r][c] || tour_ball_near(r, c)) continue;
            s_g.brick_hp[r][c] = 1;
            s_g.bricks_left++;
        }
    ESP_LOGI(TAG, "tour: bricks put back (%d)", (int)s_g.bricks_left);
}

/* Tour, once per loop after the input mapping: the next stage when its time is up, the demo cleared it, or the photo is
 * taken (DOWN); on the photo stages, freeze for a photo (inkpulse_frozen). */
static void tour_step(const app_input_t *in) {
    bool next = false;
    if (s_tour_wait) {
        next = in->down; /* photo taken */
    } else if (s_g.level != s_tour_stage || s_g.state == GAME_ST_WON) {
        next = true; /* the demo cleared it early */
    } else if (s_g.state == GAME_ST_PLAY) {
        s_tour_play_us += in->dt_us;
        if (tour_photo_stage(s_tour_stage)) {
            if (s_g.bricks_left <= TOUR_PHOTO_BRICKS) tour_refill();
            if (in->ms_since_full >= TOUR_PHOTO_MS) {
                static const buzzer_note_t call[] = {{3000, 120}, {0, 80}, {3000, 120}};
                s_tour_wait = true;
                buzzer_play(call, 3, 60);
                ESP_LOGI(TAG, "tour: stage %d frozen for a photo — %lld s since the last full refresh, %lld s played, "
                              "%d bricks left — press DOWN",
                         s_tour_stage, (long long)(in->ms_since_full / 1000), (long long)(s_tour_play_us / 1000000),
                         (int)s_g.bricks_left);
            }
        } else if (s_tour_play_us >= TOUR_PLAY_MS * 1000LL) {
            next = true;
        }
    }
    if (next) {
        s_tour_stage = s_tour_stage % game_level_count() + 1;
        s_tour_play_us = 0;
        s_tour_wait = false;
        game_start_tuned(&s_g, esp_random(), s_tour_stage, &s_tune);
        game_demo_init(&s_demo, esp_random());
        ESP_LOGI(TAG, "tour: stage %d (%d hits to clear)", s_tour_stage, s_g.bricks_left);
    }
}

/* ---- INKPULSE ops for app_run() ---- */

static void inkpulse_start(uint32_t seed, bool demo) {
    s_demo_on = demo;
    s_tune = s_demo_on ? game_demo_tuning() : game_default_tuning();
    if (APP_TOUR) {
        s_tune.speedup_hits = game_default_tuning().speedup_hits;
        s_tune.speedup_step = game_default_tuning().speedup_step;
        s_tune.speed_base = game_default_tuning().speed_base; /* the tour's photos show the normal game's speeds */
        s_tune.speed_start_max = game_default_tuning().speed_start_max;
        s_tune.speed_max = game_default_tuning().speed_max;
    }
    s_tune.auto_break_s = 0; /* the app cleans on its own schedule (clean_rule.h) */
    s_tour_stage = 1;
    s_tour_play_us = 0;
    s_tour_wait = false;
    s_exit = s_restarted = false;
    tilt_init(&s_tilt);
    tilt_zero(&s_tilt);
    game_start_tuned(&s_g, seed, s_tour_stage, &s_tune);
    game_demo_init(&s_demo, esp_random());
    ESP_LOGI(TAG, "start%s — scan %u×%u, ball %d px at %d px/s, %d levels, item drop 1/%d", s_demo_on ? " (demo)" : "",
             GAME_SCAN_FRAMES, GAME_SCAN_PULSES, GAME_BALL_SIZE, GAME_BALL_SPEED_BASE, game_level_count(),
             (int)s_tune.item_one_in);
}

static void inkpulse_input(const app_input_t *in) {
    s_in = (game_input_t){.target_x = GAME_NO_TARGET};
    if (APP_FRONT && !s_demo_on) { /* natural stops lead back to the start screen */
        if (s_g.state == GAME_ST_PAUSED && in->down && in->ms_since_full >= HINT_DELAY_MS) { /* a quick 2nd DOWN resumes */
            s_exit = true;
            return;
        }
        if (s_g.state == GAME_ST_OVER && (in->tap || in->up) && in->ms_since_full >= HINT_DELAY_MS) {
            s_exit = true;
            return;
        }
    }
    if (in->accel) {
        tilt_feed(&s_tilt, in->ax, in->ay, in->az, (uint32_t)(in->dt_us / 1000));
        s_acc_last = (hal_accel_t){in->ax, in->ay, in->az};
        s_acc_reads++;
    }
    if (s_g.state != GAME_ST_PLAY) tilt_zero(&s_tilt); /* the pose when play begins is level */
    else if (!s_demo_on && !in->touch) s_in.tilt = tilt_rate(&s_tilt, 0);
    if (s_in.tilt != 0) s_tilt_loops++;
    if (in->touch) s_in.target_x = in->x;
    if (in->tap) { /* a tap: launch, resume, restart or fire, whichever applies */
        if (s_g.state == GAME_ST_PAUSED) s_in.pause = true;
        else if (s_g.state == GAME_ST_PLAY && game_shooter_active(&s_g)) s_in.fire = true;
        else s_in.launch = true;
    }
    if (in->up) {
        if (s_g.state == GAME_ST_PLAY && game_shooter_active(&s_g)) s_in.fire = true;
        else s_in.launch = true;
    }
    if (in->down) s_in.pause = true;
    if (APP_TOUR) tour_step(in);
}

static bool inkpulse_frozen(void) { return s_tour_wait; } /* tour photo stop: no game time passes */

static void inkpulse_tick(void) {
    if (s_demo_on) game_demo_input(&s_demo, &s_g, &s_in); /* the computer plays; power button still works */
    const uint8_t before = s_g.state;
    game_step(&s_g, &s_in);
    if (game_restart_step(before, s_g.state)) s_restarted = true;
    for (int i = 0; i < s_g.n_events; i++) {
        const game_event_t *e = &s_g.events[i];
        sound(e);
        if (e->type == GAME_EV_ITEM_CATCH && e->arg < GAME_ITEM_COUNT) s_caught[e->arg]++;
        if (e->type == GAME_EV_SHOT) s_shots++;
        if (e->type == GAME_EV_LEVEL_CLEAR) s_levels++;
    }
    if ((uint32_t)game_ball_count(&s_g) > s_max_balls) s_max_balls = (uint32_t)game_ball_count(&s_g);
    /* Edges count once. A tap during a break is dropped on purpose (unlike the PC): the break (GAME_BREAK_MS) ends
     * before the hint (HINT_DELAY_MS), and a launch must wait for the driver's slow first update after a FULL (D12). */
    s_in.launch = s_in.pause = s_in.fire = false;
}

static void inkpulse_render(uint8_t *fb, uint32_t ms_since_full) {
    game_render(&s_g, fb);
    draw_hint(fb, ms_since_full);
    if (s_tour_wait) fb_draw_text(fb, 262, 2, "PHOTO", 2, 1); /* HUD, between the stage number and the lives */
}

static bool inkpulse_quiet(void) { return game_wants_quiet(&s_g); }
static bool inkpulse_restarted(void) {
    const bool r = s_restarted;
    s_restarted = false;
    return r;
}
static void inkpulse_request_break(void) { game_request_break(&s_g); }
static unsigned inkpulse_state(void) { return (unsigned)s_g.state; }
static bool inkpulse_exit(void) { return s_exit; }

static void inkpulse_log(char *buf, size_t n, long long t_s, uint32_t fulls) {
    snprintf(buf, n,
             "t=%lld s state=%u level=%u lives=%u score=%" PRIu32 " fulls=%" PRIu32 " balls=%d (max %" PRIu32
             ") caught split/wide/narrow/shoot=%" PRIu32 "/%" PRIu32 "/%" PRIu32 "/%" PRIu32 " shots=%" PRIu32
             " levels=%" PRIu32,
             t_s, (unsigned)s_g.state, (unsigned)s_g.level, (unsigned)s_g.lives, s_g.score, fulls, game_ball_count(&s_g),
             s_max_balls, s_caught[GAME_ITEM_SPLIT], s_caught[GAME_ITEM_WIDE], s_caught[GAME_ITEM_NARROW],
             s_caught[GAME_ITEM_SHOOT], s_shots, s_levels);
    const size_t len = strlen(buf);
    if (len < n)
        snprintf(buf + len, n - len, " accel=%d/%d/%d mg reads=%" PRIu32 " tilt=%d moves=%" PRIu32 " dropped=%" PRIu32,
                 s_acc_last.x, s_acc_last.y, s_acc_last.z, s_acc_reads, tilt_rate(&s_tilt, 0), s_tilt_loops,
                 s_tilt.n_dropped);
}

static const app_game_t k_inkpulse = {
    .name = "game",
    .tick_hz = GAME_TICK_HZ,
    .uses_accel = true,
    .start = inkpulse_start,
    .input = inkpulse_input,
    .frozen = inkpulse_frozen,
    .tick = inkpulse_tick,
    .render = inkpulse_render,
    .quiet = inkpulse_quiet,
    .restarted = inkpulse_restarted,
    .request_break = inkpulse_request_break,
    .state = inkpulse_state,
    .exit = inkpulse_exit,
    .log = inkpulse_log,
};

const app_game_t *inkpulse_game(void) { return &k_inkpulse; }
