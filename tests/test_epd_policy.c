/* E-paper refresh policy (targets/sticky/main/bsp/epd_policy.c): the first action is FULL, normally DU; a wide hint or at
 * least half the rows -> factory partial refresh PART (range = this present only; the dirty range and DU count stay, because
 * repeated washes leave DC-imbalance marks); a 1.5 s rest -> wash the dirty range once; 200 DU without a wash -> FULL; merging
 * presents while busy; range clipping and empty ranges; an "incremental = from scratch" fuzzer (after a random sequence of
 * presents the dirty range and DU count are recomputed from a record); per-pixel drive: SCAN, cancel, accept counting, OFF
 * (no SCAN unless allowed, presents before scans, wash after the batch with range = union of accepts, OFF only when power
 * was reported on and only after the wash). Compiled directly on the PC. */
#include <stdint.h>
#include <stdlib.h>

#include "epd_policy.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#define H 240

static void expect(epd_policy_t *p, uint32_t now, epd_act_kind_t k, int y0, int y1) {
    epd_act_t a = epd_policy_next(p, now);
    TEST_ASSERT_EQUAL_INT_MESSAGE(k, a.kind, "kind");
    TEST_ASSERT_EQUAL_INT_MESSAGE(y0, a.y0, "y0");
    TEST_ASSERT_EQUAL_INT_MESSAGE(y1, a.y1, "y1");
}

static void boot(epd_policy_t *p) {
    epd_policy_init(p, H);
    TEST_ASSERT_TRUE(epd_policy_pending(p));
    expect(p, 0, EPD_ACT_FULL, 0, H); /* the panel content is unknown at first */
    expect(p, 0, EPD_ACT_NONE, 0, 0);
    TEST_ASSERT_FALSE(epd_policy_pending(p));
}

static void test_first_is_full_then_du(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 10, 20, false, 100);
    TEST_ASSERT_TRUE(epd_policy_pending(&p));
    expect(&p, 100, EPD_ACT_DU, 10, 20);
    expect(&p, 101, EPD_ACT_NONE, 0, 0);
}

static void test_busy_presents_merge(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 50, 60, false, 100);
    epd_policy_present(&p, 10, 12, false, 120);
    epd_policy_present(&p, 55, 70, false, 140);
    expect(&p, 150, EPD_ACT_DU, 10, 70); /* one union */
    expect(&p, 151, EPD_ACT_NONE, 0, 0);
}

static void test_wide_is_part_keeps_dirty(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 100, 110, false, 100);
    expect(&p, 100, EPD_ACT_DU, 100, 110);
    epd_policy_present(&p, 20, 40, true, 200);
    expect(&p, 200, EPD_ACT_PART, 20, 40); /* this range only: no wash */
    /* marks from DU are left to the idle wash, counted from the last present */
    TEST_ASSERT_EQUAL_UINT32(EPD_IDLE_WASH_MS - 100, epd_policy_wait_ms(&p, 300));
    expect(&p, 200 + EPD_IDLE_WASH_MS, EPD_ACT_WASH, 100, 110);
    expect(&p, 9000, EPD_ACT_NONE, 0, 0);
}

static void test_menu_streak_never_washes(void) {
    /* going back and forth in menus (consecutive wide presents) never adds a wash or full, however often; with no dirty range there is no idle wash either */
    epd_policy_t p;
    boot(&p);
    uint32_t t = 0;
    for (int i = 0; i < 300; i++) {
        t += 300;
        epd_policy_present(&p, 0, 200, true, t);
        expect(&p, t, EPD_ACT_PART, 0, 200);
    }
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, epd_policy_wait_ms(&p, t + 10000));
    expect(&p, t + 10000, EPD_ACT_NONE, 0, 0);
}

static void test_half_height_is_part(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 0, H / 2 - 1, false, 100);
    expect(&p, 100, EPD_ACT_DU, 0, H / 2 - 1);
    epd_policy_present(&p, 0, H / 2, false, 200); /* half = page turn */
    expect(&p, 200, EPD_ACT_PART, 0, H / 2);
}

