/* Per-pixel scan state (targets/sticky/main/bsp/epd_scan.c) tested against a fake chip.
 * The fake chip lives apart from the module (it never reads the counters): two plane RAMs; every activation pushes each pixel
 * with RED != BW one pulse towards BW across the **whole panel regardless of the window** and swaps the two planes (mode 2
 * differential refresh). Counting the pulses of every pixel directly, the tests check
 *   1. the final picture = target; after the end-of-batch sync both planes = picture (whole panel); counters, drive bits and
 *      row counts are 0
 *   2. after any scan no RED != BW outside the rows that scan writes; a pixel that never changed gets 0 pulses
 *   3. a changed pixel gets exactly budget pulses in its last direction after its last change; counters never exceed the budget
 *   4. cancel then an immediate factory PART: on entry both planes = picture, pixels the PART does not change get 0 pulses
 *   5. boundaries: row 0, row 239, a single pixel, the full screen, an empty change
 *   6. masks = a pixel-by-pixel brute-force computation; the incremental caches (drive bits, row counts, total) = recomputed
 *      from the counters
 * The test shims (scan_once, finish, cancel_sync) show the order a driver follows. Compiled directly on the PC. The tests use
 * the banded run API: check 2 reads "outside the rows this scan writes"; band, fragment-merge and failed-scan tests are
 * included. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "epd_scan.h"
#include "ssd1677_pack.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#define LW SSD1677_LW
#define LH SSD1677_LH
#define LWB SSD1677_LWB
#define PW SSD1677_W
#define PH SSD1677_H
#define PWB SSD1677_WB

/* ---- fake chip ---- */
static uint8_t c_bw[PH * PWB], c_red[PH * PWB];
static uint8_t c_pix[PH][PW];    /* panel pixel state (1 = white) */
static uint32_t c_npul[PH][PW];  /* pulses received so far */
static uint8_t c_run_len[PH][PW]; /* pulses received in a row in the same direction (direction = c_pix) */
static int c_refreshes;

static int pbit(const uint8_t *plane, int y, int x) { return (plane[(size_t)y * PWB + x / 8] >> (7 - x % 8)) & 1; }

static void chip_reset(const uint8_t *picture) {
    memcpy(c_bw, picture, sizeof c_bw);
    memcpy(c_red, picture, sizeof c_red);
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            c_pix[y][x] = (uint8_t)pbit(picture, y, x);
            c_npul[y][x] = 0;
            c_run_len[y][x] = 0;
        }
    c_refreshes = 0;
}

static uint8_t c_written[PH]; /* panel rows written since the test last cleared it */

static void chip_write(uint8_t *plane, const uint8_t *src, int py, int ph) {
    memcpy(plane + (size_t)py * PWB, src, (size_t)ph * PWB);
    memset(c_written + py, 1, (size_t)ph);
}

/* differential refresh (own DU and factory FC alike): one pulse towards BW for every RED != BW pixel on the whole panel, then swap the planes */
static void chip_refresh(void) {
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            int r = pbit(c_red, y, x), w = pbit(c_bw, y, x);
            if (r == w) continue;
            c_npul[y][x]++;
            if (c_pix[y][x] == w && c_run_len[y][x] > 0) {
                if (c_run_len[y][x] < 255) c_run_len[y][x]++;
            } else {
                c_pix[y][x] = (uint8_t)w;
                c_run_len[y][x] = 1;
            }
        }
    uint8_t t[PH * PWB];
    memcpy(t, c_bw, sizeof t);
    memcpy(c_bw, c_red, sizeof t);
    memcpy(c_red, t, sizeof t);
    c_refreshes++;
}

