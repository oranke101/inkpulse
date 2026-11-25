/* game.h — INKPULSE game core. Pure C11, no target headers,
 * no globals: every bit of state lives in game_t, so several instances can run
 * side by side (tests do this).
 *
 * Time: game_step() advances exactly one fixed tick of 1/GAME_TICK_HZ s
 * (200 Hz = 5 ms). Physics never looks at wall-clock time.
 *
 * Units: positions and velocities are fixed point, 1/256 px (GAME_FX).
 * No floating point anywhere in src/game, so runs are bit-exact on every
 * platform (deterministic tests and replays).
 *
 * Display: game_render() draws the whole frame from scratch into a 400x240
 * 1bpp buffer (see fb.h). To learn what changed, keep the previous frame and
 * call fb_dirty_rects(prev, cur, ...).
 *
 * E-ink tuning (docs/plan.md §5): a pixel needs P scans to go fully black (P =
 * the drive's pulse budget: 4 in the driver's default 2 x 4 shape, 6 in the game's 2 x 6),
 * so a ball of size S moving v px per display scan gets about S/v pulses per
 * pixel. Keep v <= S/P for a fully dark ball:
 *     px_per_scan = speed_px_s / scans_per_s
 *     50 px/s, 12 px ball: 2.5 px/scan at 20 scans/s, 5.6 px/scan at 9 scans/s.
 * S/v is optimistic: the leading edge is always under-driven. The PC simulator
 * (targets/pc, `inkpulse_headless sweep`, mean ink of the ball's pixels sampled
 * right after each scan) measured at 20 scans/s: 12 px @ 50 px/s -> 64 % (32 %
 * of pixels fully black), 10 px @ 60 px/s -> 52 %; at 9 scans/s no speed above
 * 25 px/s gets past ~55 %, and 50 px/s gives ~39 %. (Those are 4-pulse numbers.)
 * With 6 pulses at 18 scans/s (`sweep --scans 18 --pulses 6`): 12 px @ 50 px/s
 * -> 42 % (1 % fully black), 12 px @ 25 px/s -> 66 %. Mean ink tracks the dwell
 * time, size / speed: shots (`inkpulse_headless shots`) of 6 x 24 px at 100 px/s
 * (240 ms, like the ball) -> 42 %; 4 x 20 @ 100 -> 37 %, 4 x 30 @ 150 -> 36 %.
 * All tuning knobs are the GAME_* constants below (override with -D).
 */
#ifndef INKPULSE_GAME_H
#define INKPULSE_GAME_H

#include <stdbool.h>
#include <stdint.h>

#include "fb.h"

/* ---- Tuning constants ---------------------------------------------------- */
#ifndef GAME_TICK_HZ
#define GAME_TICK_HZ 200 /* physics ticks per second */
#endif
#define GAME_FX 256 /* fixed-point scale: 1 px = 256 units */

#ifndef GAME_BALL_SIZE
#define GAME_BALL_SIZE 12 /* px, square-ish (corners clipped when drawn) */
#endif
/* Start speed of a serve: stages come in zones of GAME_ZONE_STAGES; each zone starts 2.5 px/s faster than the one
 * before (50, 52, 55, 57, 60 px/s), and each finished lap of all stages adds GAME_BALL_SPEED_LAP, up to
 * GAME_BALL_SPEED_START_MAX. On top of that comes the speed creep below, up to GAME_BALL_SPEED_MAX. */
