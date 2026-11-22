/* Game mode of the refresh policy (targets/sticky/main/bsp/epd_policy.c). test_epd_policy.c checks that with game mode off
 * the plain DU-and-wash policy is unchanged. */
#include <stdint.h>

#include "epd_policy.h"
#include "unity.h"

#define H 240

static epd_policy_t p;
static uint32_t t;

void setUp(void) {
    epd_policy_init(&p, H);
    epd_policy_allow_scan(&p, true);
    t = 1000;
    epd_policy_present(&p, 0, H, false, t);
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, epd_policy_next(&p, t).kind); /* first picture */
    epd_policy_done(&p, t);
}

void tearDown(void) {}

/* One accepted present of rows [y0, y1) and the scans it leaves, as the driver would run it. */
static epd_act_t present_and_take(int y0, int y1) {
    t += 20;
    epd_policy_present(&p, y0, y1, false, t);
    epd_policy_scan_left(&p, false);
    epd_act_t a = epd_policy_next(&p, t);
    epd_policy_done(&p, t);
    return a;
}

static void test_big_change_is_accept_not_part_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    epd_act_t a = present_and_take(10, 230); /* ball near bricks + paddle at the bottom */
    TEST_ASSERT_EQUAL(EPD_ACT_DU, a.kind);
    TEST_ASSERT_EQUAL(10, a.y0);
    TEST_ASSERT_EQUAL(230, a.y1);
}

static void test_big_change_is_part_with_game_mode_off(void) {
    TEST_ASSERT_EQUAL(EPD_ACT_PART, present_and_take(10, 230).kind);
}

static void test_wide_hint_still_part_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    t += 20;
    epd_policy_present(&p, 0, 20, true, t);
    TEST_ASSERT_EQUAL(EPD_ACT_PART, epd_policy_next(&p, t).kind);
}

/* Game mode never washes, so its dirty range only empties at a FULL. Analog power must still go off after the rest time
 * (regression: OFF waited for an empty dirty range and never came, so the booster stayed on at every stop screen). */
static void test_power_off_after_rest_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    epd_policy_powered(&p, true);
    present_and_take(100, 112);
    epd_policy_powered(&p, true);
    TEST_ASSERT_TRUE(epd_policy_wait_ms(&p, t) <= EPD_IDLE_OFF_MS); /* a deadline, so the task wakes for it */
    t += EPD_IDLE_OFF_MS - 1;
    TEST_ASSERT_EQUAL(EPD_ACT_NONE, epd_policy_next(&p, t).kind);
    t += 1;
    TEST_ASSERT_EQUAL(EPD_ACT_OFF, epd_policy_next(&p, t).kind);
}

static void test_no_idle_wash_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    present_and_take(100, 112);
    t += 10000; /* long quiet */
    TEST_ASSERT_EQUAL(EPD_ACT_NONE, epd_policy_next(&p, t).kind);
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, epd_policy_wait_ms(&p, t)); /* no wake-up deadline — task must not spin */
}

/* The start screen turns game mode on right after presenting its picture, before the driver has taken the boot (or the
 * requested) FULL: that FULL still comes, and the highlight moving afterwards gets no wash. */
static void test_game_mode_set_with_full_pending(void) {
    epd_policy_init(&p, H);
    epd_policy_allow_scan(&p, true);
    epd_policy_present(&p, 0, H, false, t);
    epd_policy_set_game(&p, true);
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, epd_policy_next(&p, t).kind);
    epd_policy_done(&p, t);
    TEST_ASSERT_EQUAL(EPD_ACT_DU, present_and_take(34, 182).kind); /* highlight moves from row 1 to row 2: no PART */
    t += 10000;
    TEST_ASSERT_EQUAL(EPD_ACT_NONE, epd_policy_next(&p, t).kind);
}