static void test_idle_wash_once(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 30, 40, false, 1000);
    expect(&p, 1000, EPD_ACT_DU, 30, 40);
    epd_policy_present(&p, 60, 62, false, 1200);
    expect(&p, 1200, EPD_ACT_DU, 60, 62);
    TEST_ASSERT_EQUAL_UINT32(EPD_IDLE_WASH_MS - 100, epd_policy_wait_ms(&p, 1300));
    expect(&p, 1200 + EPD_IDLE_WASH_MS - 1, EPD_ACT_NONE, 0, 0); /* before the deadline */
    TEST_ASSERT_EQUAL_UINT32(0, epd_policy_wait_ms(&p, 1200 + EPD_IDLE_WASH_MS));
    expect(&p, 1200 + EPD_IDLE_WASH_MS, EPD_ACT_WASH, 30, 62); /* the dirty range only */
    expect(&p, 9000, EPD_ACT_NONE, 0, 0);                   /* only once */
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, epd_policy_wait_ms(&p, 9000));
}

static void test_safety_full_after_many_du(void) {
    epd_policy_t p;
    boot(&p);
    uint32_t t = 0;
    for (uint32_t i = 0; i < EPD_SAFETY_DU; i++) {
        t += 100; /* without rest */
        epd_policy_present(&p, 5, 6, false, t);
        expect(&p, t, EPD_ACT_DU, 5, 6);
    }
    t += 100;
    epd_policy_present(&p, 5, 6, false, t);
    expect(&p, t, EPD_ACT_FULL, 0, H);
    t += 100;
    epd_policy_present(&p, 5, 6, false, t);
    expect(&p, t, EPD_ACT_DU, 5, 6); /* counting starts over */
}

static void test_request_full_and_clip(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 3, 4, false, 10);
    epd_policy_request_full(&p);
    expect(&p, 10, EPD_ACT_FULL, 0, H); /* the accumulated present goes with it */
    expect(&p, 11, EPD_ACT_NONE, 0, 0);
    /* clipping */
    epd_policy_present(&p, -5, 3, false, 20);
    expect(&p, 20, EPD_ACT_DU, 0, 3);
    epd_policy_present(&p, H - 2, H + 9, false, 30);
    expect(&p, 30, EPD_ACT_DU, H - 2, H);
    /* an empty range is nothing even with wide */
    epd_policy_present(&p, 7, 7, true, 40);
    epd_policy_present(&p, H + 1, H + 5, true, 41);
    TEST_ASSERT_FALSE(epd_policy_pending(&p));
}

static void test_time_wrap(void) {
    epd_policy_t p;
    boot(&p);
    const uint32_t t = UINT32_MAX - 100;
    epd_policy_present(&p, 1, 2, false, t);
    expect(&p, t, EPD_ACT_DU, 1, 2);
    expect(&p, t + EPD_IDLE_WASH_MS - 1, EPD_ACT_NONE, 0, 0); /* the deadline computation is also right after the clock wraps */
    expect(&p, t + EPD_IDLE_WASH_MS, EPD_ACT_WASH, 1, 2);
}

/* ---- per-pixel drive: SCAN, cancel, accept counting, OFF. With the three inputs off the tests and fuzzer above hold unchanged (mode A path unchanged) ---- */

static epd_act_t next_scan(epd_policy_t *p, uint32_t now, bool left) {
    epd_policy_scan_left(p, left); /* driver: before every next */
    return epd_policy_next(p, now);
}

static void test_scan_needs_allow(void) {
    /* SSD2677 and mode A (not allowed): even if counters are reported left, SCAN never comes out */
    epd_policy_t p;
    boot(&p);
    epd_policy_present(&p, 10, 20, false, 100);
    expect(&p, 100, EPD_ACT_DU, 10, 20);
    for (int i = 0; i < 10; i++) TEST_ASSERT_NOT_EQUAL(EPD_ACT_SCAN, next_scan(&p, 101 + (uint32_t)i, true).kind);
    TEST_ASSERT_EQUAL_UINT32(EPD_IDLE_WASH_MS - 1, epd_policy_wait_ms(&p, 101));
    epd_policy_allow_scan(&p, true);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_SCAN, next_scan(&p, 120, true).kind);
    epd_policy_allow_scan(&p, false); /* turning it off also clears scan-left */
    TEST_ASSERT_FALSE(p.scan_left);
    TEST_ASSERT_NOT_EQUAL(EPD_ACT_SCAN, epd_policy_next(&p, 121).kind);
}