#ifndef GAME_BALL_SPEED_BASE
#define GAME_BALL_SPEED_BASE 50 /* px/s in zone 1 */
#endif
#define GAME_ZONE_STAGES 10
#define GAME_BALL_SPEED_ZONE_X2 5 /* px/s added per zone, times 2 */
#define GAME_BALL_SPEED_LAP 5     /* px/s added per finished lap */
#ifndef GAME_BALL_SPEED_START_MAX
#define GAME_BALL_SPEED_START_MAX 70
#endif
#ifndef GAME_BALL_SPEED_MAX
#define GAME_BALL_SPEED_MAX 75 /* px/s cap: faster, the 12 px ball gets too few pulses per pixel and looks too light (D15) */
#endif
#ifndef GAME_SPEEDUP_HITS
/* Arcade-style creep: every this many paddle hits the ball gets GAME_SPEEDUP_STEP px/s faster, up to
 * GAME_BALL_SPEED_MAX (kept at 75 so the ball stays dark enough on e-paper). Losing a ball's life resets to the level speed. */
#define GAME_SPEEDUP_HITS 6
#endif
#ifndef GAME_SPEEDUP_STEP
#define GAME_SPEEDUP_STEP 2
#endif
/* The unattended demo's speeds (game_demo_tuning(), D37): a faster ball and creep than the game's so the showcase looks
 * lively — serve 70 px/s in zone 1 (+2.5 per zone and +5 per lap, up to 90), +5 px/s every 2 paddle hits up to 105.
 * Chosen on the device: 120 looked shaky; the simulator gives the ball ~25 % mean ink at 105 (31 % at 75). */
#ifndef GAME_DEMO_SPEED_BASE
#define GAME_DEMO_SPEED_BASE 70
#endif
#ifndef GAME_DEMO_SPEED_START_MAX
#define GAME_DEMO_SPEED_START_MAX 90
#endif
#ifndef GAME_DEMO_SPEED_MAX
#define GAME_DEMO_SPEED_MAX 105
#endif
#ifndef GAME_DEMO_SPEEDUP_HITS
#define GAME_DEMO_SPEEDUP_HITS 2
#endif
#ifndef GAME_DEMO_SPEEDUP_STEP
#define GAME_DEMO_SPEEDUP_STEP 5
#endif
#ifndef GAME_ITEM_ROUND_ROBIN
/* 1 = item types drop in turn (split, wide, narrow, shoot, …) instead of at random — for the demo, so every item shows. */
#define GAME_ITEM_ROUND_ROBIN 0
#endif
/* GAME_ITEM_DROP_ONE_IN, GAME_ITEM_ROUND_ROBIN, GAME_SPEEDUP_HITS and GAME_SPEEDUP_STEP are the defaults of the run-time
 * tuning (game_tuning_t below): one firmware can start either the normal game or the demo's livelier settings. */
#ifndef GAME_PADDLE_W
#define GAME_PADDLE_W 56
#endif
#define GAME_PADDLE_H 8
#define GAME_PADDLE_Y 222 /* top edge of the paddle */
#ifndef GAME_PADDLE_KEY_SPEED
#define GAME_PADDLE_KEY_SPEED 240 /* px/s while left/right is held */
#endif
#ifndef GAME_PADDLE_TILT_SPEED
#define GAME_PADDLE_TILT_SPEED 240 /* px/s at full tilt (plan §14) */
#endif
#ifndef GAME_PADDLE_TOUCH_SPEED
#define GAME_PADDLE_TOUCH_SPEED 800 /* px/s max when chasing a touch target */
#endif
#ifndef GAME_BREAK_MS
/* Quiet time after life lost / level clear / pause / auto break. Covers the
 * device's idle wash (1.5 s idle + ~0.6 s) and a deferred FULL (~2.2 s). */
#define GAME_BREAK_MS 2200
#endif
#define GAME_BREAK_TICKS (GAME_BREAK_MS * GAME_TICK_HZ / 1000)
#ifndef GAME_AUTO_BREAK_MS
/* Default of game_tuning_t.auto_break_s (in ms here, whole seconds, <= 255 s): a player who never misses would never give
 * the panel a break. After this much play without a break, the game freezes for one break as soon as the ball is moving
 * up (away from the player). The PC game and the device turn it off (the device cleans on its own schedule,
 * targets/sticky/main/clean_rule.h); tests and the headless tool keep it. */
