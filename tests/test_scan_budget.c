/* Scan-budget model (targets/pc/scan_budget.c) and the load scene (targets/sticky/main/load_scene.c): known cases. */
#include <string.h>

#include "load_scene.h"
#include "scan_budget.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

/* Unity is built without double support here */
#define NEAR(want, got) TEST_ASSERT_TRUE((got) - (want) < 1e-6 && (want) - (got) < 1e-6)

static scan_budget_t s_sb;
static uint8_t s_fb[FB_SIZE];
static const scan_budget_cfg_t k_cfg = {40.0, 1.66, 6};

static void run_one_change(void) {
    memset(s_fb, 0, sizeof s_fb);
    TEST_ASSERT_TRUE(scan_budget_init(&s_sb, &k_cfg));
    scan_budget_frame(&s_sb, s_fb, 0); /* full-refresh picture: blank */
}

/* One rectangle drawn once: x 16..31 (logical bytes 2..3), y 100..109 -> each scan writes 20 panel rows x 4 panel bytes on
 * both planes = 160 bytes; it finishes after exactly `budget` scans and one sync of the same rectangle. */
static void test_static_rect(void) {
    run_one_change();
    fb_fill_rect(s_fb, 16, 100, 16, 10, 1);
    scan_budget_frame(&s_sb, s_fb, 20);
    for (int t = 40; t <= 1000; t += 20) scan_budget_frame(&s_sb, s_fb, t);
    scan_budget_drain(&s_sb);
    scan_budget_report_t r;
    scan_budget_report(&s_sb, &r);
    TEST_ASSERT_EQUAL_UINT32(6, r.scans);
    TEST_ASSERT_EQUAL_UINT32(1, r.accepts);
    TEST_ASSERT_EQUAL_UINT32(1, r.presents);
    TEST_ASSERT_EQUAL_UINT64(6 * 160, r.bytes);
    TEST_ASSERT_EQUAL_UINT32(160, r.bytes_max);
    TEST_ASSERT_EQUAL_UINT32(160, r.bytes_p95);
    TEST_ASSERT_EQUAL_UINT32(10, r.rows_max);
    TEST_ASSERT_EQUAL_UINT32(1, r.runs_max);
    TEST_ASSERT_EQUAL_UINT64(160, r.accepted_px);
    TEST_ASSERT_EQUAL_UINT32(160, r.live_max);
    TEST_ASSERT_EQUAL_UINT32(1, r.syncs);
    TEST_ASSERT_EQUAL_UINT64(160, r.sync_bytes);
    double scan_ms = 40.0 + 1.66 * 160 / 1000.0;
    NEAR(6 * scan_ms + 1.66 * 160 / 1000.0, r.busy_ms);
    NEAR(scan_ms, r.lag_avg_ms); /* first ink = end of the accepting scan */
    NEAR(1000.0, r.span_ms);     /* the last frame is later than the last scan */
}

/* Two 8x8 squares on the same rows at the far left and far right: one run as wide as both (all 50 logical bytes). */
static void test_two_squares_one_run(void) {
    run_one_change();
    fb_fill_rect(s_fb, 0, 50, 8, 8, 1);
    fb_fill_rect(s_fb, 392, 50, 8, 8, 1);
    scan_budget_frame(&s_sb, s_fb, 20);
    scan_budget_drain(&s_sb);
    scan_budget_report_t r;
    scan_budget_report(&s_sb, &r);
    TEST_ASSERT_EQUAL_UINT32(6, r.scans);
    TEST_ASSERT_EQUAL_UINT32(1, r.runs_max);
    TEST_ASSERT_EQUAL_UINT32(2 * 16 * 100, r.bytes_max);
    TEST_ASSERT_EQUAL_UINT64(6 * 2 * 16 * 100, r.bytes);
    TEST_ASSERT_EQUAL_UINT64(128, r.accepted_px);
}

/* A second change presented while a scan runs is merged into the next job and joins the running batch: 2 accepts and
 * 7 scans (the first square finishes at scan 6, the second, accepted with scan 2, at scan 7). */
static void test_coalesce_into_running_batch(void) {
    run_one_change();
    fb_fill_rect(s_fb, 0, 10, 8, 8, 1);
    scan_budget_frame(&s_sb, s_fb, 20); /* accepted at 20, scan until ~60 */
    fb_fill_rect(s_fb, 0, 200, 8, 8, 1);
    scan_budget_frame(&s_sb, s_fb, 40); /* panel busy: pending */
    scan_budget_frame(&s_sb, s_fb, 60);
    scan_budget_drain(&s_sb);
    scan_budget_report_t r;
    scan_budget_report(&s_sb, &r);
    TEST_ASSERT_EQUAL_UINT32(2, r.presents);
    TEST_ASSERT_EQUAL_UINT32(2, r.accepts);
    TEST_ASSERT_EQUAL_UINT32(7, r.scans);
    TEST_ASSERT_EQUAL_UINT32(2, r.runs_max); /* rows 10..17 and 200..207: two bands, not one tall window */
}

static void test_budget_rejected(void) {
    scan_budget_cfg_t c = k_cfg;
    c.budget = 0;
    TEST_ASSERT_FALSE(scan_budget_init(&s_sb, &c));
}

/* The scene at time t depends only on the seed, not on how often it is rendered. */
static load_scene_t s_a, s_b;
static uint8_t s_fa[FB_SIZE], s_fbb[FB_SIZE];
static void test_scene_deterministic(void) {
    const load_scene_params_t *p = &load_scene_matrix[load_scene_matrix_n - 1];
    load_scene_init(&s_a, p);
    load_scene_init(&s_b, p);
    for (uint32_t t = 0; t <= 7000; t += 20) load_scene_render(&s_a, s_fa, t);
    for (uint32_t t = 0; t <= 7000; t += 70) load_scene_render(&s_b, s_fbb, t);
    load_scene_render(&s_b, s_fbb, 7000);
    TEST_ASSERT_EQUAL_MEMORY(s_fa, s_fbb, FB_SIZE);
    int ink = 0;
    for (int i = 0; i < FB_SIZE; i++) ink += s_fa[i] != 0;
    TEST_ASSERT_TRUE(ink > 0);
    TEST_ASSERT_TRUE(s_a.launched >= p->lines);
    int growing = 0;
    for (int i = 0; i < LOAD_SCENE_MAX_TRAILS; i++) growing += s_a.ln[i].state == 1;
    TEST_ASSERT_EQUAL_INT(p->lines, growing); /* launchers keep `lines` growing */
    load_scene_t c;
    load_scene_params_t q = *p;
    q.seed++;
    load_scene_init(&c, &q);
    load_scene_render(&c, s_fbb, 7000);
    TEST_ASSERT_TRUE(memcmp(s_fa, s_fbb, FB_SIZE) != 0);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_static_rect);
    RUN_TEST(test_two_squares_one_run);
    RUN_TEST(test_coalesce_into_running_batch);
    RUN_TEST(test_budget_rejected);
    RUN_TEST(test_scene_deterministic);
    return UNITY_END();
}