/* ---- driver imitation (module + picture) ---- */
static uint8_t s_cntbuf[EPD_SCAN_CNT_BYTES], s_drvbuf[EPD_SCAN_DRV_BYTES];
static epd_scan_t S;
static uint8_t s_shown[PH * PWB];        /* the driver's s_shown (panel 2x picture) */
static uint8_t s_logical[LH * LWB];      /* core logical picture (1 = ink) */
static uint8_t s_presented[LH * LWB];    /* logical picture last presented */
static uint8_t s_ever[LH][LW];           /* logical pixel that actually changed at least once between presents */
static uint8_t s_faint[LH][LW];          /* pixel that did not get its full budget because of a cancel (excluded from check 3; the idle wash covers it) */
static uint8_t s_red[PH * PWB], s_bw[PH * PWB], s_rows[PH * PWB];

static void boot(uint8_t budget, unsigned seed) {
    srand(seed);
    for (size_t i = 0; i < sizeof s_logical; i++) s_logical[i] = (uint8_t)(rand() % 7 == 0 ? rand() : 0);
    TEST_ASSERT_TRUE(ssd1677_pack_rows(s_logical, LWB, 0, LH, false, s_shown));
    chip_reset(s_shown);
    memcpy(s_presented, s_logical, sizeof s_presented);
    TEST_ASSERT_TRUE(epd_scan_init(&S, s_cntbuf, s_drvbuf, budget));
    memset(s_ever, 0, sizeof s_ever);
    memset(s_faint, 0, sizeof s_faint);
}

static int lbit(int y, int x) { return (s_logical[y * LWB + x / 8] >> (7 - x % 8)) & 1; }

static void lset(int y, int x, int v) {
    uint8_t *b = &s_logical[y * LWB + x / 8];
    uint8_t m = (uint8_t)(0x80u >> (x % 8));
    *b = v ? (uint8_t)(*b | m) : (uint8_t)(*b & ~m);
}

/* module internals = recomputed from the counters, budget upper bound (checks 6 and 3) */
static void check_caches(void) {
    uint32_t live = 0;
    for (int y = 0; y < LH; y++) {
        int n = 0;
        for (int x = 0; x < LW; x++) {
            uint8_t b = S.cnt[y * (LW / 2) + x / 2];
            unsigned c = (x & 1) ? (b & 15u) : (b >> 4);
            int d = (S.drv[y * LWB + x / 8] >> (7 - x % 8)) & 1;
            TEST_ASSERT_TRUE_MESSAGE(c <= S.budget, "counter > budget");
            TEST_ASSERT_EQUAL_INT_MESSAGE(c > 0, d, "drive bit != (counter > 0)");
            n += d;
        }
        TEST_ASSERT_EQUAL_INT_MESSAGE(n, S.act[y], "row drive count");
        live += (uint32_t)n;
    }
    TEST_ASSERT_EQUAL_UINT32(live, S.live);
}

/* Present the current picture of logical rows [y0, y1), then accept. Only pixels that really differ from the previous present count as "changed" (subject of check 3) */
static uint32_t present(int y0, int y1) {
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < LW; x++)
            if (((s_presented[y * LWB + x / 8] ^ s_logical[y * LWB + x / 8]) >> (7 - x % 8)) & 1) s_ever[y][x] = 1;
    memcpy(s_presented + y0 * LWB, s_logical + y0 * LWB, (size_t)(y1 - y0) * LWB);
    TEST_ASSERT_TRUE(ssd1677_pack_rows(s_logical, LWB, y0, y1, false, s_rows));
    uint32_t n = epd_scan_accept(&S, s_shown, s_rows, y0, y1);
    check_caches();
    return n;
}

/* brute-force mask comparison (check 6) */
static void check_masks(int w0, int w1) {
    for (int py = 2 * w0; py < 2 * w1; py++)
        for (int x = 0; x < PW; x++) {
            int t = pbit(s_shown, py, x);
            int d = (S.drv[(py / 2) * LWB + (x / 2) / 8] >> (7 - (x / 2) % 8)) & 1;
            int r = !(t & d), w = t | !d;
            TEST_ASSERT_EQUAL_INT_MESSAGE(r, pbit(s_red, py - 2 * w0, x), "RED mask");
            TEST_ASSERT_EQUAL_INT_MESSAGE(w, pbit(s_bw, py - 2 * w0, x), "BW mask");
        }
}

