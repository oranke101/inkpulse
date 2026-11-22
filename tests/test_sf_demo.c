/* test_sf_demo.c — the STARFALL computer player plays many waves without breaking anything and is good but not perfect:
 * domes fall already in the first waves (a viewer sees what goes wrong — user, 2026-11-22), games end at different waves,
 * and games still get well past the first waves. */
#include <stdio.h>
#include <string.h>

#include "sf_demo.h"
#include "starfall.h"

#include "test_game_util.h"

#define SEEDS 24
#define MAX_MIN 30 /* simulated minutes per game at most */

static int g_wave_cap = 0;

typedef struct {
    int waves, domes_lost, early_domes_lost, shots, downs, over, cap_broken;
} result_t;

static result_t play(uint32_t seed) {
    static sf_game_t g;
    sf_demo_t d;
    sf_tuning_t t = sf_default_tuning();
    t.auto_start = true;
    sf_start(&g, seed, &t);
    sf_demo_init(&d, seed * 31 + 7);
    result_t r = {0};
    for (uint32_t i = 0; i < (uint32_t)MAX_MIN * 60 * SF_TICK_HZ; i++) {
        sf_input_t in = {0};
        sf_demo_input(&d, &g, &in);
        if (g.state == SF_ST_OVER)
            break; /* one game per seed */
        sf_step(&g, &in);
        for (int k = 0; k < g.n_events; k++)
            if (g.events[k].type == SF_EV_DOME_LOST) {
                r.domes_lost++;
                r.early_domes_lost += g.wave <= 3;
            }
        r.cap_broken |= sf_live_shells(&g) > t.max_shells;
        if (g_wave_cap && g.wave > g_wave_cap)
            break;
    }
    r.waves = g.waves_cleared;
    r.shots = (int)g.shots;
    r.downs = (int)g.meteors_down;
    r.over = g.state == SF_ST_OVER;
    return r;
}

static void test_demo_plays_and_sometimes_loses(void) {
    int overs = 0, lost_any = 0, early_lost = 0, min_w = 1 << 30, max_w = 0, sum_w = 0, early = 0;
    for (uint32_t s = 1; s <= SEEDS; s++) {
        result_t r = play(s);
        printf("seed %2u: waves %2d, domes lost %2d, shots %4d, meteors down %4d%s\n", (unsigned)s, r.waves, r.domes_lost,
               r.shots, r.downs, r.over ? ", game over" : "");
        overs += r.over;
        lost_any += r.domes_lost > 0;
        early_lost += r.early_domes_lost;
        early += r.over && r.waves < 4;
        sum_w += r.waves;
        min_w = r.waves < min_w ? r.waves : min_w;
        max_w = r.waves > max_w ? r.waves : max_w;
        CHECK(r.shots > 0 && r.downs > 0 && !r.cap_broken);
    }
    printf("waves cleared: min %d, mean %.1f, max %d; games over %d/%d; early losses %d; domes lost in waves 1-3: %d\n",
           min_w, (double)sum_w / SEEDS, max_w, overs, SEEDS, early, early_lost);
    CHECK(lost_any >= SEEDS / 2);   /* not perfect: domes fall in most games */
    CHECK(max_w - min_w >= 3);      /* games differ */
    CHECK(early_lost >= SEEDS / 2); /* domes fall in waves 1-3 too: about one per two games */
    CHECK(sum_w >= 5 * SEEDS);      /* still good: mean at least five waves */
    CHECK(early <= SEEDS / 8);      /* rarely loses in the first waves */
}

int main(void) {
    test_demo_plays_and_sometimes_loses();
    return test_summary("test_sf_demo");
}