static void test_scan_between_presents(void) {
    /* presents are taken between scans: an accumulated present comes before SCAN (accept); SCAN does not touch dirty, the DU count or the rest reference time */
    epd_policy_t p;
    boot(&p);
    epd_policy_allow_scan(&p, true);
    epd_policy_present(&p, 10, 20, false, 100);
    epd_act_t a = next_scan(&p, 100, false);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, a.kind);
    TEST_ASSERT_FALSE(a.cancel_scan);
    epd_policy_scan_left(&p, true);
    TEST_ASSERT_EQUAL_UINT32(0, epd_policy_wait_ms(&p, 110)); /* no waiting while counters are left */
    TEST_ASSERT_FALSE(epd_policy_pending(&p));                 /* not an accumulated present */
    a = next_scan(&p, 140, true);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_SCAN, a.kind);
    TEST_ASSERT_EQUAL_INT(0, a.y0);
    TEST_ASSERT_EQUAL_INT(0, a.y1);
    epd_policy_present(&p, 50, 52, false, 150);
    a = next_scan(&p, 180, true);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, a.kind); /* taken right away even during a batch */
    TEST_ASSERT_EQUAL_INT(50, a.y0);
    TEST_ASSERT_EQUAL_INT(52, a.y1);
    TEST_ASSERT_EQUAL_UINT32(2, p.du_since_clean);
    for (uint32_t t = 220; t < 2000; t += 40) TEST_ASSERT_EQUAL_INT(EPD_ACT_SCAN, next_scan(&p, t, true).kind);
    TEST_ASSERT_EQUAL_UINT32(2, p.du_since_clean); /* scans are not counted */
    TEST_ASSERT_EQUAL_INT(10, p.dirty_y0);
    TEST_ASSERT_EQUAL_INT(52, p.dirty_y1);
    /* batch end: the idle wash counts from the last present (scans do not postpone it), range = union of accept ranges */
    epd_policy_scan_left(&p, false);
    TEST_ASSERT_EQUAL_UINT32(0, epd_policy_wait_ms(&p, 150 + EPD_IDLE_WASH_MS));
    expect(&p, 2000, EPD_ACT_WASH, 10, 52);
}

static void test_wash_waits_for_scan(void) {
    /* even past the rest deadline, SCAN comes first while counters are left; the wash comes after the batch ends */
    epd_policy_t p;
    boot(&p);
    epd_policy_allow_scan(&p, true);
    epd_policy_present(&p, 5, 9, false, 100);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, next_scan(&p, 100, false).kind);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_SCAN, next_scan(&p, 100 + EPD_IDLE_WASH_MS + 5, true).kind);
    epd_policy_scan_left(&p, false);
    expect(&p, 100 + EPD_IDLE_WASH_MS + 6, EPD_ACT_WASH, 5, 9);
}

static void test_part_and_full_cancel_scan(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_allow_scan(&p, true);
    epd_policy_present(&p, 30, 40, false, 100);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, next_scan(&p, 100, false).kind);
    epd_policy_present(&p, 0, 200, true, 150); /* menu, during a batch */
    epd_act_t a = next_scan(&p, 150, true);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_PART, a.kind);
    TEST_ASSERT_TRUE(a.cancel_scan);
    TEST_ASSERT_FALSE(p.scan_left);
    /* after a cancel and a 1.5 s rest, those accept rows are washed (accept is part of dirty) */
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, next_scan(&p, 151, false).kind);
    expect(&p, 150 + EPD_IDLE_WASH_MS, EPD_ACT_WASH, 30, 40);
    /* with no counters there is no cancel flag either */
    epd_policy_present(&p, 0, 200, true, 4000);
    a = next_scan(&p, 4000, false);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_PART, a.kind);
    TEST_ASSERT_FALSE(a.cancel_scan);
    /* a full request (sleep, manual clean) also cancels */
    epd_policy_present(&p, 7, 8, false, 4100);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, next_scan(&p, 4100, false).kind);
    epd_policy_request_full(&p);
    a = next_scan(&p, 4120, true);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_FULL, a.kind);
    TEST_ASSERT_TRUE(a.cancel_scan);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, next_scan(&p, 4121, false).kind);
}

