/* starfall.h — STARFALL, a tap-only missile-defence game for a 400×240 1bpp e-paper screen (pure C11, no target headers).
 *
 * Meteors fall from the top as 1-px trails that grow towards six domes and two flak towers on the ground. The player taps
 * a point; a flak shell flies there from the nearer tower and bursts into a ring that grows in steps; any meteor head
 * inside a ring is destroyed and bursts itself (chain reactions). Waves get faster and denser and add splitting meteors
 * and a drifter that crosses the sky dropping meteors. Between waves a bonus count for standing domes and unused shells
 * is the natural stop where the panel gets its clean. Game over when every dome is gone.
 *
 * E-paper rules behind the design (docs/plan.md §13): trails are drawn once and stay (cheap); a destroyed trail is erased
 * gradually from its tail, not all at once (black→white is the weak direction); rings step their radius and hold, so each
 * radius gets time to darken; the number of live movers is capped because a scan's cost is the bounding band of
 * everything that changed.
 *
 * Fixed 200 Hz tick, integer maths, its own xorshift RNG; same seed + same inputs = same game. */
#ifndef STARFALL_H
#define STARFALL_H

#include <stdbool.h>
#include <stdint.h>

#define SF_TICK_HZ 200
#define SF_FX 256 /* fixed point: 1 line step = 256 units */

/* Screen layout (logical 400×240). */
#define SF_HUD_H 12      /* score and wave number above this row */
#define SF_SPAWN_Y 13    /* meteors start on this row */
#define SF_GROUND_Y 230  /* ground fills rows SF_GROUND_Y..239 */
#define SF_AIM_MAX_Y 206 /* taps below this row aim at this row (shells must burst above the domes) */
#define SF_DOMES 6
#define SF_TOWERS 2
#define SF_DOME_R 12 /* dome: half ring of radius 12 standing on the ground */
#define SF_TOWER_TOP_Y 214

#define SF_METEOR_MAX 24 /* slots: falling meteors and trails still fading */
#define SF_SHELL_MAX 4   /* slots: shells in flight and their fading trails */
#define SF_BURST_MAX 8
#define SF_EVENT_MAX 32

/* Burst rings: radius grows by SF_RING_STEP every SF_RING_STEP_MS up to the kind's maximum, holds, then vanishes. */
#define SF_RING_STEP 4
#define SF_RING_STEP_MS 120
#define SF_RING_T 2 /* ring thickness, px */

typedef enum { SF_BURST_SHELL, SF_BURST_CHAIN, SF_BURST_IMPACT } sf_burst_kind_t;

/* Run-time tuning; defaults from sf_default_tuning(). */
typedef struct {
    uint8_t shells_per_tower; /* per wave */
    uint16_t shell_speed;     /* px/s (at least 1) */
    uint16_t fade_steps_s;    /* trail erase speed from the tail, steps/s; 0 = trails stay until the wave ends */
    uint8_t max_bursts;       /* live rings at once (≤ SF_BURST_MAX); a chain burst beyond it is skipped */
    uint8_t max_shells;       /* shells in flight at once (≤ SF_SHELL_MAX) */
    uint8_t max_falling;      /* cap on falling meteors at once, over every wave's own limit */
    bool auto_start;          /* start the next wave by itself after the bonus (demo) */
    bool shell_trail;         /* draw the shell's dotted trail (else only its head) */
} sf_tuning_t;

sf_tuning_t sf_default_tuning(void);

/* What a wave throws at you (sf_wave()). */
typedef struct {
    uint8_t count;       /* meteors dropped from the top (children of splits and drifter drops come on top) */
    uint8_t speed;       /* px/s along the trail */
    uint8_t max_falling; /* falling at once */
    uint8_t split_pct;   /* chance a meteor splits on the way down */
    uint8_t drifters;    /* drifters crossing during the wave */
    uint16_t gap_ms;     /* mean time between drops */
} sf_wave_t;

sf_wave_t sf_wave(int wave);

typedef enum {
    SF_EV_TAP,          /* touch-down while playing; arg: 1 = a shell went, 0 = nothing (no shells, or too many up) */
    SF_EV_BURST,        /* arg: sf_burst_kind_t */
    SF_EV_METEOR_DOWN,  /* a meteor destroyed; arg: chain depth (0 = by a shell's ring) */
    SF_EV_SPLIT,        /* arg: number of children */
    SF_EV_DRIFTER_IN,   /* a drifter enters */
    SF_EV_DRIFTER_DOWN, /* a drifter destroyed */
    SF_EV_DOME_LOST,    /* arg: domes left */
    SF_EV_TOWER_LOST,   /* arg: tower index */
    SF_EV_WAVE_START,   /* arg: wave */
    SF_EV_WAVE_CLEAR,   /* arg: wave */
    SF_EV_BONUS_TICK,   /* arg: 0 = a dome counted, 1 = a shell counted */
    SF_EV_DOME_REBUILT,
    SF_EV_GAME_OVER,
    SF_EV_PAUSE, /* arg: 1 = paused, 0 = resumed */
    SF_EV_COUNT
} sf_event_type_t;