static bool in_runs(const epd_scan_run_t *runs, int n, int ly) {
    for (int i = 0; i < n; i++)
        if (ly >= runs[i].y0 && ly < runs[i].y1) return true;
    return false;
}

/* runs are sorted, disjoint, non-empty, inside the screen, at most EPD_SCAN_MAX_RUNS */
static void check_runs(const epd_scan_run_t *runs, int n) {
    TEST_ASSERT_TRUE(n >= 0 && n <= EPD_SCAN_MAX_RUNS);
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_TRUE(runs[i].y0 >= 0 && runs[i].y0 < runs[i].y1 && runs[i].y1 <= LH);
        if (i > 0) TEST_ASSERT_TRUE(runs[i - 1].y1 < runs[i].y0);
    }
}

/* outside the rows being written both planes are equal (check 2) */
static void check_outside_equal(const epd_scan_run_t *runs, int n) {
    for (int py = 0; py < PH; py++) {
        if (in_runs(runs, n, py / 2)) continue;
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(c_bw + (size_t)py * PWB, c_red + (size_t)py * PWB, PWB, "RED != BW outside the written rows");
    }
}

/* the runs the next scan would write, without marking anything (plan on a copy — it changes only last/dirty) */
static int peek_runs(epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]) {
    epd_scan_t t = S;
    int n = epd_scan_plan(&t, runs);
    check_runs(runs, n);
    return n;
}

static void write_masks(const epd_scan_run_t *runs, int n, bool check) {
    for (int i = 0; i < n; i++) {
        int w0 = runs[i].y0, w1 = runs[i].y1;
        epd_scan_masks(&S, s_shown, w0, w1, s_red, s_bw);
        if (check) check_masks(w0, w1);
        chip_write(c_red, s_red, 2 * w0, 2 * (w1 - w0));
        chip_write(c_bw, s_bw, 2 * w0, 2 * (w1 - w0));
    }
}

static int s_last_scan_rows; /* logical rows the last scan_once wrote */

static bool scan_once(void) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_plan(&S, runs);
    if (n == 0) return false;
    check_runs(runs, n);
    for (int y = 0; y < LH; y++) /* every driving row and every row driven last time is written */
        if (S.act[y] || S.last[y]) TEST_ASSERT_TRUE_MESSAGE(in_runs(runs, n, y), "driven row outside the runs");
    check_outside_equal(runs, n); /* on entry: all RED != BW left by the last scan lies inside this run */
    for (int i = 0; i < n; i++) /* every row this scan writes (merged gap rows too) must be resynced later */
        for (int y = runs[i].y0; y < runs[i].y1; y++) TEST_ASSERT_TRUE_MESSAGE(S.dirty[y], "written row not dirty");
    write_masks(runs, n, true);
    chip_refresh();
    epd_scan_step(&S);
    check_outside_equal(runs, n);
    check_caches();
    s_last_scan_rows = 0;
    for (int i = 0; i < n; i++) s_last_scan_rows += runs[i].y1 - runs[i].y0;
    return true;
}

static void sync_planes(void) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_sync_runs(&S, runs);
    check_runs(runs, n);
    for (int i = 0; i < n; i++) {
        int y0 = runs[i].y0, y1 = runs[i].y1;
        chip_write(c_bw, s_shown + (size_t)2 * y0 * PWB, 2 * y0, 2 * (y1 - y0));
        chip_write(c_red, s_shown + (size_t)2 * y0 * PWB, 2 * y0, 2 * (y1 - y0));
    }
    epd_scan_synced(&S);
}

static void finish(void) {
    while (scan_once()) {
    }
    sync_planes();
}

static void check_planes_are_picture(void) {
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s_shown, c_bw, sizeof c_bw, "BW plane != picture");
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s_shown, c_red, sizeof c_red, "RED plane != picture");
}

