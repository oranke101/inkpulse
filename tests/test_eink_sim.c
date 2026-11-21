/* test_eink_sim.c — checks for the PC e-ink scan model (targets/pc/eink_sim.c). */
#include <stdio.h>
#include <string.h>

#include "eink_sim.h"

static int g_failures;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            g_failures++;                                                              \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                              \
    } while (0)

static eink_sim_t s;
static uint8_t fb[FB_SIZE];

int main(void) {
    const int64_t P = 50000; /* 20 scans/s */
    int64_t t = 0;
    memset(fb, 0, sizeof fb);
    eink_init(&s, 20, 0);
    eink_snap(&s, fb, 0);

    /* Black needs 4 scans; nothing changes between scans. */
    fb_fill_rect(fb, 10, 10, 4, 4, 1);
    eink_present(&s, fb, t);
    eink_advance(&s, t + P - 1);
    CHECK(s.ink[10][10] == 0);
    for (int i = 1; i <= 4; i++) {
        t += P;
        eink_advance(&s, t);
        CHECK(s.ink[10][10] == i);
        CHECK(s.ink[20][20] == 0);
    }
    t += P;
    eink_advance(&s, t);
    CHECK(s.ink[10][10] == 4);

    /* Target flips mid-way: counter restarts toward the new target. */
    fb_fill_rect(fb, 30, 30, 1, 1, 1);
    eink_present(&s, fb, t);
    t += P;
    eink_advance(&s, t);
    t += P;
    eink_advance(&s, t);
    CHECK(s.ink[30][30] == 2);
    fb_fill_rect(fb, 30, 30, 1, 1, 0);
    eink_present(&s, fb, t);
    t += P;
    eink_advance(&s, t);
    CHECK(s.ink[30][30] == 1);
    CHECK(s.pulses[30][30] == 3);
    t += P;
    eink_advance(&s, t);
    CHECK(s.ink[30][30] == 0);
    /* Erase leaves residue, shown as faint grey, not pure white. */
    CHECK(s.resid[30][30] == 1);
    CHECK(eink_grey(&s, 30, 30) < 255);
    CHECK(eink_grey(&s, 200, 200) == 255);

    /* Wash after 1.5 s without changes: everything clean after 0.6 s more. */
    int64_t last = t;
    eink_advance(&s, last + EINK_WASH_IDLE_US + 1000);
    CHECK(eink_washing(&s));
    eink_advance(&s, last + EINK_WASH_IDLE_US + EINK_WASH_US + 1000);
    CHECK(!eink_washing(&s));
    CHECK(s.washes == 1);
    CHECK(s.resid[30][30] == 0);
    CHECK(s.ink[10][10] == 4);
    CHECK(eink_count_stale_white(&s) == 0);
    /* No second wash without a new change. */
    eink_advance(&s, last + 10 * EINK_WASH_IDLE_US);
    CHECK(s.washes == 1);

    /* 6-pulse budget (the game's 2 x 6 shape): six scans to full black, the
     * setting survives a snap, and grey/percent scale with it. */
    memset(fb, 0, sizeof fb);
    eink_init(&s, 20, 0);
    eink_set_pulses(&s, 6);
    eink_snap(&s, fb, 0);
    CHECK(s.levels == 6);
    t = 0;
    fb_fill_rect(fb, 50, 50, 2, 2, 1);
    eink_present(&s, fb, t);
    for (int i = 1; i <= 6; i++) {
        t += P;
        eink_advance(&s, t);
        CHECK(s.ink[50][50] == i);
        if (i == 3)
            CHECK(eink_rect_ink_pct(&s, 50, 50, 2, 2) == 50);
        if (i < 6)
            CHECK(eink_grey(&s, 50, 50) > 16);
    }
    CHECK(eink_grey(&s, 50, 50) == 16);
    CHECK(s.pulses[50][50] == 0);
    eink_set_pulses(&s, 0);
    CHECK(s.levels == 1);
    eink_set_pulses(&s, 1000);
    CHECK(s.levels == EINK_LEVELS_MAX);

    if (g_failures) {
        fprintf(stderr, "test_eink_sim: %d checks FAILED\n", g_failures);
        return 1;
    }
    printf("test_eink_sim: all checks passed\n");
    return 0;
}