#define GAME_AUTO_BREAK_MS 20000
#endif
#ifndef GAME_BREAK_WAIT_MAX_MS
/* A requested break waits for every ball to move away from the player, but at most this long — with three balls that
 * wait has no natural bound (measured worst 55 s), and the device's safety refresh relies on getting its break. */
#define GAME_BREAK_WAIT_MAX_MS 10000
#endif
#define GAME_BREAK_WAIT_MAX_TICKS (GAME_BREAK_WAIT_MAX_MS * GAME_TICK_HZ / 1000)
#define GAME_LIVES 3

/* ---- Layout (px) ----------------------------------------------------------- */
#define GAME_HUD_H 18   /* rows 0..17: score, level, lives */
#define GAME_WALL 4     /* wall thickness */
#define GAME_PF_LEFT GAME_WALL
#define GAME_PF_RIGHT (FB_W - GAME_WALL)    /* exclusive */
#define GAME_PF_TOP (GAME_HUD_H + GAME_WALL) /* first row inside the top wall */
#define GAME_BRICK_COLS 10
#define GAME_BRICK_ROWS 7 /* the 7th row ends at y = 133 */
#define GAME_BRICK_W 37
#define GAME_BRICK_H 12
#define GAME_BRICK_GAP 2
#define GAME_BRICK_X0 (GAME_PF_LEFT + 2)
#define GAME_BRICK_Y0 (GAME_PF_TOP + 16)

/* ---- Bricks and stages ------------------------------------------------------
 * brick_hp holds the hits a brick still takes: 0 = gone, 1..GAME_BRICK_HP_MAX, or GAME_BRICK_SOLID for an unbreakable
 * brick (bounces balls, absorbs shots, gives no score and is not counted in bricks_left). An item brick is a one-hit
 * brick whose bit is set in brick_item[row] (bit c = column c): when destroyed it drops an item whenever an item slot
 * is free and it is not the stage's last brick. */
#define GAME_BRICK_HP_MAX 3
#define GAME_BRICK_SOLID 255
static inline bool game_brick_breakable(uint8_t hp) { return hp != 0 && hp != GAME_BRICK_SOLID; }
/* Screen position (px) of the brick cell in column c / row r. */
static inline int32_t game_brick_x(int c) { return GAME_BRICK_X0 + c * (GAME_BRICK_W + GAME_BRICK_GAP); }
static inline int32_t game_brick_y(int r) { return GAME_BRICK_Y0 + r * (GAME_BRICK_H + GAME_BRICK_GAP); }

/* Background (bg.h): the stage's pattern fills playfield rows GAME_BG_Y0 <= y < GAME_BG_Y1 — not the paddle band and
 * below, the most-driven rows of the panel, where a moving paddle would redraw pattern pixels all the time. Every live
 * brick cell, ball, item and shot keeps a white margin of GAME_BG_HALO px; so does the centre message box. */
#define GAME_BG_Y0 GAME_PF_TOP
#define GAME_BG_Y1 (GAME_PADDLE_Y - 4)
#define GAME_BG_HALO 2

/* One stage (stages.c): the layout, one string of GAME_BRICK_COLS characters per row, top row first —
 * '.' empty, '1' '2' '3' hits, '#' unbreakable, '*' item brick — and its background pattern id (bg_pattern_t). */
typedef struct {
    char rows[GAME_BRICK_ROWS][GAME_BRICK_COLS + 1];
    uint8_t pattern;
} game_stage_t;
/* Stage data, level 1..game_level_count(). */
const game_stage_t *game_stage(int level);
#define GAME_MSG_Y 162 /* top of the centre message box (39 px tall): below the 7th brick row and the device hint, above
                          the resting ball (top at y = 210) */