/* end-of-batch checks 1, 2, 3 */
static void check_end(void) {
    TEST_ASSERT_FALSE(epd_scan_active(&S));
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    TEST_ASSERT_EQUAL_INT(0, epd_scan_sync_runs(&S, runs));
    TEST_ASSERT_EQUAL_UINT16(0, S.n_dirty);
    check_caches();
    TEST_ASSERT_EQUAL_UINT32(0, S.live);
    check_planes_are_picture();
    uint8_t want[PH * PWB];
    TEST_ASSERT_TRUE(ssd1677_pack_rows(s_logical, LWB, 0, LH, false, want));
    TEST_ASSERT_EQUAL_MEMORY(want, s_shown, sizeof want);
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            int ly = y / 2, lx = x / 2;
            if (s_faint[ly][lx]) continue;
            TEST_ASSERT_EQUAL_INT_MESSAGE(pbit(want, y, x), c_pix[y][x], "final pixel != target");
            if (!s_ever[ly][lx]) {
                TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, c_npul[y][x], "unchanged pixel was driven");
            } else {
                TEST_ASSERT_EQUAL_INT_MESSAGE(S.budget, c_run_len[y][x], "pulses in last direction != budget");
            }
        }
}

/* Change a few random logical pixels (or a small rectangle) and present their row range */
static void random_change(void) {
    int y0 = rand() % LH, hh = 1 + rand() % 12;
    if (y0 + hh > LH) hh = LH - y0;
    int n = 1 + rand() % 30;
    for (int i = 0; i < n; i++) {
        int y = y0 + rand() % hh, x = rand() % LW;
        int v = !lbit(y, x);
        lset(y, x, v);
    }
    (void)present(y0, y0 + hh);
}

static void test_single_pixel_gets_budget_pulses(void) {
    boot(4, 1);
    lset(5, 7, !lbit(5, 7));
    TEST_ASSERT_EQUAL_UINT32(1, present(5, 6));
    TEST_ASSERT_TRUE(epd_scan_active(&S));
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    TEST_ASSERT_EQUAL_INT(1, peek_runs(runs));
    TEST_ASSERT_EQUAL_INT(5, runs[0].y0);
    TEST_ASSERT_EQUAL_INT(6, runs[0].y1);
    int scans = 0;
    while (scan_once()) scans++;
    TEST_ASSERT_EQUAL_INT(4, scans);
    TEST_ASSERT_EQUAL_INT(1, epd_scan_sync_runs(&S, runs)); /* the written row stays dirty until synced */
    TEST_ASSERT_EQUAL_INT(5, runs[0].y0);
    TEST_ASSERT_EQUAL_INT(6, runs[0].y1);
    sync_planes();
    check_end();
    TEST_ASSERT_EQUAL_UINT32(4, c_npul[10][14]); /* all four of the 2x2 */
    TEST_ASSERT_EQUAL_UINT32(4, c_npul[11][15]);
}

static void test_empty_change_is_nothing(void) {
    boot(4, 2);
    TEST_ASSERT_EQUAL_UINT32(0, present(0, LH));
    TEST_ASSERT_FALSE(epd_scan_active(&S));
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    TEST_ASSERT_EQUAL_INT(0, peek_runs(runs));
    TEST_ASSERT_EQUAL_INT(0, epd_scan_sync_runs(&S, runs));
    /* an out-of-range request is rejected and changes nothing */
    TEST_ASSERT_EQUAL_UINT32(0, epd_scan_accept(&S, s_shown, s_rows, -1, 3));
    TEST_ASSERT_EQUAL_UINT32(0, epd_scan_accept(&S, s_shown, s_rows, 3, LH + 1));
    TEST_ASSERT_EQUAL_UINT32(0, epd_scan_accept(&S, s_shown, s_rows, 3, 3));
    check_end();
    TEST_ASSERT_EQUAL_INT(0, c_refreshes);
}

