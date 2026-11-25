/* inkwell.h — INKWELL, a tilt maze for a 400×240 1bpp e-paper screen (pure C11, no target headers). D44, plan §15.
 *
 * Tilt the unit to roll a ball through a maze of wall tiles, past holes (the ink wells), to the goal. One stage is one
 * screen: a 20 × 11 grid of 20 px tiles under a 20 px HUD. A hole swallows the ball (a ball lost, back to the stage's
 * start); the goal clears the stage; the stage timer running out also costs a ball. Score: 100 per stage plus 10 per
 * second left. After the last stage the next lap starts with less time per stage.
 *
 * E-paper rules behind the design: everything but the ball is static (drawn once with the stage's full refresh); a
 * ball at rest must stay exactly still (rest snap), so a level unit drives no pixels; the ball vanishes at once over a
 * hole (no shrinking animation, which would draw grey); every stage ends in a natural stop for the panel's clean.
 *
 * Fixed 200 Hz tick, integer maths; same inputs = same game (no randomness in the rules). */
#ifndef INKWELL_H
#define INKWELL_H

#include <stdbool.h>
#include <stdint.h>

#define IW_TICK_HZ 200
#define IW_FX 65536 /* positions in px × IW_FX; velocities in px × IW_FX per tick */

/* Layout (logical 400×240). */
#define IW_HUD_H 20
#define IW_TILE 20
#define IW_COLS 20
#define IW_ROWS 11
#define IW_PF_Y IW_HUD_H /* playfield: x 0..399, y IW_PF_Y..239 */

#define IW_BALL_R 6       /* 12 px ball, as INKPULSE's (D15) */
#define IW_HOLE_R 8       /* drawn radius */
#define IW_HOLE_FALL_R 7  /* the ball falls when its centre is this close to the hole's centre */
#define IW_HOLE_PULL_R 11 /* within this the hole pulls the ball in */
#define IW_GOAL_R 8       /* the stage clears when the ball's centre is this close to the goal's centre */

/* Physics. */
#define IW_ACCEL_PX_S2 300 /* at full tilt */
#define IW_PULL_PX_S2 160  /* a hole's pull near its edge */
#define IW_SPEED_MAX 90    /* px/s cap (between D15's 75 and the demo's 105, D37) */
#define IW_DAMP_SHIFT 7    /* rolling friction: v -= v / 2^IW_DAMP_SHIFT per tick (half-life ~0.44 s) */
#define IW_REST_SPEED 3    /* px/s: with no tilt, slower than this = at rest */
#define IW_BOUNCE_PCT 40   /* wall restitution */
#define IW_CLICK_MIN 12    /* px/s: wall impacts slower than this make no sound */

#define IW_BALLS 5
#define IW_BREAK_MS 2200  /* quiet time after a ball lost or a stage cleared (the panel's clean) */
#define IW_TICK_LAST_S 10 /* the timer ticks every second in the last seconds */
#define IW_EVENT_MAX 8

typedef struct {
    const char *rows[IW_ROWS]; /* IW_COLS chars each: '#' wall, '.' floor, 'O' hole, 'S' start, 'G' goal */
    uint16_t time_s;           /* time limit on lap 1 */
} iw_stage_t;

int iw_stage_count(void);
const iw_stage_t *iw_stage(int n); /* 1..iw_stage_count(), NULL otherwise */

typedef enum {
    IW_EV_START,     /* the ball starts rolling; arg: stage */
    IW_EV_WALL,      /* the ball hit a wall; arg: impact speed px/s (capped at 255) */
    IW_EV_HOLE,      /* the ball fell into a hole; arg: balls left */
    IW_EV_TIME_UP,   /* the stage timer ran out; arg: balls left */
    IW_EV_TIME_TICK, /* one of the last seconds; arg: seconds left */
    IW_EV_GOAL,      /* stage cleared; arg: stage */
    IW_EV_LAP,       /* the last stage cleared, a new lap begins; arg: lap */
    IW_EV_GAME_OVER,
    IW_EV_PAUSE, /* arg: 1 = paused, 0 = resumed */
    IW_EV_COUNT
} iw_event_type_t;

typedef struct {
    uint8_t type, arg;
} iw_event_t;

typedef enum {
    IW_ST_READY,  /* the stage is shown, the ball waits at the start for a tap */
    IW_ST_PLAY,
    IW_ST_BREAK,  /* after a ball lost or a stage cleared: nothing moves, then READY */
    IW_ST_PAUSED,
    IW_ST_OVER,
} iw_state_t;

typedef struct {
    int16_t tx, ty; /* tilt in permille, -1000..1000 (tilt.h): +x = right edge down, +y = bottom edge down */
    bool tap;       /* edge: start, resume or restart */
    bool pause;     /* edge: pause / resume */
} iw_input_t;

typedef struct {
    iw_state_t state;
    uint16_t stage; /* 1-based */
    uint16_t lap;   /* 1-based */
    uint8_t balls;
    uint32_t score;
    uint32_t tick;        /* ticks since start */
    uint32_t state_ticks; /* ticks in the current state */
    uint32_t time_left;   /* stage timer, ticks */
    int32_t x, y;         /* ball centre, px × IW_FX */
    int32_t vx, vy;       /* px × IW_FX per tick */
    bool visible;         /* false once the ball fell into a hole (until the restart) */
    bool next_stage;      /* the break follows a goal: the next stage is loaded already (its maze shows in the break) */
    bool break_asked;     /* iw_request_break: pause on the next step in play */
    iw_event_t events[IW_EVENT_MAX];
    int n_events;
    /* Statistics. */
    uint32_t walls, holes, goals;
} iw_game_t;

void iw_start(iw_game_t *g);
/* Same, at stage n (1..iw_stage_count(); out of range = 1), for tests and the PC's --stage. */
void iw_start_at(iw_game_t *g, int stage);
void iw_step(iw_game_t *g, const iw_input_t *in);
void iw_render(const iw_game_t *g, uint8_t *fb);

/* True while the panel may be cleaned (any state but PLAY). */
bool iw_wants_quiet(const iw_game_t *g);
/* Ask for a break: in play, the next iw_step pauses. */
void iw_request_break(iw_game_t *g);

/* Tile at column c, row r of stage n ('#' outside the grid). */
char iw_tile(int stage, int c, int r);
/* Time limit of a stage on a lap, s. */
int iw_time_limit_s(int stage, int lap);
/* Ball centre, px (rounded down). */
int iw_ball_px(const iw_game_t *g);
int iw_ball_py(const iw_game_t *g);
/* A hash of the game state (replay tests), field by field. */
uint32_t iw_hash(const iw_game_t *g);
const char *iw_event_name(int type);

#endif