/* ---- Input ------------------------------------------------------------------- */
#define GAME_NO_TARGET INT16_MIN
typedef struct {
    int16_t target_x; /* desired paddle centre in px (touch drag), or GAME_NO_TARGET */
    bool left, right; /* held */
    int16_t tilt;     /* paddle rate from tilt (tilt.h), permille of GAME_PADDLE_TILT_SPEED, -1000..1000; 0 = none */
    bool launch;      /* pressed since the previous step (edge) */
    bool pause;       /* pressed since the previous step (edge): toggles pause */
    bool fire;        /* edge: fires a pair of shots while the shooter is active, else ignored */
} game_input_t;

/* ---- Events (for sound), valid until the next game_step() ------------------ */
typedef enum {
    GAME_EV_PADDLE,          /* arg: 0 */
    GAME_EV_WALL,            /* arg: 0 */
    GAME_EV_BRICK_HIT,       /* brick hit but not destroyed; arg: row (0 = top) */
    GAME_EV_BRICK_DESTROYED, /* arg: row (0 = top) */
    GAME_EV_LIFE_LOST,       /* arg: lives left */
    GAME_EV_LEVEL_CLEAR,     /* arg: level just cleared */
    GAME_EV_GAME_OVER,
    GAME_EV_LAUNCH,
    GAME_EV_PAUSE,       /* arg: 1 = paused, 0 = resumed */
    GAME_EV_ITEM_DROP,   /* arg: item type (game_item_t) */
    GAME_EV_ITEM_CATCH,  /* arg: item type */
    GAME_EV_SHOT,        /* a pair of shots fired; arg: 0 */
    GAME_EV_BALL_LOST,   /* one of several balls lost, no life lost; arg: balls left */
    GAME_EV_EFFECT_END,  /* arg: item type whose effect ran out */
    GAME_EV_BRICK_SOLID, /* an unbreakable brick was hit; arg: row (0 = top) */
    GAME_EV_GAME_WON,    /* the last stage was cleared (after its GAME_EV_LEVEL_CLEAR); arg: laps finished */
    GAME_EV_COUNT
} game_event_type_t;

typedef struct {
    uint8_t type; /* game_event_type_t */
    uint8_t arg;
} game_event_t;

#define GAME_EVENT_MAX 32 /* up to 3 balls + 4 shots can all bounce/hit in one tick */

/* ---- Items ---------------------------------------------------------------------
 * A destroyed brick drops an item with probability 1/GAME_ITEM_DROP_ONE_IN (game
 * rng). Items fall straight down and are caught by touching the paddle. They
 * are drawn as a chunky icon inside an octagonal frame (bricks are rectangles). */
typedef enum {
    GAME_ITEM_SPLIT,  /* every ball spawns copies, up to GAME_BALL_MAX */
    GAME_ITEM_WIDE,   /* paddle GAME_PADDLE_W_WIDE for GAME_SIZE_MS of play */
    GAME_ITEM_NARROW, /* paddle GAME_PADDLE_W_NARROW for GAME_SIZE_MS of play */
    GAME_ITEM_SHOOT,  /* fire edges launch shots for GAME_SHOOT_MS of play */
    GAME_ITEM_COUNT
} game_item_t;

#define GAME_BALL_MAX 3
#define GAME_ITEM_MAX 2 /* falling at once */
#define GAME_SHOT_MAX 4
#ifndef GAME_ITEM_DROP_ONE_IN
#define GAME_ITEM_DROP_ONE_IN 8
#endif
#define GAME_ITEM_W 24 /* frame size; 2 px strokes */
#define GAME_ITEM_H 18
#ifndef GAME_ITEM_SPEED
#define GAME_ITEM_SPEED 40 /* px/s falling */
#endif
#define GAME_PADDLE_W_WIDE 84
#define GAME_PADDLE_W_NARROW 36
#ifndef GAME_SIZE_MS
#define GAME_SIZE_MS 15000 /* wide/narrow paddle, play time only */
#endif
#ifndef GAME_SHOOT_MS
#define GAME_SHOOT_MS 10000 /* shooter, play time only */
#endif
/* Shots: filled bars. Size/speed chosen with `inkpulse_headless shots` so a shot
 * is about as dark on the panel as a 12 px ball at 50 px/s (see headless.c). */