static void test_edges_rows_and_columns(void) {
    boot(4, 3);
    const int pts[][2] = {{0, 0}, {0, LW - 1}, {LH - 1, 0}, {LH - 1, LW - 1}};
    for (int i = 0; i < 4; i++) {
        lset(pts[i][0], pts[i][1], !lbit(pts[i][0], pts[i][1]));
    }
    TEST_ASSERT_EQUAL_UINT32(2, present(0, 1));
    TEST_ASSERT_EQUAL_UINT32(2, present(LH - 1, LH));
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    TEST_ASSERT_EQUAL_INT(2, peek_runs(runs)); /* two one-row bands, not the whole screen */
    TEST_ASSERT_EQUAL_INT(0, runs[0].y0);
    TEST_ASSERT_EQUAL_INT(1, runs[0].y1);
    TEST_ASSERT_EQUAL_INT(LH - 1, runs[1].y0);
    TEST_ASSERT_EQUAL_INT(LH, runs[1].y1);
    finish();
    check_end();
}

static void test_full_screen_change(void) {
    boot(4, 4);
    for (int y = 0; y < LH; y++)
        for (int x = 0; x < LW; x++) {
            lset(y, x, !lbit(y, x));
        }
    TEST_ASSERT_EQUAL_UINT32((uint32_t)LW * LH, present(0, LH));
    finish();
    TEST_ASSERT_EQUAL_INT(4, c_refreshes);
    check_end();
}

static void test_retarget_restarts_budget(void) {
    /* check 3: a pixel whose target changes while driving restarts its budget; reverted after two scans -> budget 4 in the original direction */
    boot(4, 5);
    lset(100, 200, !lbit(100, 200));
    present(100, 101);
    TEST_ASSERT_TRUE(scan_once());
    TEST_ASSERT_TRUE(scan_once());
    lset(100, 200, !lbit(100, 200));
    present(100, 101);
    int scans = 0;
    while (scan_once()) scans++;
    TEST_ASSERT_EQUAL_INT(4, scans);
    sync_planes();
    check_end();
    TEST_ASSERT_EQUAL_UINT32(6, c_npul[200][400]);
}

static void test_bands_stay_separate(void) {
    /* two bands far apart — a scan writes each band (+ the rows driven last time), never the rows between */
    boot(2, 6);
    lset(10, 3, !lbit(10, 3));
    present(10, 11);
    TEST_ASSERT_TRUE(scan_once()); /* 10: 1 left */
    lset(50, 3, !lbit(50, 3));
    present(50, 51);
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    TEST_ASSERT_EQUAL_INT(2, peek_runs(runs));
    TEST_ASSERT_EQUAL_INT(10, runs[0].y0);
    TEST_ASSERT_EQUAL_INT(11, runs[0].y1);
    TEST_ASSERT_EQUAL_INT(50, runs[1].y0);
    TEST_ASSERT_EQUAL_INT(51, runs[1].y1);
    memset(c_written, 0, sizeof c_written);
    TEST_ASSERT_TRUE(scan_once()); /* 10 done, 50: 1 left */
    TEST_ASSERT_EQUAL_INT(2, s_last_scan_rows);
    TEST_ASSERT_EQUAL_INT(2, peek_runs(runs)); /* row 10 again: its drive bits were swapped by the last refresh */
    TEST_ASSERT_EQUAL_INT(10, runs[0].y0);
    TEST_ASSERT_EQUAL_INT(50, runs[1].y0);
    TEST_ASSERT_TRUE(scan_once()); /* 50 done */
    TEST_ASSERT_EQUAL_INT(0, peek_runs(runs));
    for (int py = 2 * 11; py < 2 * 50; py++) TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, c_written[py], "row between bands written");
    finish();
    check_end();
}