static void test_safety_counts_accepts_not_scans(void) {
    /* the safety full counts accepts (batches): even with several scans per key, only after the EPD_SAFETY_DU-th accept */
    epd_policy_t p;
    boot(&p);
    epd_policy_allow_scan(&p, true);
    uint32_t t = 0;
    for (uint32_t i = 0; i < EPD_SAFETY_DU; i++) {
        t += 100;
        epd_policy_present(&p, 5, 6, false, t);
        TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, next_scan(&p, t, true).kind);
        for (int k = 0; k < 4; k++) TEST_ASSERT_EQUAL_INT(EPD_ACT_SCAN, next_scan(&p, t + 10 + (uint32_t)k, true).kind);
    }
    t += 100;
    epd_policy_present(&p, 5, 6, false, t);
    epd_act_t a = next_scan(&p, t, true);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_FULL, a.kind);
    TEST_ASSERT_TRUE(a.cancel_scan);
}

static void test_off_only_after_wash(void) {
    epd_policy_t p;
    boot(&p);
    epd_policy_allow_scan(&p, true);
    epd_policy_powered(&p, true);
    epd_policy_present(&p, 20, 30, false, 1000);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_DU, next_scan(&p, 1000, false).kind);
    /* no OFF while a range is left to wash; the wait is the wash deadline */
    TEST_ASSERT_EQUAL_UINT32(EPD_IDLE_WASH_MS - 200, epd_policy_wait_ms(&p, 1200));
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, next_scan(&p, 1000 + EPD_IDLE_WASH_MS - 1, false).kind);
    const uint32_t tw = 1000 + EPD_IDLE_WASH_MS;
    expect(&p, tw, EPD_ACT_WASH, 20, 30);
    /* EPD_IDLE_OFF_MS after the wash */
    TEST_ASSERT_EQUAL_UINT32(EPD_IDLE_OFF_MS - 10, epd_policy_wait_ms(&p, tw + 10));
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, next_scan(&p, tw + EPD_IDLE_OFF_MS - 1, false).kind);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_OFF, next_scan(&p, tw + EPD_IDLE_OFF_MS, false).kind);
    TEST_ASSERT_FALSE(p.powered);
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, epd_policy_wait_ms(&p, tw + EPD_IDLE_OFF_MS + 1));
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, next_scan(&p, tw + 99999, false).kind);
}

static void test_off_waits_for_scan_and_presents(void) {
    /* even when powered, no OFF while counters or presents are left; after only a PART (no range to wash), EPD_IDLE_OFF_MS after that PART */
    epd_policy_t p;
    boot(&p);
    epd_policy_allow_scan(&p, true);
    epd_policy_powered(&p, true);
    epd_policy_present(&p, 0, 200, true, 500);
    expect(&p, 500, EPD_ACT_PART, 0, 200);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_SCAN, next_scan(&p, 500 + EPD_IDLE_OFF_MS, true).kind); /* the remaining counters come first (test input) */
    const uint32_t ts = 500 + EPD_IDLE_OFF_MS;
    epd_policy_present(&p, 0, 200, true, ts + 1);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_PART, next_scan(&p, ts + 1, false).kind);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, next_scan(&p, ts + EPD_IDLE_OFF_MS, false).kind);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_OFF, next_scan(&p, ts + 1 + EPD_IDLE_OFF_MS, false).kind);
    /* no OFF if power was reported off (mode A default) */
    epd_policy_t q;
    boot(&q);
    epd_policy_present(&q, 0, 200, true, 500);
    expect(&q, 500, EPD_ACT_PART, 0, 200);
    expect(&q, 99999, EPD_ACT_NONE, 0, 0);
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, epd_policy_wait_ms(&q, 99999));
}

static void test_off_counts_from_action_end(void) {
    /* a wash takes about 0.5 s: OFF comes EPD_IDLE_OFF_MS after the end time (epd_policy_done), not the time it was taken */
    epd_policy_t p;
    boot(&p);
    epd_policy_powered(&p, true);
    epd_policy_present(&p, 20, 30, false, 1000);
    expect(&p, 1000, EPD_ACT_DU, 20, 30);
    epd_policy_done(&p, 1183);
    const uint32_t tw = 1000 + EPD_IDLE_WASH_MS;
    expect(&p, tw, EPD_ACT_WASH, 20, 30);
    epd_policy_done(&p, tw + 640); /* wash ends */
    TEST_ASSERT_EQUAL_UINT32(EPD_IDLE_OFF_MS, epd_policy_wait_ms(&p, tw + 640));
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, epd_policy_next(&p, tw + EPD_IDLE_OFF_MS).kind);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_NONE, epd_policy_next(&p, tw + 640 + EPD_IDLE_OFF_MS - 1).kind);
    TEST_ASSERT_EQUAL_INT(EPD_ACT_OFF, epd_policy_next(&p, tw + 640 + EPD_IDLE_OFF_MS).kind);
}