typedef struct {
    uint8_t type, arg;
} sf_event_t;

typedef enum {
    SF_ST_READY,  /* "WAVE n" shown, waiting for a tap (or auto start) */
    SF_ST_PLAY,
    SF_ST_BONUS,  /* wave cleared: bonus count, then READY */
    SF_ST_PAUSED,
    SF_ST_OVER,
} sf_state_t;

typedef struct {
    bool tap;          /* touch-down edge this tick (fires while playing; starts, resumes or restarts otherwise) */
    int16_t x, y;      /* where (meaningful with tap) */
    bool start;        /* UP: start a wave, resume, restart — never fires */
    bool pause;        /* DOWN: pause / resume */
} sf_input_t;

typedef struct {
    int16_t x0, y0, x1, y1; /* the trail's line: start → target */
    int16_t n;              /* steps of that line */
    int16_t tail;           /* first step still drawn */
    int32_t pos;            /* head, in steps × SF_FX */
    int32_t vel;            /* steps × SF_FX per tick */
    int16_t split_at;       /* step where it splits (0 = never) */
    uint8_t state;          /* 0 free, 1 falling, 2 fading (destroyed or landed; tail catching up with the head) */
    uint8_t target;         /* 0..5 dome, 6..7 tower */
    uint8_t depth;          /* chain depth of the burst that destroyed it */
} sf_meteor_t;

typedef struct {
    int16_t x0, y0, x1, y1, n, tail;
    int32_t pos, vel;
    uint8_t state; /* 0 free, 1 flying, 2 fading */
} sf_shell_t;

typedef struct {
    int16_t x, y;
    uint16_t age;  /* ticks */
    uint8_t kind;  /* sf_burst_kind_t */
    uint8_t depth; /* chain depth: meteors it destroys burst with depth + 1 */
    bool active;
} sf_burst_t;

typedef struct {
    int32_t x;      /* px × SF_FX, left edge */
    int16_t y;
    int8_t dir;     /* +1 → right, -1 ← left */
    uint16_t drop_ticks;
    bool active;
} sf_drifter_t;

typedef struct {
    sf_state_t state;
    sf_tuning_t tune;
    uint32_t rng;
    uint32_t tick;      /* ticks since start, not counting pauses */
    uint32_t score;
    uint16_t wave;      /* 1-based */
    uint16_t waves_cleared;
    bool dome_up[SF_DOMES];
    bool tower_up[SF_TOWERS];
    uint8_t shells[SF_TOWERS];
    /* Wave progress. */
    uint8_t to_drop, drifters_left;
    uint32_t next_drop_tick, next_drifter_tick;
    uint32_t state_ticks;   /* ticks in the current state */
    uint8_t bonus_domes, bonus_shells; /* counted so far in BONUS */
    bool rebuilt;           /* a dome was rebuilt in this BONUS */
    bool break_asked;       /* sf_request_break: pause on the next step in PLAY */
    sf_meteor_t meteors[SF_METEOR_MAX];
    sf_shell_t shellv[SF_SHELL_MAX];
    sf_burst_t bursts[SF_BURST_MAX];
    sf_drifter_t drifter;
    sf_event_t events[SF_EVENT_MAX];
    int n_events;
    /* Statistics (for the headless tool and the device log). */
    uint16_t peak_falling, peak_bursts, peak_shells;
    uint32_t meteors_down, impacts, shots;
} sf_game_t;

void sf_start(sf_game_t *g, uint32_t seed, const sf_tuning_t *tune);
/* Same, starting at wave `wave` (≥ 1; for tuning and tests). */
void sf_start_at(sf_game_t *g, uint32_t seed, int wave, const sf_tuning_t *tune);
void sf_step(sf_game_t *g, const sf_input_t *in);
void sf_render(const sf_game_t *g, uint8_t *fb);

/* True while the panel may be cleaned (any state but PLAY). */
bool sf_wants_quiet(const sf_game_t *g);
/* Ask for a break at the next chance: in play, the next sf_step pauses (a natural stop, with its pause event). */
void sf_request_break(sf_game_t *g);

/* Geometry, shared with the demo player and tests. */
int sf_dome_x(int i);
int sf_tower_x(int i);
/* Current radius of a burst (0 once it is over). */
int sf_burst_radius(const sf_burst_t *b);
/* Largest radius a ring of this kind (sf_burst_kind_t) reaches. */
int sf_burst_rmax(int kind);
/* Head position of a falling meteor / flying shell, px. */
void sf_meteor_head(const sf_meteor_t *m, int *x, int *y);
void sf_shell_head(const sf_shell_t *s, int *x, int *y);
int sf_domes_left(const sf_game_t *g);
int sf_falling(const sf_game_t *g);
int sf_live_bursts(const sf_game_t *g);
int sf_live_shells(const sf_game_t *g);
/* A hash of the game state (replay tests), field by field: a new state field must be added to it. */
uint32_t sf_hash(const sf_game_t *g);
const char *sf_event_name(int type);

#endif