static void test_moving_ball_band_does_not_grow(void) {
    /* a ball moving down the screen — each scan writes only rows near the ball, not everything it has passed */
    boot(4, 12);
    int max_rows = 0;
    for (int step = 0; step < 100; step++) {
        int y = 20 + step * 2; /* 12-row ball, 2 rows per scan */
        if (y + 12 > LH) break;
        for (int yy = y - 2; yy < y + 12; yy++)
            for (int x = 100; x < 112; x++) lset(yy, x, yy >= y);
        present(y - 2, y + 12);
        TEST_ASSERT_TRUE(scan_once());
        if (s_last_scan_rows > max_rows) max_rows = s_last_scan_rows;
    }
    TEST_ASSERT_TRUE_MESSAGE(max_rows <= 30, "ball band grew"); /* ~12 rows + trail still driving + rows driven last time */
    finish();
    check_end();
}

static void test_many_fragments_merge(void) {
    /* more separate rows than EPD_SCAN_MAX_RUNS — runs merge across the smallest gaps, still correct */
    boot(4, 13);
    for (int i = 0; i < 20; i++) lset(5 + i * 11, 50, !lbit(5 + i * 11, 50));
    present(0, LH);
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = peek_runs(runs);
    TEST_ASSERT_EQUAL_INT(EPD_SCAN_MAX_RUNS, n);
    for (int i = 0; i < 20; i++) TEST_ASSERT_TRUE(in_runs(runs, n, 5 + i * 11));
    finish();
    check_end();
}

static void test_merged_gap_rows_are_synced(void) {
    /* gap rows that an overflow merge wrote hold stop masks (RED = BW = 1), not the picture, so they must stay dirty even when a
     * later scan's fragments merge differently, or the sync misses them */
    boot(4, 14);
    for (int i = 0; i < 20; i++) lset(5 + i * 11, 50, !lbit(5 + i * 11, 50));
    present(0, LH);
    TEST_ASSERT_TRUE(scan_once()); /* 20 fragments → merged into 8 runs, gap rows written */
    for (int i = 0; i < 6; i++) lset(2 + i * 3, 300, !lbit(2 + i * 3, 300)); /* a new cluster changes the merge choice */
    present(0, 20);
    TEST_ASSERT_TRUE(scan_once());
    epd_scan_cancel(&S);
    sync_planes();
    check_planes_are_picture();
}

static void test_cancel_then_part(void) {
    /* check 4: cancel during a batch -> sync -> on entry both planes = picture -> pixels the factory PART does not change get 0 pulses */
    boot(4, 7);
    for (int i = 0; i < 20; i++) random_change();
    TEST_ASSERT_TRUE(scan_once());
    TEST_ASSERT_TRUE(epd_scan_active(&S));
    for (int y = 0; y < LH; y++) /* pixels that did not get their budget = those that were driving */
        for (int x = 0; x < LW; x++)
            if ((S.drv[y * LWB + x / 8] >> (7 - x % 8)) & 1) s_faint[y][x] = 1;
    epd_scan_cancel(&S);
    TEST_ASSERT_FALSE(epd_scan_active(&S));
    sync_planes();
    check_caches();
    check_planes_are_picture();
    /* factory PART: new picture in rows 60..120 */
    uint32_t before[PH][PW];
    memcpy(before, c_npul, sizeof before);
    uint8_t changed[LH][LW] = {{0}};
    for (int i = 0; i < 200; i++) {
        int y = 60 + rand() % 60, x = rand() % LW;
        lset(y, x, !lbit(y, x));
        changed[y][x] ^= 1;
    }
    TEST_ASSERT_TRUE(ssd1677_pack_rows(s_logical, LWB, 60, 120, false, s_rows));
    chip_write(c_bw, s_rows, 120, 120);
    chip_write(c_red, s_shown + (size_t)120 * PWB, 120, 120);
    chip_refresh();
    chip_write(c_bw, s_rows, 120, 120); /* the driver's sync_rows */
    chip_write(c_red, s_rows, 120, 120);
    memcpy(s_shown + (size_t)120 * PWB, s_rows, (size_t)120 * PWB);
    memcpy(s_presented + 60 * LWB, s_logical + 60 * LWB, (size_t)60 * LWB);
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            uint32_t got = c_npul[y][x] - before[y][x];
            TEST_ASSERT_EQUAL_UINT32_MESSAGE(changed[y / 2][x / 2] ? 1u : 0u, got, "PART drove an unchanged pixel");
            if (changed[y / 2][x / 2]) s_faint[y / 2][x / 2] = 1; /* one pulse of the factory waveform: outside the budget check */
        }
    check_planes_are_picture();
    /* a new batch afterwards also ends cleanly */
    for (int i = 0; i < 5; i++) random_change();
    finish();
    check_end();
}