#ifndef GAME_SHOT_W
#define GAME_SHOT_W 4
#endif
#ifndef GAME_SHOT_H
#define GAME_SHOT_H 14
#endif
#ifndef GAME_SHOT_SPEED
#define GAME_SHOT_SPEED 70 /* px/s upward — 4×14 at 70: mean ink 38 % (ball 42 %) at 18 scans/s, 6 pulses; 6×24 looked too big (2026-11-21) */
#endif

typedef struct {
    int32_t x, y;   /* top-left, 1/256 px */
    int32_t vx, vy; /* 1/256 px per tick */
    bool active;
} game_ball_t;

typedef struct {
    int32_t x, y; /* top-left, 1/256 px */
    uint8_t type; /* game_item_t */
    bool active;
} game_drop_t;

typedef struct {
    int32_t x, y; /* top-left, 1/256 px */
    int32_t vy;   /* 1/256 px per tick (negative = up) */
    bool active;
} game_shot_t;

/* ---- Tuning chosen when a game starts ------------------------------------------ */
typedef struct {
    uint8_t item_one_in;   /* a destroyed brick drops an item with probability 1/item_one_in (>= 1) */
    bool item_round_robin; /* item types in turn instead of at random */
    uint8_t speedup_hits;  /* paddle hits per speed-up (>= 1) */
    uint8_t speedup_step;  /* px/s per speed-up */
    uint8_t auto_break_s;  /* play this long without a break → one break while the balls move up; 0 = never (PC, device) */
    uint8_t speed_base;      /* px/s serve speed in zone 1, first lap (the zone and lap steps come on top) */
    uint8_t speed_start_max; /* px/s highest serve speed */
    uint8_t speed_max;       /* px/s cap of the speed creep; 0 in any of the three = the defaults */
} game_tuning_t;
/* The defaults (the GAME_* constants above) and the unattended demo's settings (items at 1/2 and in turn so every item
 * shows; a faster ball and speed creep, GAME_DEMO_SPEED_*; D15, D16, D37). */
game_tuning_t game_default_tuning(void);
game_tuning_t game_demo_tuning(void);

/* ---- State --------------------------------------------------------------------- */
typedef enum {
    GAME_ST_BREAK,  /* timed quiet period, then READY */
    GAME_ST_READY,  /* ball rests on the paddle, waiting for launch */
    GAME_ST_PLAY,
    GAME_ST_PAUSED,
    GAME_ST_OVER,
    GAME_ST_WON, /* every stage cleared: "ALL CLEAR", quiet like OVER; launch starts the next lap at stage 1 */
} game_state_t;

