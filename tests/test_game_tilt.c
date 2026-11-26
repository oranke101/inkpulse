/* test_game_tilt.c — tilt mapping (tilt.c) and the INKPULSE paddle's tilt input (plan §14, D43). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "tilt.h"

#include "test_game_util.h"

/* A unit on its stand, leaning back ~33 degrees (any fixed pose works), plus sensor noise. Gravity in screen axes as
 * measured (plan §14): upright y ≈ +1000, face up z ≈ −1000. */
#define POSE_X 20
#define POSE_Y 835
#define POSE_Z (-550)

static int noise(int amp) { return rand() % (2 * amp + 1) - amp; }

static void feed_n(tilt_t *t, int n, int gx, int gy, int gz) {
    for (int i = 0; i < n; i++) tilt_feed(t, (int16_t)gx, (int16_t)gy, (int16_t)gz, 20);
}

static void test_no_samples_no_rate(void) {
    tilt_t t;
    tilt_init(&t);
    tilt_zero(&t);
    CHECK(tilt_rate(&t, 0) == 0 && tilt_rate(&t, 1) == 0);
    CHECK(tilt_rate(&t, -1) == 0 && tilt_rate(&t, 2) == 0);
}

/* A still unit with noise must give exactly zero on both axes: a creeping paddle keeps its rows scanning. */
static void test_still_with_noise_is_zero(void) {
    tilt_t t;
    tilt_init(&t);
    tilt_zero(&t); /* before the first sample: the first sample becomes level */
    for (int i = 0; i < 30000; i++) { /* 10 minutes at 20 ms */
        tilt_feed(&t, (int16_t)(POSE_X + noise(25)), (int16_t)(POSE_Y + noise(25)), (int16_t)(POSE_Z + noise(25)), 20);
        CHECKF(tilt_rate(&t, 0) == 0 && tilt_rate(&t, 1) == 0, "moved at sample %d", i);
    }
}

/* Jolts (a tap, a button press) are dropped with the hold that follows, and do not move the level. */
static void test_jolt_dropped(void) {
    tilt_t t;
    tilt_init(&t);
    feed_n(&t, 10, POSE_X, POSE_Y, POSE_Z);
    tilt_zero(&t);
    tilt_feed(&t, 900, POSE_Y, POSE_Z, 20); /* |g| ~1.4 g: a knock sideways */
    CHECK(t.n_dropped == 1 && tilt_rate(&t, 0) == 0);
    for (int i = 0; i < TILT_JOLT_HOLD_MS / 20; i++) tilt_feed(&t, 600, POSE_Y, POSE_Z, 20); /* within the hold */
    CHECK(tilt_rate(&t, 0) == 0);
    tilt_feed(&t, 0, 0, 100, 20); /* free fall-ish: |g| ~0.1 g */
    CHECK(tilt_rate(&t, 0) == 0);
}

/* Full-scale int16 on every axis (raw counts, a broken sensor) is a jolt; its squared magnitude passes INT32_MAX (UB in int32). */
static void test_jolt_full_scale(void) {
    tilt_t t;
    tilt_init(&t);
    tilt_feed(&t, INT16_MIN, INT16_MIN, INT16_MIN, 20);
    tilt_feed(&t, INT16_MAX, INT16_MAX, INT16_MAX, 20);
    CHECK(t.n_dropped == 2 && !t.have);
}

/* Dead zone, full scale, sign and clamp on both axes. Sideways tilt of a unit leaning back: x grows, y and z shrink. */
static void test_rate_shape(void) {
    tilt_t t;
    tilt_init(&t);
    feed_n(&t, 10, 0, 835, -550);
    tilt_zero(&t);
    feed_n(&t, 100, 50, 834, -548); /* inside the dead zone */
    CHECK(tilt_rate(&t, 0) == 0);
    feed_n(&t, 100, TILT_FULL_MG, 760, -500); /* full right */
    CHECKF(tilt_rate(&t, 0) >= 990, "rate %d", tilt_rate(&t, 0));
    feed_n(&t, 100, 700, 500, -400); /* far past full: clamped */
    CHECK(tilt_rate(&t, 0) == 1000);
    feed_n(&t, 100, -205, 810, -534); /* halfway left: (205-60)/(350-60) = 0.5 */
    CHECKF(abs(tilt_rate(&t, 0) + 500) <= 10, "rate %d", tilt_rate(&t, 0));
    CHECK(tilt_rate(&t, 1) == 0); /* sideways tilt is not pitch */
}

/* Pitch (axis 1) is the angle turned about the screen's x axis, the same both ways and from any level pose — the raw y
 * difference was not: held upright, y is near 1 g and can hardly grow. ±15 degrees: sin 15° = 259 mg → (259 − 60) / 290. */