static void test_idle_wash_returns_when_game_mode_off(void) {
    epd_policy_set_game(&p, true);
    present_and_take(100, 112);
    epd_policy_set_game(&p, false);
    t += 2000;
    epd_act_t a = epd_policy_next(&p, t);
    TEST_ASSERT_EQUAL(EPD_ACT_WASH, a.kind);
    TEST_ASSERT_EQUAL(100, a.y0);
    TEST_ASSERT_EQUAL(112, a.y1);
}

static void test_no_full_at_200_accepts_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    for (unsigned i = 0; i < EPD_SAFETY_DU + 50; i++) TEST_ASSERT_EQUAL(EPD_ACT_DU, present_and_take(100, 112).kind);
}

static void test_full_at_200_accepts_with_game_mode_off(void) {
    for (unsigned i = 0; i < EPD_SAFETY_DU; i++) TEST_ASSERT_EQUAL(EPD_ACT_DU, present_and_take(100, 112).kind);
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, present_and_take(100, 112).kind);
}

static void test_backstop_full_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    for (unsigned i = 0; i < 5000; i++) TEST_ASSERT_EQUAL(EPD_ACT_DU, present_and_take(100, 112).kind); /* many accepts, 100 s */
    t += EPD_GAME_SAFETY_MS - 100000 - 40; /* just short of 10 min since the boot FULL */
    TEST_ASSERT_EQUAL(EPD_ACT_DU, present_and_take(100, 112).kind);
    t += 40;
    epd_policy_scan_left(&p, true); /* a scan batch is still running */
    t += 20;
    epd_policy_present(&p, 100, 112, false, t);
    epd_act_t a = epd_policy_next(&p, t);
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, a.kind);
    TEST_ASSERT_TRUE(a.cancel_scan);
    TEST_ASSERT_EQUAL(0, a.y0);
    TEST_ASSERT_EQUAL(H, a.y1);
}

static void test_requested_full_resets_backstop_clock_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    t += EPD_GAME_SAFETY_MS - 1000;
    epd_policy_request_full(&p); /* the app's break, 1 s before the backstop */
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, epd_policy_next(&p, t).kind);
    epd_policy_done(&p, t);
    t += EPD_GAME_SAFETY_MS - 1000; /* almost 10 min after the break — still no backstop */
    TEST_ASSERT_EQUAL(EPD_ACT_DU, present_and_take(100, 112).kind);
    t += 1000;
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, present_and_take(100, 112).kind);
}

static void test_analog_off_after_break_full_in_game_mode(void) {
    epd_policy_set_game(&p, true);
    epd_policy_powered(&p, true);
    present_and_take(100, 112);
    t += 5000;
    TEST_ASSERT_EQUAL(EPD_ACT_OFF, epd_policy_next(&p, t).kind); /* dirty rows remain, but game mode does not wait for them */
    epd_policy_done(&p, t);
    epd_policy_powered(&p, false);
    epd_policy_request_full(&p);
    TEST_ASSERT_EQUAL(EPD_ACT_FULL, epd_policy_next(&p, t).kind);
    epd_policy_done(&p, t);
    epd_policy_powered(&p, true); /* the factory FULL leaves power on */
    t += EPD_IDLE_OFF_MS;
    TEST_ASSERT_EQUAL(EPD_ACT_OFF, epd_policy_next(&p, t).kind);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_big_change_is_accept_not_part_in_game_mode);
    RUN_TEST(test_big_change_is_part_with_game_mode_off);
    RUN_TEST(test_wide_hint_still_part_in_game_mode);
    RUN_TEST(test_no_idle_wash_in_game_mode);
    RUN_TEST(test_power_off_after_rest_in_game_mode);
    RUN_TEST(test_idle_wash_returns_when_game_mode_off);
    RUN_TEST(test_game_mode_set_with_full_pending);
    RUN_TEST(test_no_full_at_200_accepts_in_game_mode);
    RUN_TEST(test_full_at_200_accepts_with_game_mode_off);
    RUN_TEST(test_backstop_full_in_game_mode);
    RUN_TEST(test_requested_full_resets_backstop_clock_in_game_mode);
    RUN_TEST(test_analog_off_after_break_full_in_game_mode);
    return UNITY_END();
}