typedef struct {
    uint8_t state;     /* game_state_t */
    uint8_t level;     /* 1-based */
    uint8_t lives;
    uint8_t lap;       /* laps of all stages finished (0 in the first run); score and lives carry over */
    game_tuning_t tune; /* set at game start; kept when a new game starts after game over */
    uint32_t score;
    uint32_t rng;
    uint32_t tick;     /* ticks since game_init */
    uint32_t break_ticks; /* remaining quiet ticks (input ignored while > 0) */
    uint32_t play_ticks;  /* ticks played since the last break */
    bool break_requested; /* take a break once every ball moves up (or after GAME_BREAK_WAIT_MAX_TICKS) */
    uint32_t break_wait;  /* play ticks since the break was requested */

    int32_t paddle_x;  /* left edge, 1/256 px */
    int16_t paddle_w;  /* current width in px (GAME_PADDLE_W unless a size effect runs) */
    int16_t speed_px;  /* current ball speed in px/s (level speed + creep) */
    uint8_t speed_hits; /* paddle hits since the last speed-up */
    uint8_t drop_seq;  /* next item type when GAME_ITEM_ROUND_ROBIN */
    game_ball_t balls[GAME_BALL_MAX]; /* slot 0 is the serve ball; slots stay put while active */
    int32_t ball_speed;       /* 1/256 px per tick (magnitude, shared by all balls) */

    game_drop_t items[GAME_ITEM_MAX];
    game_shot_t shots[GAME_SHOT_MAX];
    uint8_t size_item;    /* GAME_ITEM_WIDE / GAME_ITEM_NARROW, or GAME_ITEM_COUNT = none */
    uint32_t size_ticks;  /* play ticks left of the size effect */
    uint32_t shoot_ticks; /* play ticks left of the shooter effect */

    uint8_t brick_hp[GAME_BRICK_ROWS][GAME_BRICK_COLS]; /* 0 = gone, 1..3 hits left, GAME_BRICK_SOLID */
    uint16_t brick_item[GAME_BRICK_ROWS];               /* bit c: the brick in column c is an item brick */
    uint16_t bricks_left;                               /* breakable bricks left */

    char msg[16]; /* centre message ("" = none) */

    game_event_t events[GAME_EVENT_MAX];
    uint8_t n_events;
    uint32_t event_mask; /* bit (1u << type) for every event this step */
} game_t;

void game_init(game_t *g, uint32_t seed);
/* A new game that starts at the given stage (1..game_level_count(); out of range = 1). For tests, the PC frontend's
 * --stage and the device's stage tour. game_init() is game_start_at(g, seed, 1). */
void game_start_at(game_t *g, uint32_t seed, int stage);
/* The same with a given tuning (NULL = defaults; out-of-range values are replaced by the defaults). */
void game_start_tuned(game_t *g, uint32_t seed, int stage, const game_tuning_t *tune);
void game_step(game_t *g, const game_input_t *in);
void game_render(const game_t *g, uint8_t *fb);

/* True while the game promises not to change the framebuffer: during a break
 * (after life lost, level clear, game start), while paused, on game over and on "all clear".
 * Physics is frozen and paddle input ignored. The device can wash then. */
bool game_wants_quiet(const game_t *g);
/* Ticks the framebuffer is guaranteed to stay unchanged whatever the input
 * (0 when not in a break). Paused/game over stay quiet after this until input. */
uint32_t game_quiet_ticks_left(const game_t *g);
/* True when a step from state `before` to `after` started a new game (from GAME OVER) or the next lap (from ALL CLEAR).
 * Both screens are quiet, so the device counts it as a new stop of its own (a FULL for the new picture); the new game
 * begins with a break, so nothing moves before that FULL is over. */
bool game_restart_step(uint8_t before, uint8_t after);

/* Ask for a break (e.g. the device wants to run a deferred safety refresh).
 * In play, the game freezes for GAME_BREAK_TICKS as soon as every ball is
 * moving up (away from the player); otherwise at once. The auto break uses the
 * same rule. Items, shots and effect timers are frozen during breaks. */
void game_request_break(game_t *g);

/* Override the ball speed (px/s) for the current level; for tuning and tests.
 * The level's default speed is restored on the next level. */
void game_set_ball_speed(game_t *g, int32_t px_per_s);
/* Start speed of a level in px/s with the default tuning, in the first lap and in a given lap (0 = first). A game's
 * serve speed comes from its tuning (game_tuning_t.speed_base, speed_start_max). */
int32_t game_level_speed(int level);
int32_t game_lap_speed(int level, int lap);

/* FNV-1a hash of the full simulation state (for replay tests). */
uint32_t game_hash(const game_t *g);

/* True while the shooter effect runs (a fire edge then launches shots). */
bool game_shooter_active(const game_t *g);
/* Number of active balls. */
int game_ball_count(const game_t *g);

int game_level_count(void);
const char *game_event_name(int type);

#endif