static void test_failed_scan_cancel_covers_window(void) {
    /* activation failure (BUSY timeout): the failed scan's rows were marked dirty by plan, so the sync covers them (and
     * row 30, written by the earlier scan) but not the rows between */
    boot(4, 8);
    lset(30, 30, !lbit(30, 30));
    present(30, 31);
    TEST_ASSERT_TRUE(scan_once());
    lset(90, 30, !lbit(90, 30));
    present(90, 91);
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_plan(&S, runs);
    TEST_ASSERT_EQUAL_INT(2, n);
    write_masks(runs, n, false); /* written but activation failed: no step */
    epd_scan_cancel(&S);
    TEST_ASSERT_EQUAL_INT(2, epd_scan_sync_runs(&S, runs));
    TEST_ASSERT_EQUAL_INT(30, runs[0].y0);
    TEST_ASSERT_EQUAL_INT(31, runs[0].y1);
    TEST_ASSERT_EQUAL_INT(90, runs[1].y0);
    TEST_ASSERT_EQUAL_INT(91, runs[1].y1);
    sync_planes();
    check_planes_are_picture();
}

static void test_cancel_loses_todo_wash_recovers(void) {
    /* The only way to redraw a cancelled pixel is a wash: accept moved shown to the target, so after the sync a DU-style
     * differential refresh (BW = target, RED = chip plane) has difference 0. A wash (RED = inverted BW) pushes every pixel in
     * the window to the target. So recovery from a failed activation = wash that accept range. */
    boot(4, 10);
    lset(40, 40, !lbit(40, 40));
    present(40, 41);
    TEST_ASSERT_TRUE(scan_once());
    epd_scan_cancel(&S);
    sync_planes();
    uint32_t before = c_npul[80][80];
    TEST_ASSERT_TRUE(ssd1677_pack_rows(s_logical, LWB, 40, 41, false, s_rows));
    chip_write(c_bw, s_rows, 80, 2); /* DU-style: BW only */
    chip_refresh();
    TEST_ASSERT_EQUAL_UINT32(before, c_npul[80][80]); /* no drive: one pulse of faintness remains */
    TEST_ASSERT_EQUAL_INT(1, c_run_len[80][80]);
    chip_write(c_bw, s_rows, 80, 2); /* sync */
    chip_write(c_red, s_rows, 80, 2);
    uint8_t inv[2 * PWB];
    for (int i = 0; i < 2 * PWB; i++) inv[i] = (uint8_t)~s_rows[i];
    chip_write(c_red, inv, 80, 2); /* wash */
    chip_refresh();
    TEST_ASSERT_EQUAL_UINT32(before + 1, c_npul[80][80]);
    TEST_ASSERT_EQUAL_INT(pbit(s_shown, 80, 80), c_pix[80][80]);
}

static void test_cancel_before_any_scan(void) {
    /* Contract violation (cancel after accept without a scan): there is no previous window, so there is no sync either, and both
     * planes equal the old picture (nothing is driven wrongly). The changed pixels stay invisible until the idle wash, so the
     * driver must run one scan in the same task after every accept (epd_scan.h). */
    boot(4, 11);
    lset(3, 3, !lbit(3, 3));
    present(3, 4);
    epd_scan_cancel(&S);
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    TEST_ASSERT_EQUAL_INT(0, epd_scan_sync_runs(&S, runs));
    TEST_ASSERT_EQUAL_MEMORY(c_bw, c_red, sizeof c_bw);
    check_caches();
}