/* Fuzzer: run random sequences of present, next and times; the state must equal the "union of DU ranges and DU count since the wash" recomputed from a record. */
static void test_fuzz_incremental_equals_recompute(void) {
    srand(477);
    for (int run = 0; run < 200; run++) {
        epd_policy_t p;
        epd_policy_init(&p, H);
        uint32_t now = (uint32_t)rand();
        int py0 = H, py1 = 0; /* accumulated range (recomputed) */
        bool pwide = false, pfull = true;
        int dy0 = H, dy1 = 0;
        uint32_t ndu = 0, last_present = 0;
        bool anyp = false;
        for (int step = 0; step < 400; step++) {
            now += (uint32_t)(rand() % 900);
            if (rand() % 3) {
                int a = rand() % (H + 20) - 10, b = a + rand() % 130;
                bool wide = rand() % 9 == 0;
                epd_policy_present(&p, a, b, wide, now);
                if (a < 0) a = 0;
                if (b > H) b = H;
                if (a < b) {
                    if (a < py0) py0 = a;
                    if (b > py1) py1 = b;
                    pwide = pwide || wide;
                    last_present = now;
                    anyp = true;
                }
            } else {
                epd_act_t act = epd_policy_next(&p, now);
                /* expected action */
                epd_act_kind_t k = EPD_ACT_NONE;
                int y0 = 0, y1 = 0;
                bool have = py0 < py1;
                if (pfull || (have && ndu >= EPD_SAFETY_DU && !pwide && (py1 - py0) * 2 < H)) {
                    k = EPD_ACT_FULL, y0 = 0, y1 = H;
                } else if (have && (pwide || (py1 - py0) * 2 >= H)) {
                    k = EPD_ACT_PART, y0 = py0, y1 = py1;
                } else if (have) {
                    k = EPD_ACT_DU, y0 = py0, y1 = py1;
                } else if (dy0 < dy1 && anyp && now - last_present >= EPD_IDLE_WASH_MS) {
                    k = EPD_ACT_WASH, y0 = dy0, y1 = dy1;
                }
                TEST_ASSERT_EQUAL_INT(k, act.kind);
                TEST_ASSERT_EQUAL_INT(y0, act.y0);
                TEST_ASSERT_EQUAL_INT(y1, act.y1);
                if (k == EPD_ACT_FULL || k == EPD_ACT_WASH) {
                    dy0 = H, dy1 = 0, ndu = 0;
                } else if (k == EPD_ACT_DU) {
                    if (py0 < dy0) dy0 = py0;
                    if (py1 > dy1) dy1 = py1;
                    ndu++;
                }
                if (k != EPD_ACT_NONE) py0 = H, py1 = 0, pwide = false, pfull = false;
            }
        }
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_first_is_full_then_du);
    RUN_TEST(test_busy_presents_merge);
    RUN_TEST(test_wide_is_part_keeps_dirty);
    RUN_TEST(test_menu_streak_never_washes);
    RUN_TEST(test_half_height_is_part);
    RUN_TEST(test_idle_wash_once);
    RUN_TEST(test_safety_full_after_many_du);
    RUN_TEST(test_request_full_and_clip);
    RUN_TEST(test_time_wrap);
    RUN_TEST(test_fuzz_incremental_equals_recompute);
    RUN_TEST(test_scan_needs_allow);
    RUN_TEST(test_scan_between_presents);
    RUN_TEST(test_wash_waits_for_scan);
    RUN_TEST(test_part_and_full_cancel_scan);
    RUN_TEST(test_safety_counts_accepts_not_scans);
    RUN_TEST(test_off_only_after_wash);
    RUN_TEST(test_off_waits_for_scan_and_presents);
    RUN_TEST(test_off_counts_from_action_end);
    return UNITY_END();
}
