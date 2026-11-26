/* test_iw_demo.c — INKWELL computer player: it plays whole games, reaches the goal on every stage, and is fallible. */
#include <stdio.h>

#include "inkwell.h"
#include "iw_demo.h"

#include "test_game_util.h"

typedef struct {
    uint32_t goals, holes, timeups, ticks, hash;
} run_t;

static run_t play(uint32_t seed) {
    static iw_game_t g;
    iw_demo_t d;
    iw_start(&g);
    iw_demo_init(&d, seed);
    run_t r = {0};
    while (g.state != IW_ST_OVER && r.ticks < 3600u * IW_TICK_HZ) {
        iw_input_t in = {0};
        iw_demo_input(&d, &g, &in);
        iw_step(&g, &in);
        for (int k = 0; k < g.n_events; k++) r.timeups += g.events[k].type == IW_EV_TIME_UP;
        r.ticks++;
    }
    r.goals = g.goals;
    r.holes = g.holes;
    r.hash = iw_hash(&g);
    return r;
}

static void test_games(void) {
    uint32_t sum = 0, min = 1000, max = 0;
    const int seeds = 12;
    for (int s = 1; s <= seeds; s++) {
        const run_t r = play((uint32_t)s * 31 + 7);
        CHECKF(r.timeups == 0, "seed %d: %u time ups", s, (unsigned)r.timeups);
        CHECKF(r.holes == IW_BALLS, "seed %d: game did not end by holes (%u)", s, (unsigned)r.holes);
        sum += r.goals;
        if (r.goals < min) min = r.goals;
        if (r.goals > max) max = r.goals;
        const run_t again = play((uint32_t)s * 31 + 7);
        CHECKF(again.hash == r.hash && again.ticks == r.ticks, "seed %d: not repeatable", s);
    }
    /* A showcase length: a few stages at least, not endless (mean ~18 when tuned with 10 stages, 2026-11-25; ~17 with
     * 30, 2026-11-26). */
    CHECKF(sum / seeds >= 8 && sum / seeds <= 40, "mean stages %u", (unsigned)(sum / seeds));
    /* The best game reaches the third group (stages 25-30). With 10 stages this asked for a full lap; with 30 the
     * slips (one in 40 per tile next to a hole) add up to ~8 expected falls before stage 25 against 5 balls, so no
     * game laps the table without retuning the demo (and stages 1-10's numbers with it). Seeing the hardest group
     * now and then is what the showcase needs (best 27 of 30, 2026-11-26). */
    CHECKF(max >= 24, "best game cleared only %u stages", (unsigned)max);
    (void)min;
}

/* The demo keeps playing after a game over (the menu's show mode does): the restarted game counts ticks from 0 again,
 * and the demo must not keep a slip or wobble timed by the old game's ticks (it steered at a stale hole and froze its
 * wobble, so every later game cleared nothing). */
static void test_second_game(void) {
    uint32_t sum = 0;
    const int seeds = 5;
    for (int s = 1; s <= seeds; s++) {
        static iw_game_t g;
        iw_demo_t d;
        iw_start(&g);
        iw_demo_init(&d, (uint32_t)s);
        int overs = 0;
        for (uint32_t t = 0; t < 7200u * IW_TICK_HZ && overs < 2; t++) {
            iw_input_t in = {0};
            const bool was_over = g.state == IW_ST_OVER;
            iw_demo_input(&d, &g, &in);
            iw_step(&g, &in);
            if (!was_over && g.state == IW_ST_OVER && ++overs == 2) sum += g.goals;
        }
        CHECKF(overs == 2, "seed %d: second game did not end", s);
    }
    CHECKF(sum / seeds >= 8, "second games: mean stages %u", (unsigned)(sum / seeds));
}

/* Without slips (a stage at a time, plenty of balls) it can clear every stage: each layout is playable. */
static void test_every_stage_playable(void) {
    for (int n = 1; n <= iw_stage_count(); n++) {
        bool cleared = false;
        for (uint32_t seed = 1; seed <= 6 && !cleared; seed++) {
            static iw_game_t g;
            iw_demo_t d;
            iw_start_at(&g, n);
            iw_demo_init(&d, seed);
            for (uint32_t t = 0; t < 200u * IW_TICK_HZ && g.goals == 0 && g.state != IW_ST_OVER; t++) {
                iw_input_t in = {0};
                iw_demo_input(&d, &g, &in);
                iw_step(&g, &in);
            }
            cleared = g.goals > 0;
        }
        CHECKF(cleared, "stage %d never cleared by the demo", n);
    }
}

int main(void) {
    test_games();
    test_second_game();
    test_every_stage_playable();
    return test_summary("test_iw_demo");
}
