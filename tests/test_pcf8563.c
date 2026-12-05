/* RTC clear at boot (targets/sticky/main/bsp/pcf8563_clear.c, D47): the writes that leave the PCF8563's INT released and
 * nothing armed — alarms disabled (AE), timer stopped (TE = 0), then Control_2 with AF, TF, AIE, TIE all 0. Sources go
 * first and Control_2 last; the time registers (0x02–0x08) and CLKOUT (0x0D) are never written; the log decode reads only
 * the defined bits of Control_2. Compiled directly on the PC. */
#include <string.h>

#include "pcf8563_clear.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static int n_writes(const pcf8563_write_t **w) {
    int n = pcf8563_clear_writes(w);
    TEST_ASSERT_TRUE(n > 0);
    return n;
}

static void test_control2_written_last_all_clear(void) {
    const pcf8563_write_t *w;
    int n = n_writes(&w);
    const pcf8563_write_t *last = &w[n - 1];
    TEST_ASSERT_EQUAL_HEX8(PCF8563_REG_CONTROL2, last->reg);
    TEST_ASSERT_EQUAL_INT(1, last->len);
    TEST_ASSERT_EQUAL_HEX8(0x00, last->data[0]); /* AF TF AIE TIE = 0, bits 7–5 = 0 as the datasheet asks */
}

static void test_alarms_disabled(void) {
    const pcf8563_write_t *w;
    int n = n_writes(&w);
    int seen = 0;
    for (int i = 0; i < n; i++)
        for (int b = 0; b < w[i].len; b++) {
            int reg = w[i].reg + b;
            if (reg >= PCF8563_REG_MINUTE_ALARM && reg <= PCF8563_REG_WEEKDAY_ALARM) {
                TEST_ASSERT_EQUAL_HEX8(0x80, w[i].data[b]); /* AE = 1 = disabled (the reset value) */
                seen |= 1 << (reg - PCF8563_REG_MINUTE_ALARM);
            }
        }
    TEST_ASSERT_EQUAL_HEX(0xF, seen);
}

static void test_timer_stopped(void) {
    const pcf8563_write_t *w;
    int n = n_writes(&w);
    int found = 0;
    for (int i = 0; i < n; i++)
        if (w[i].reg == PCF8563_REG_TIMER_CONTROL) {
            TEST_ASSERT_EQUAL_INT(1, w[i].len);
            TEST_ASSERT_EQUAL_HEX8(0x03, w[i].data[0]); /* TE = 0, TD = 11 (1/60 Hz, lowest power) */
            found++;
        }
    TEST_ASSERT_EQUAL_INT(1, found);
}

static void test_never_touches_time_clkout_or_control1(void) {
    const pcf8563_write_t *w;
    int n = n_writes(&w);
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_TRUE(w[i].len >= 1 && w[i].len <= (int)sizeof w[i].data);
        for (int b = 0; b < w[i].len; b++) {
            int reg = w[i].reg + b;
            TEST_ASSERT_TRUE_MESSAGE(reg != 0x00, "Control_1");
            TEST_ASSERT_TRUE_MESSAGE(reg < 0x02 || reg > 0x08, "time registers");
            TEST_ASSERT_TRUE_MESSAGE(reg != PCF8563_REG_CLKOUT, "CLKOUT");
            TEST_ASSERT_TRUE_MESSAGE(reg <= 0x0E, "timer value / past the map");
        }
    }
}

static void test_sources_before_flags(void) {
    const pcf8563_write_t *w;
    int n = n_writes(&w);
    for (int i = 0; i < n - 1; i++) TEST_ASSERT_TRUE(w[i].reg != PCF8563_REG_CONTROL2);
}

static void test_decode_defined_bits_only(void) {
    char s[32];
    pcf8563_control2_str(0x05, s, sizeof s); /* measured after a timer power-on: TF + TIE */
    TEST_ASSERT_EQUAL_STRING("TF TIE", s);
    pcf8563_control2_str(0xE5, s, sizeof s); /* undefined bits 7–5 set: same answer */
    TEST_ASSERT_EQUAL_STRING("TF TIE", s);
    pcf8563_control2_str(0x1F, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("TI_TP AF TF AIE TIE", s);
    pcf8563_control2_str(0x00, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("none", s);
    pcf8563_control2_str(0xE0, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("none", s);
}

static void test_decode_truncates_safely(void) {
    char s[6];
    memset(s, 'x', sizeof s);
    pcf8563_control2_str(0x1F, s, sizeof s);
    TEST_ASSERT_EQUAL_CHAR('\0', s[sizeof s - 1]);
    pcf8563_control2_str(0x1F, s, 0); /* no write at all */
}

static void test_int_asserted(void) {
    TEST_ASSERT_TRUE(pcf8563_int_asserted(0x05));  /* TF + TIE */
    TEST_ASSERT_TRUE(pcf8563_int_asserted(0x0A));  /* AF + AIE */
    TEST_ASSERT_FALSE(pcf8563_int_asserted(0x04)); /* TF without TIE */
    TEST_ASSERT_FALSE(pcf8563_int_asserted(0x03)); /* enabled, no flag */
    TEST_ASSERT_FALSE(pcf8563_int_asserted(0xE0));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_control2_written_last_all_clear);
    RUN_TEST(test_alarms_disabled);
    RUN_TEST(test_timer_stopped);
    RUN_TEST(test_never_touches_time_clkout_or_control1);
    RUN_TEST(test_sources_before_flags);
    RUN_TEST(test_decode_defined_bits_only);
    RUN_TEST(test_decode_truncates_safely);
    RUN_TEST(test_int_asserted);
    return UNITY_END();
}