static void test_budget_rules(void) {
    epd_scan_t t;
    TEST_ASSERT_FALSE(epd_scan_init(&t, s_cntbuf, s_drvbuf, 0));
    TEST_ASSERT_FALSE(epd_scan_init(&t, s_cntbuf, s_drvbuf, EPD_SCAN_BUDGET_MAX + 1));
    TEST_ASSERT_FALSE(epd_scan_init(&t, NULL, s_drvbuf, 4));
    boot(EPD_SCAN_BUDGET_MAX, 9);
    lset(1, 1, !lbit(1, 1));
    present(1, 2);
    TEST_ASSERT_FALSE(epd_scan_set_budget(&S, 8)); /* during a batch */
    TEST_ASSERT_TRUE(scan_once());
    TEST_ASSERT_FALSE(epd_scan_set_budget(&S, 8));
    while (scan_once()) {
    }
    TEST_ASSERT_FALSE(epd_scan_set_budget(&S, 8)); /* before the sync */
    sync_planes();
    check_end();
    TEST_ASSERT_FALSE(epd_scan_set_budget(&S, 0));
    TEST_ASSERT_TRUE(epd_scan_set_budget(&S, 8));
    TEST_ASSERT_EQUAL_UINT8(8, S.budget);
}

/* Fuzzer for checks 1, 2, 3, 4, 6: random change sequences (0 to 3 scans between changes), budgets 2, 4, 8, random cancels (including a failed-activation window; afterwards both planes = picture), checked at every batch end */
static void test_fuzz_random_small_updates(void) {
    static const uint8_t budgets[] = {2, 4, 8};
    for (int run = 0; run < 12; run++) {
        boot(budgets[run % 3], 528u + (unsigned)run);
        for (int step = 0; step < 60; step++) {
            random_change();
            (void)scan_once(); /* contract: one scan in the same task after accept */
            int gap = rand() % 4;
            for (int g = 0; g < gap; g++) (void)scan_once();
            int r = rand() % 20;
            if (r == 0 || r == 1) { /* cancel (PART, FULL, sleep) or cancel after a failed activation */
                if (r == 1) {
                    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
                    int n = epd_scan_plan(&S, runs);
                    write_masks(runs, n, false); /* written but activation failed */
                }
                for (int y = 0; y < LH; y++)
                    for (int x = 0; x < LW; x++)
                        if ((S.drv[y * LWB + x / 8] >> (7 - x % 8)) & 1) s_faint[y][x] = 1;
                epd_scan_cancel(&S);
                sync_planes();
                check_caches();
                check_planes_are_picture();
            }
            if (rand() % 15 == 0) { /* now and then finish the batch */
                finish();
                check_end();
            }
        }
        finish();
        check_end();
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_single_pixel_gets_budget_pulses);
    RUN_TEST(test_empty_change_is_nothing);
    RUN_TEST(test_edges_rows_and_columns);
    RUN_TEST(test_full_screen_change);
    RUN_TEST(test_retarget_restarts_budget);
    RUN_TEST(test_bands_stay_separate);
    RUN_TEST(test_moving_ball_band_does_not_grow);
    RUN_TEST(test_many_fragments_merge);
    RUN_TEST(test_merged_gap_rows_are_synced);
    RUN_TEST(test_cancel_then_part);
    RUN_TEST(test_failed_scan_cancel_covers_window);
    RUN_TEST(test_cancel_loses_todo_wash_recovers);
    RUN_TEST(test_cancel_before_any_scan);
    RUN_TEST(test_budget_rules);
    RUN_TEST(test_fuzz_random_small_updates);
    return UNITY_END();
}
