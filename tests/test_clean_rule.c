/* When the device app cleans the panel (targets/sticky/main/clean_rule.h): a FULL when a stop begins, a requested break
 * when play has gone PRE_BACKSTOP_MS without one, and a FULL while still stopped if a stop lasts that long — so the
 * driver's 10-minute backstop never has to fire during play (regression: resuming after a pause of more than 10 minutes
 * froze the moving picture for a FULL). */
#include "clean_rule.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_stop_begins_cleans(void) {
    TEST_ASSERT_EQUAL(CLEAN_NOW, clean_rule(true, false, 5000, false));
}

static void test_play_asks_for_a_break_once(void) {
    TEST_ASSERT_EQUAL(CLEAN_NONE, clean_rule(false, false, CLEAN_PRE_BACKSTOP_MS - 1, false));
    TEST_ASSERT_EQUAL(CLEAN_ASK_BREAK, clean_rule(false, false, CLEAN_PRE_BACKSTOP_MS, false));
    TEST_ASSERT_EQUAL(CLEAN_NONE, clean_rule(false, false, CLEAN_PRE_BACKSTOP_MS + 1000, true));
}

static void test_short_stop_does_nothing_more(void) {
    TEST_ASSERT_EQUAL(CLEAN_NONE, clean_rule(true, true, CLEAN_PRE_BACKSTOP_MS - 1, false));
}

static void test_long_stop_cleans_while_stopped(void) {
    TEST_ASSERT_EQUAL(CLEAN_NOW, clean_rule(true, true, CLEAN_PRE_BACKSTOP_MS, false));
    TEST_ASSERT_EQUAL(CLEAN_NOW, clean_rule(true, true, CLEAN_PRE_BACKSTOP_MS, true));
}

static void test_pre_backstop_before_driver_backstop(void) {
    TEST_ASSERT_TRUE(CLEAN_PRE_BACKSTOP_MS + 60000u <= 600000u); /* the driver's EPD_GAME_SAFETY_MS, with a minute to spare */
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_stop_begins_cleans);
    RUN_TEST(test_play_asks_for_a_break_once);
    RUN_TEST(test_short_stop_does_nothing_more);
    RUN_TEST(test_long_stop_cleans_while_stopped);
    RUN_TEST(test_pre_backstop_before_driver_backstop);
    return UNITY_END();
}