static void test_pitch_symmetric(void) {
    static const struct {
        int ly, lz, py, pz, ny, nz; /* level, +15 degrees (bottom edge down), −15 degrees */
    } k[] = {
        {870, -490, 967, -248, 714, -699}, /* held upright, leaning back ~30 degrees (the paddle session's log) */
        {0, -1000, 259, -966, -259, -966}, /* lying face up */
        {1000, 0, 966, 259, 966, -259},    /* standing straight up */
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        tilt_t t;
        tilt_init(&t);
        feed_n(&t, 10, 0, k[i].ly, k[i].lz);
        tilt_zero(&t);
        feed_n(&t, 100, 0, k[i].py, k[i].pz);
        const int up = tilt_rate(&t, 1);
        feed_n(&t, 100, 0, k[i].ny, k[i].nz);
        const int down = tilt_rate(&t, 1);
        CHECKF(abs(up - 686) <= 25 && abs(down + 686) <= 25, "pose %u: +15 -> %d, -15 -> %d", i, up, down);
        CHECK(tilt_rate(&t, 0) == 0);
    }
}

/* Re-zeroing makes the current pose level. */
static void test_zero_takes_pose(void) {
    tilt_t t;
    tilt_init(&t);
    feed_n(&t, 50, 300, 780, -550);
    CHECK(tilt_rate(&t, 0) > 0);
    tilt_zero(&t);
    CHECK(tilt_rate(&t, 0) == 0);
}

/* The filter follows a step: 80 ms time constant → most of the way within ~0.25 s. */
static void test_filter_follows(void) {
    tilt_t t;
    tilt_init(&t);
    feed_n(&t, 10, 0, 835, -550);
    tilt_zero(&t);
    feed_n(&t, 5, TILT_FULL_MG, 760, -500); /* 100 ms */
    const int r100 = tilt_rate(&t, 0);
    feed_n(&t, 10, TILT_FULL_MG, 760, -500); /* 300 ms total */
    CHECKF(r100 > 300 && r100 < 900, "rate after 100 ms %d", r100);
    CHECKF(tilt_rate(&t, 0) > 900, "rate after 300 ms %d", tilt_rate(&t, 0));
}

/* ---- INKPULSE paddle ---- */

/* A new game past its opening break (nothing moves during a break). */
static void start_ready(game_t *g) {
    game_init(g, 42);
    while (g->break_ticks > 0) game_step(g, &(game_input_t){.target_x = GAME_NO_TARGET});
}

static int32_t paddle_after(int16_t tilt, int16_t target, int ticks) {
    game_t g;
    start_ready(&g);
    for (int i = 0; i < ticks; i++) game_step(&g, &(game_input_t){.target_x = target, .tilt = tilt});
    return g.paddle_x;
}

static void test_paddle_tilt(void) {
    game_t g;
    start_ready(&g);
    const int32_t x0 = g.paddle_x;
    CHECK(paddle_after(0, GAME_NO_TARGET, GAME_TICK_HZ) == x0); /* no tilt, no move */
    /* Full tilt for 0.1 s: GAME_PADDLE_TILT_SPEED px/s. */
    const int32_t d = paddle_after(1000, GAME_NO_TARGET, GAME_TICK_HZ / 10) - x0;
    const int32_t want = GAME_PADDLE_TILT_SPEED * GAME_FX / 10;
    CHECKF(abs(d - want) <= GAME_FX, "moved %d, want %d (1/256 px)", (int)d, (int)want);
    const int32_t dl = paddle_after(-500, GAME_NO_TARGET, GAME_TICK_HZ / 10) - x0;
    CHECKF(abs(dl + want / 2) <= GAME_FX, "moved %d, want %d", (int)dl, (int)(-want / 2));
    /* Walls hold. */
    CHECK(paddle_after(1000, GAME_NO_TARGET, GAME_TICK_HZ * 5) == (GAME_PF_RIGHT - GAME_PADDLE_W) * GAME_FX);
    CHECK(paddle_after(-1000, GAME_NO_TARGET, GAME_TICK_HZ * 5) == GAME_PF_LEFT * GAME_FX);
    /* A touch target wins over tilt. */
    CHECK(paddle_after(1000, 30, GAME_TICK_HZ) == paddle_after(0, 30, GAME_TICK_HZ));
}

int main(void) {
    srand(4321);
    test_no_samples_no_rate();
    test_still_with_noise_is_zero();
    test_jolt_dropped();
    test_jolt_full_scale();
    test_rate_shape();
    test_pitch_symmetric();
    test_zero_takes_pose();
    test_filter_follows();
    test_paddle_tilt();
    return test_summary("test_game_tilt");
}
