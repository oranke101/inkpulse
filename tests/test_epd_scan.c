/* Per-pixel scan state (targets/sticky/main/bsp/epd_scan.c) tested against a fake chip.
 * The fake chip lives apart from the module (it never reads the counters): two plane RAMs written through a RAM window (panel
 * rows x panel bytes); every activation pushes each pixel with RED != BW one pulse towards BW across the **whole panel
 * regardless of the window** and then swaps the two planes (mode 2 differential refresh). Which part of the RAM the swap
 * covers is not documented, so the fake chip has two swap models and every test runs under both: the whole RAM, or only the
 * last RAM window written before the activation. Counting the pulses of every pixel directly, the tests check
 *   1. the final picture = target; after the end-of-batch sync both planes = picture (whole panel); counters, drive bits and
 *      row counts are 0
 *   2. before and after any scan no RED != BW outside the rectangles (rows x bytes) that scan writes; every pixel with pulses
 *      left and every pixel driven by the previous scan lies inside them; a pixel that never changed gets 0 pulses
 *   3. a pixel whose target changes again while it is still driving goes back exactly as far as it went (budget - counter
 *      pulses), one that was armed but not yet driven stops; counters and pulses in a row never exceed the budget
 *   4. cancel then an immediate factory PART: on entry both planes = picture, pixels the PART does not change get 0 pulses
 *   5. boundaries: row 0, row 239, a single pixel, the full screen, an empty change
 *   6. masks = a pixel-by-pixel brute-force computation; the incremental caches (drive bits, row counts, total) = recomputed
 *      from the counters
 *   7. DC balance: with all counters 0, each pixel's black minus white pulses = budget x (final - initial), black = 1
 * The test shims (scan_once, finish, cancel_sync) show the order a driver follows. Compiled directly on the PC. The tests use
 * the banded run API (each run = rows x a byte range); band, fragment-merge, failed-scan and bytes-per-scan tests are
 * included. */
#include <stdio.h>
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
static uint32_t c_nblk[PH][PW], c_nwht[PH][PW]; /* pulses received towards black / towards white */
static uint8_t c_init[PH][PW];   /* panel pixel state at chip_reset (1 = white) */
static int c_refreshes;
enum { SWAP_WHOLE, SWAP_WINDOW };
static int c_model;                          /* which RAM the plane swap after a refresh covers */
static int c_win_y, c_win_h, c_win_b, c_win_nb; /* last RAM window written: panel rows [y, y+h), panel bytes [b, b+nb) */
static uint64_t c_bytes;                     /* RAM data bytes written (both planes) */

static int pbit(const uint8_t *plane, int y, int x) { return (plane[(size_t)y * PWB + x / 8] >> (7 - x % 8)) & 1; }

static void chip_reset(const uint8_t *picture) {
    memcpy(c_bw, picture, sizeof c_bw);
    memcpy(c_red, picture, sizeof c_red);
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            c_pix[y][x] = (uint8_t)pbit(picture, y, x);
            c_init[y][x] = c_pix[y][x];
            c_npul[y][x] = 0;
            c_nblk[y][x] = 0;
            c_nwht[y][x] = 0;
            c_run_len[y][x] = 0;
        }
    c_refreshes = 0;
    c_win_y = 0, c_win_h = PH, c_win_b = 0, c_win_nb = PWB;
    c_bytes = 0;
}

static uint8_t c_written[PH]; /* panel rows written since the test last cleared it */

/* Write a RAM window: panel rows [py, py+ph), panel bytes [pb, pb+nb); src rows have pitch src_pitch. */
static void chip_write_win(uint8_t *plane, const uint8_t *src, size_t src_pitch, int py, int ph, int pb, int nb) {
    TEST_ASSERT_TRUE_MESSAGE(py >= 0 && ph >= 1 && py + ph <= PH && pb >= 0 && nb >= 1 && pb + nb <= PWB, "RAM window out of range");
    for (int r = 0; r < ph; r++) memcpy(plane + (size_t)(py + r) * PWB + pb, src + (size_t)r * src_pitch, (size_t)nb);
    memset(c_written + py, 1, (size_t)ph);
    c_win_y = py, c_win_h = ph, c_win_b = pb, c_win_nb = nb;
    c_bytes += (uint64_t)ph * (uint64_t)nb;
}

static void chip_write(uint8_t *plane, const uint8_t *src, int py, int ph) { chip_write_win(plane, src, PWB, py, ph, 0, PWB); }

/* differential refresh (own DU and factory FC alike): one pulse towards BW for every RED != BW pixel on the whole panel, then swap the planes */
static void chip_refresh(void) {
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            int r = pbit(c_red, y, x), w = pbit(c_bw, y, x);
            if (r == w) continue;
            c_npul[y][x]++;
            if (w) c_nwht[y][x]++;
            else c_nblk[y][x]++;
            if (c_pix[y][x] == w && c_run_len[y][x] > 0) {
                if (c_run_len[y][x] < 255) c_run_len[y][x]++;
            } else {
                c_pix[y][x] = (uint8_t)w;
                c_run_len[y][x] = 1;
            }
        }
    int y0 = 0, y1 = PH, b0 = 0, b1 = PWB;
    if (c_model == SWAP_WINDOW) y0 = c_win_y, y1 = c_win_y + c_win_h, b0 = c_win_b, b1 = c_win_b + c_win_nb;
    for (int y = y0; y < y1; y++)
        for (int b = b0; b < b1; b++) {
            uint8_t t = c_bw[(size_t)y * PWB + b];
            c_bw[(size_t)y * PWB + b] = c_red[(size_t)y * PWB + b];
            c_red[(size_t)y * PWB + b] = t;
        }
    c_refreshes++;
}

/* ---- driver imitation (module + picture) ---- */
static uint8_t s_cntbuf[EPD_SCAN_CNT_BYTES], s_drvbuf[EPD_SCAN_DRV_BYTES];
static epd_scan_t S;
static uint8_t s_shown[PH * PWB];        /* the driver's s_shown (panel 2x picture) */
static uint8_t s_logical[LH * LWB];      /* core logical picture (1 = ink) */
static uint8_t s_presented[LH * LWB];    /* logical picture last presented */
static uint8_t s_ever[LH][LW];           /* logical pixel that actually changed at least once between presents */
static uint8_t s_faint[LH][LW];          /* pixel that did not get its full budget because of a cancel (excluded from checks 1 and 7; a later clean covers it) */
static uint8_t s_red[PH * PWB], s_bw[PH * PWB], s_rows[PH * PWB];
static uint8_t s_prev_drv[LH * LWB]; /* drive bits of the last scan (its pixels hold RED != BW until rewritten or synced) */

static void boot(uint8_t budget, unsigned seed) {
    srand(seed);
    for (size_t i = 0; i < sizeof s_logical; i++) s_logical[i] = (uint8_t)(rand() % 7 == 0 ? rand() : 0);
    TEST_ASSERT_TRUE(ssd1677_pack_rows(s_logical, LWB, 0, LH, false, s_shown));
    chip_reset(s_shown);
    memcpy(s_presented, s_logical, sizeof s_presented);
    TEST_ASSERT_TRUE(epd_scan_init(&S, s_cntbuf, s_drvbuf, budget));
    memset(s_ever, 0, sizeof s_ever);
    memset(s_faint, 0, sizeof s_faint);
    memset(s_prev_drv, 0, sizeof s_prev_drv);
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

/* Present the current picture of logical rows [y0, y1), then accept. Only pixels that really differ from the previous present count as "changed" (subject of checks 2 and 3) */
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

/* brute-force mask comparison over the run's rectangle (check 6); the masks are packed at the run's width */
static void check_masks(const epd_scan_run_t *run) {
    const int px0 = 16 * run->x0, px1 = 16 * run->x1, pitch = 2 * (run->x1 - run->x0);
    for (int py = 2 * run->y0; py < 2 * run->y1; py++)
        for (int x = px0; x < px1; x++) {
            int t = pbit(s_shown, py, x);
            int d = (S.drv[(py / 2) * LWB + (x / 2) / 8] >> (7 - (x / 2) % 8)) & 1;
            int r = !(t & d), w = t | !d;
            int o = py - 2 * run->y0, xo = x - px0;
            TEST_ASSERT_EQUAL_INT_MESSAGE(r, (s_red[(size_t)o * pitch + xo / 8] >> (7 - xo % 8)) & 1, "RED mask");
            TEST_ASSERT_EQUAL_INT_MESSAGE(w, (s_bw[(size_t)o * pitch + xo / 8] >> (7 - xo % 8)) & 1, "BW mask");
        }
}

static bool in_runs(const epd_scan_run_t *runs, int n, int ly) {
    for (int i = 0; i < n; i++)
        if (ly >= runs[i].y0 && ly < runs[i].y1) return true;
    return false;
}

/* logical row ly, logical byte lb inside one of the run rectangles */
static bool in_rects(const epd_scan_run_t *runs, int n, int ly, int lb) {
    for (int i = 0; i < n; i++)
        if (ly >= runs[i].y0 && ly < runs[i].y1 && lb >= runs[i].x0 && lb < runs[i].x1) return true;
    return false;
}

/* runs are sorted, disjoint, non-empty, inside the screen, at most EPD_SCAN_MAX_RUNS */
static void check_runs(const epd_scan_run_t *runs, int n) {
    TEST_ASSERT_TRUE(n >= 0 && n <= EPD_SCAN_MAX_RUNS);
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_TRUE(runs[i].y0 >= 0 && runs[i].y0 < runs[i].y1 && runs[i].y1 <= LH);
        TEST_ASSERT_TRUE(runs[i].x0 >= 0 && runs[i].x0 < runs[i].x1 && runs[i].x1 <= LWB);
        if (i > 0) TEST_ASSERT_TRUE(runs[i - 1].y1 < runs[i].y0);
    }
}

/* outside the rectangles being written both planes are equal (check 2) */
static void check_outside_equal(const epd_scan_run_t *runs, int n) {
    for (int py = 0; py < PH; py++)
        for (int pb = 0; pb < PWB; pb++) {
            if (in_rects(runs, n, py / 2, pb / 2)) continue;
            if (c_bw[(size_t)py * PWB + pb] != c_red[(size_t)py * PWB + pb]) {
                char msg[96];
                snprintf(msg, sizeof msg, "RED != BW outside the written rectangles (panel row %d, byte %d)", py, pb);
                TEST_FAIL_MESSAGE(msg);
            }
        }
}

/* the runs the next scan would write, without marking anything (plan on a copy — it changes only last/dirty) */
static int peek_runs(epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]) {
    epd_scan_t t = S;
    int n = epd_scan_plan(&t, runs);
    check_runs(runs, n);
    return n;
}

/* same order as the driver's scan_one: per run RED then BW (the last window written decides the SWAP_WINDOW model) */
static void write_masks(const epd_scan_run_t *runs, int n, bool check) {
    for (int i = 0; i < n; i++) {
        const epd_scan_run_t *r = &runs[i];
        int nb = 2 * (r->x1 - r->x0);
        epd_scan_masks(&S, s_shown, r, s_red, s_bw);
        if (check) check_masks(r);
        chip_write_win(c_red, s_red, (size_t)nb, 2 * r->y0, 2 * (r->y1 - r->y0), 2 * r->x0, nb);
        chip_write_win(c_bw, s_bw, (size_t)nb, 2 * r->y0, 2 * (r->y1 - r->y0), 2 * r->x0, nb);
    }
}

static int s_last_scan_rows;      /* logical rows the last scan_once wrote */
static uint32_t s_last_scan_live; /* logical pixels the last scan_once drove */
static uint32_t s_last_scan_bytes; /* RAM data bytes (both planes) the last scan_once wrote */

static bool scan_once(void) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_plan(&S, runs);
    if (n == 0) return false;
    check_runs(runs, n);
    for (int y = 0; y < LH; y++) /* every byte with pulses left and every byte driven last time is written */
        for (int b = 0; b < LWB; b++) {
            if (S.drv[y * LWB + b]) TEST_ASSERT_TRUE_MESSAGE(in_rects(runs, n, y, b), "driving pixel outside the rectangles");
            if (s_prev_drv[y * LWB + b]) TEST_ASSERT_TRUE_MESSAGE(in_rects(runs, n, y, b), "pixel driven last scan outside the rectangles");
        }
    check_outside_equal(runs, n); /* on entry: all RED != BW left by the last scan lies inside this scan's rectangles */
    for (int i = 0; i < n; i++) /* every byte this scan writes (merged gap rows and bytes too) must be resynced later */
        for (int y = runs[i].y0; y < runs[i].y1; y++)
            TEST_ASSERT_TRUE_MESSAGE(S.dirty[y].x0 <= runs[i].x0 && runs[i].x1 <= S.dirty[y].x1, "written byte not dirty");
    uint64_t b0 = c_bytes;
    write_masks(runs, n, true);
    s_last_scan_bytes = (uint32_t)(c_bytes - b0);
    memcpy(s_prev_drv, S.drv, sizeof s_prev_drv);
    s_last_scan_live = S.live;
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
        const epd_scan_run_t *r = &runs[i];
        const uint8_t *src = s_shown + (size_t)2 * r->y0 * PWB + 2 * r->x0;
        chip_write_win(c_bw, src, PWB, 2 * r->y0, 2 * (r->y1 - r->y0), 2 * r->x0, 2 * (r->x1 - r->x0));
        chip_write_win(c_red, src, PWB, 2 * r->y0, 2 * (r->y1 - r->y0), 2 * r->x0, 2 * (r->x1 - r->x0));
    }
    epd_scan_synced(&S);
    memset(s_prev_drv, 0, sizeof s_prev_drv);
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

/* check 7 (DC balance): once all counters are 0, black minus white pulses = budget x (final - initial), black = 1 - so 0
 * for a pixel that ended where it started and +-budget for one that changed. Only for pixels never cut short by a cancel
 * or touched by a factory refresh (s_faint), and only while the budget has not changed since boot. */
static void check_balance(int y, int x, int final_white) {
    long net = (long)c_nblk[y][x] - (long)c_nwht[y][x];
    long want = (long)S.budget * ((long)c_init[y][x] - (long)final_white); /* (1 - final_white) - (1 - init_white) */
    if (net != want) {
        char msg[128];
        snprintf(msg, sizeof msg, "DC balance: panel (%d, %d) black %u white %u, net %ld, want %ld", y, x,
                 (unsigned)c_nblk[y][x], (unsigned)c_nwht[y][x], net, want);
        TEST_FAIL_MESSAGE(msg);
    }
}

/* end-of-batch checks 1, 2, 3, 7 */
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
            if (!s_ever[ly][lx]) TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, c_npul[y][x], "unchanged pixel was driven");
            TEST_ASSERT_TRUE_MESSAGE(c_run_len[y][x] <= S.budget, "more pulses in a row than the budget");
            check_balance(y, x, pbit(want, y, x));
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

static void test_retarget_reverses(void) {
    /* check 3: a pixel whose target changes while driving goes back as far as it went; reverted after two scans -> two
     * pulses back, four in all */
    boot(4, 5);
    lset(100, 200, !lbit(100, 200));
    present(100, 101);
    TEST_ASSERT_TRUE(scan_once());
    TEST_ASSERT_TRUE(scan_once());
    lset(100, 200, !lbit(100, 200));
    present(100, 101);
    int scans = 0;
    while (scan_once()) scans++;
    TEST_ASSERT_EQUAL_INT(2, scans);
    sync_planes();
    check_end();
    TEST_ASSERT_EQUAL_UINT32(4, c_npul[200][400]);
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

/* A pixel driven k scans towards its new target and then flipped back gets exactly k pulses back and stops (k = 0: armed but
 * not yet driven, so it just stops and nothing is scanned). Both starting colours, budget 6. */
static void reversal_case(int ly, int lx, int start_ink, int k) {
    const uint8_t B = 6;
    boot(B, 20);
    if (lbit(ly, lx) != start_ink) { /* settle the starting colour first (a full, balanced change) */
        lset(ly, lx, start_ink);
        present(ly, ly + 1);
        finish();
    }
    uint32_t blk0 = c_nblk[2 * ly][2 * lx], wht0 = c_nwht[2 * ly][2 * lx];
    int refreshes0 = c_refreshes;
    lset(ly, lx, !start_ink);
    TEST_ASSERT_EQUAL_UINT32(1, present(ly, ly + 1));
    for (int i = 0; i < k; i++) TEST_ASSERT_TRUE(scan_once());
    lset(ly, lx, start_ink);
    TEST_ASSERT_EQUAL_UINT32(1, present(ly, ly + 1)); /* one pixel changed (it may stop rather than drive) */
    if (k == 0) {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, S.live, "armed, undriven pixel flipped back still driving");
        TEST_ASSERT_FALSE(epd_scan_active(&S));
    }
    int back = 0;
    while (scan_once()) back++;
    sync_planes();
    TEST_ASSERT_EQUAL_INT_MESSAGE(k, back, "scans after the reversal != pulses received before it");
    TEST_ASSERT_EQUAL_INT(2 * k, c_refreshes - refreshes0);
    for (int py = 2 * ly; py < 2 * ly + 2; py++)
        for (int px = 2 * lx; px < 2 * lx + 2; px++) {
            uint32_t to_new = start_ink ? c_nwht[py][px] - wht0 : c_nblk[py][px] - blk0;
            uint32_t to_old = start_ink ? c_nblk[py][px] - blk0 : c_nwht[py][px] - wht0;
            TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)k, to_new, "pulses towards the new target");
            TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)k, to_old, "pulses back towards the old target");
        }
    if (k == 0) check_planes_are_picture();
    check_end();
}

static void test_reversal_returns_pulses(void) {
    static const int ks[] = {0, 1, 5}; /* 0, 1, budget - 1 */
    for (int i = 0; i < 3; i++) {
        reversal_case(100, 200, 0, ks[i]); /* white -> black -> white */
        reversal_case(100, 201, 1, ks[i]); /* black -> white -> black (other nibble of the same counter byte) */
        reversal_case(0, 0, 0, ks[i]);
        reversal_case(LH - 1, LW - 1, 1, ks[i]);
    }
}

/* Fuzzer for check 7 with many reversals: a small fixed set of pixels (corners, both nibbles of one counter byte, one byte's
 * neighbours) flipped again and again with 0 to 4 scans in between, so pixels are often reversed while still driving or
 * before their first pulse;
 * budgets 1 (every in-flight reversal stops the pixel) to 15 (the counter maximum); rare cancels and batch ends. */
static void test_fuzz_reversal_balance(void) {
    static const uint8_t budgets[] = {1, 2, 4, 6, 8, 15};
    static const int pts[][2] = {{0, 0}, {0, 1}, {0, LW - 1}, {LH - 1, 0}, {LH - 1, LW - 1}, {120, 7}, {120, 8},
                                 {120, 9}, {121, 8}, {60, 200}, {60, 201}, {200, 333}};
    const int np = (int)(sizeof pts / sizeof pts[0]);
    for (int run = 0; run < 18; run++) {
        boot(budgets[run % 6], 1300u + (unsigned)run);
        for (int step = 0; step < 150; step++) {
            int y0 = LH, y1 = 0;
            for (int i = 0; i < np; i++)
                if (rand() % 3 == 0) {
                    lset(pts[i][0], pts[i][1], !lbit(pts[i][0], pts[i][1]));
                    if (pts[i][0] < y0) y0 = pts[i][0];
                    if (pts[i][0] + 1 > y1) y1 = pts[i][0] + 1;
                }
            if (y0 < y1) present(y0, y1);
            if (rand() % 4 == 0) continue; /* two presents in a row: armed, undriven pixels flipped back stop */
            (void)scan_once();
            int gap = rand() % 4;
            for (int g = 0; g < gap; g++) (void)scan_once();
            int r = rand() % 40;
            if (r == 0) { /* cancel: pixels cut short are outside check 7 from now on */
                for (int y = 0; y < LH; y++)
                    for (int x = 0; x < LW; x++)
                        if ((S.drv[y * LWB + x / 8] >> (7 - x % 8)) & 1) s_faint[y][x] = 1;
                epd_scan_cancel(&S);
                sync_planes();
                check_caches();
                check_planes_are_picture();
            } else if (r < 4) {
                finish();
                check_end();
            }
        }
        finish();
        check_end();
    }
}

/* Fuzzer for checks 1, 2, 3, 4, 6, 7: random change sequences (0 to 3 scans between changes), budgets 2, 4, 8, random cancels (including a failed-activation window; afterwards both planes = picture), checked at every batch end */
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

/* ---- bytes per scan: a scan writes only the byte range being driven (now or in the last scan), not full rows ---- */

static void fill(int y, int x, int h, int w, int v) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            if (yy >= 0 && yy < LH && xx >= 0 && xx < LW) lset(yy, xx, v);
}

/* bytes a scan writes per logical row for a run w logical bytes wide: 2 panel rows x 2 planes x 2w panel bytes */
#define BYTES_PER_ROW(w) (8u * (unsigned)(w))

static void test_moving_ball_bytes_bounded(void) {
    /* a 12 px ball moving diagonally 2 px per scan: each scan writes a few bytes around the ball and its trail */
    boot(4, 15);
    uint32_t max_bytes = 0;
    int bx = 60, by = 20;
    for (int step = 0; step < 80 && by + 14 <= LH; step++) {
        fill(by, bx, 12, 12, 0);
        fill(by + 2, bx + 2, 12, 12, 1);
        present(by, by + 14);
        bx += 2, by += 2;
        TEST_ASSERT_TRUE(scan_once());
        TEST_ASSERT_TRUE_MESSAGE(s_last_scan_bytes <= BYTES_PER_ROW(5) * (unsigned)s_last_scan_rows, "ball scan wider than 5 bytes");
        if (s_last_scan_bytes > max_bytes) max_bytes = s_last_scan_bytes;
    }
    TEST_ASSERT_TRUE_MESSAGE(max_bytes <= BYTES_PER_ROW(5) * 30, "ball scan too large");
    finish();
    check_end();
}

static void test_paddle_sideways_bytes_bounded(void) {
    /* a 48x6 paddle moving 4 px per scan right then left: the written byte range follows the paddle and never grows with
     * the distance travelled (it must not keep every byte driven since the batch started) */
    boot(4, 16);
    int px = 8;
    uint32_t max_bytes = 0;
    for (int step = 0; step < 160; step++) {
        int nx = step < 80 ? px + 4 : px - 4;
        fill(220, px, 6, 48, 0);
        fill(220, nx, 6, 48, 1);
        px = nx;
        present(220, 226);
        TEST_ASSERT_TRUE(scan_once());
        if (s_last_scan_bytes > max_bytes) max_bytes = s_last_scan_bytes;
    }
    TEST_ASSERT_TRUE_MESSAGE(max_bytes <= BYTES_PER_ROW(11) * 6, "paddle scan wider than 11 bytes");
    finish();
    check_end();
}

/* A ball (or several) bouncing in the play field, a paddle following the first ball, a brick cleared now and then, a score
 * digit and optionally an item falling: returns average bytes per scan as a fraction of the full-width rows the same scans
 * would write (the row selection does not depend on the byte ranges, so that is exactly what full-width runs cost). */
static int s_py0, s_py1; /* rows changed in this step */
static void mark(int y0, int y1) {
    if (y0 < s_py0) s_py0 = y0;
    if (y1 > s_py1) s_py1 = y1;
}

static double game_scenario(int nballs, bool item, const char *name) {
    boot(6, 17);
    memset(s_logical, 0, sizeof s_logical);
    for (int r = 0; r < 6; r++) /* brick wall */
        for (int c = 0; c < 12; c++) fill(30 + r * 10, 8 + c * 32, 8, 30, 1);
    fill(220, 160, 6, 48, 1);
    present(0, LH);
    finish();
    int bx[3] = {200, 60, 320}, by[3] = {150, 120, 190}, dx[3] = {3, -2, 2}, dy[3] = {-2, 3, -3}, px = 160;
    int ix = 340, iy = 92;
    uint64_t bytes = 0, rows = 0, driven = 0;
    int scans = 0;
    for (int step = 0; step < 600; step++) {
        s_py0 = LH, s_py1 = 0; /* the step's changes are presented once, as the driver merges presents between scans */
        for (int k = 0; k < nballs; k++) {
            int nx = bx[k] + dx[k], ny = by[k] + dy[k];
            if (nx < 0 || nx + 12 > LW) dx[k] = -dx[k], nx = bx[k] + dx[k];
            if (ny < 92 || ny + 12 > 218) dy[k] = -dy[k], ny = by[k] + dy[k];
            fill(by[k], bx[k], 12, 12, 0);
            fill(ny, nx, 12, 12, 1);
            int y0 = by[k] < ny ? by[k] : ny, y1 = (by[k] > ny ? by[k] : ny) + 12;
            bx[k] = nx, by[k] = ny;
            mark(y0, y1);
        }
        if (item) { /* a 16x8 item falling 1 px per step, far from the paddle */
            fill(iy, ix, 8, 16, 0);
            mark(iy, iy + 8);
            if (++iy + 8 > 226) iy = 92, ix = ix > 200 ? 30 : 340;
            fill(iy, ix, 8, 16, 1);
            mark(iy, iy + 8);
        }
        int want = bx[0] - 18; /* paddle follows the first ball, at most 4 px per step */
        int mv = want > px ? (want - px > 4 ? 4 : want - px) : (px - want > 4 ? -4 : want - px);
        if (px + mv < 0 || px + mv + 48 > LW) mv = 0;
        if (mv) {
            fill(220, px, 6, 48, 0);
            fill(220, px + mv, 6, 48, 1);
            px += mv;
            mark(220, 226);
        }
        if (step % 40 == 20) { /* a brick breaks */
            int r = rand() % 6, c = rand() % 12;
            fill(30 + r * 10, 8 + c * 32, 8, 30, 0);
            mark(30 + r * 10, 38 + r * 10);
        }
        if (step % 60 == 30) { /* score digit */
            fill(4, 4, 10, 8, rand() & 1);
            mark(4, 14);
        }
        if (s_py0 < s_py1) present(s_py0, s_py1);
        if (scan_once()) {
            bytes += s_last_scan_bytes;
            rows += (uint64_t)s_last_scan_rows;
            driven += s_last_scan_live;
            scans++;
        }
    }
    double avg = (double)bytes / scans, full = (double)rows * BYTES_PER_ROW(LWB) / scans;
    finish();
    uint64_t excess = 0, ndriven = 0; /* |net pulses - budget x (final - initial)| over the panel pixels that were driven */
    long worst = 0;
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            if (c_npul[y][x] == 0) continue;
            long e = labs((long)c_nblk[y][x] - (long)c_nwht[y][x] - (long)S.budget * ((long)c_init[y][x] - pbit(s_shown, y, x)));
            excess += (uint64_t)e, ndriven++;
            if (e > worst) worst = e;
        }
    printf("%s: %d scans, %.0f driven pixels, %.1f rows and %.0f bytes per scan (full-width rows: %.0f bytes, %.0f%%); "
           "DC excess per driven panel pixel: mean %.2f, worst %ld pulses\n",
           name, scans, (double)driven / scans, (double)rows / scans, avg, full, 100.0 * avg / full,
           (double)excess / (double)ndriven, worst);
    check_end();
    return avg / full;
}

static void test_game_scenario_bytes(void) {
    TEST_ASSERT_TRUE_MESSAGE(game_scenario(1, false, "one ball") <= 0.4, "one ball: more than 40% of the full-width rows");
    /* several objects sharing rows at distant x fall into one run as wide as their union, so the gain is smaller here */
    TEST_ASSERT_TRUE_MESSAGE(game_scenario(3, true, "three balls and an item") <= 0.6,
                             "three balls: more than 60% of the full-width rows");
}

/* Fuzzer for narrow windows (checks 1-3, 6, 7 too): a few small objects (1 to 16 px) moving in x and y, often touching x = 0, x = LW-1 and byte
 * boundaries; random cancels (some after a failed activation) and batch ends; all checks of scan_once at every scan. */
static void test_fuzz_local_objects(void) {
    static const uint8_t budgets[] = {2, 4, 6, 8};
    for (int run = 0; run < 10; run++) {
        boot(budgets[run % 4], 900u + (unsigned)run);
        int ox[3], oy[3], ow[3], oh[3];
        for (int k = 0; k < 3; k++) {
            ow[k] = 1 + rand() % 16, oh[k] = 1 + rand() % 16;
            ox[k] = rand() % 3 == 0 ? (rand() & 1 ? 0 : LW - ow[k]) : rand() % (LW - ow[k] + 1);
            oy[k] = rand() % (LH - oh[k] + 1);
        }
        for (int step = 0; step < 80; step++) {
            int k = rand() % 3;
            int nx = ox[k] + rand() % 11 - 5, ny = oy[k] + rand() % 7 - 3;
            if (rand() % 8 == 0) nx = rand() & 1 ? 0 : LW - ow[k]; /* jump to an edge */
            if (nx < 0) nx = 0;
            if (nx > LW - ow[k]) nx = LW - ow[k];
            if (ny < 0) ny = 0;
            if (ny > LH - oh[k]) ny = LH - oh[k];
            int v = rand() & 1;
            fill(oy[k], ox[k], oh[k], ow[k], !v);
            fill(ny, nx, oh[k], ow[k], v);
            int y0 = oy[k] < ny ? oy[k] : ny, y1 = (oy[k] > ny ? oy[k] : ny) + oh[k];
            ox[k] = nx, oy[k] = ny;
            (void)present(y0, y1);
            (void)scan_once();
            int gap = rand() % 3;
            for (int g = 0; g < gap; g++) (void)scan_once();
            int r = rand() % 25;
            if (r == 0 || r == 1) {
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
            if (rand() % 20 == 0) {
                finish();
                check_end();
            }
        }
        finish();
        check_end();
    }
}

static void test_window_x_bounds(void) {
    /* x window in panel bytes: X addresses are pixels 8*xb .. 8*(xb+nb)-1, the X counter starts at the left end; full width =
     * the full-width helper; 0, max and max+1 at both edges */
    ssd1677_window_t a, b;
    TEST_ASSERT_TRUE(ssd1677_window(10, 4, &a));
    TEST_ASSERT_TRUE(ssd1677_window_x(10, 4, 0, PWB, &b));
    TEST_ASSERT_EQUAL_MEMORY(&a, &b, sizeof a);
    TEST_ASSERT_EQUAL_UINT8(0x00, a.x_range[0]);
    TEST_ASSERT_EQUAL_UINT8(0x1F, a.x_range[2]); /* 799 = 0x31F */
    TEST_ASSERT_EQUAL_UINT8(0x03, a.x_range[3]);
    TEST_ASSERT_TRUE(ssd1677_window_x(0, 2, 98, 2, &b)); /* logical byte 49 = panel bytes 98, 99 = pixels 784..799 */
    TEST_ASSERT_EQUAL_UINT8(784 & 0xFF, b.x_range[0]);
    TEST_ASSERT_EQUAL_UINT8(784 >> 8, b.x_range[1]);
    TEST_ASSERT_EQUAL_UINT8(799 & 0xFF, b.x_range[2]);
    TEST_ASSERT_EQUAL_UINT8(799 >> 8, b.x_range[3]);
    TEST_ASSERT_EQUAL_UINT8(784 & 0xFF, b.x_count[0]);
    TEST_ASSERT_EQUAL_UINT8(784 >> 8, b.x_count[1]);
    TEST_ASSERT_TRUE(ssd1677_window_x(10, 4, 0, 1, &b)); /* the y part does not depend on x */
    TEST_ASSERT_EQUAL_MEMORY(a.y_range, b.y_range, sizeof a.y_range);
    TEST_ASSERT_EQUAL_MEMORY(a.y_count, b.y_count, sizeof a.y_count);
    TEST_ASSERT_EQUAL_UINT8(7, b.x_range[2]);
    TEST_ASSERT_TRUE(ssd1677_window_x(0, PH, PWB - 1, 1, &b));
    TEST_ASSERT_FALSE(ssd1677_window_x(0, 2, -1, 2, &b));
    TEST_ASSERT_FALSE(ssd1677_window_x(0, 2, 0, 0, &b));
    TEST_ASSERT_FALSE(ssd1677_window_x(0, 2, PWB - 1, 2, &b));
    TEST_ASSERT_FALSE(ssd1677_window_x(0, 2, 0, PWB + 1, &b));
    TEST_ASSERT_FALSE(ssd1677_window_x(PH - 1, 2, 0, 2, &b));
    TEST_ASSERT_FALSE(ssd1677_window_x(0, 2, 0, 2, NULL));
}

int main(void) {
    static const char *const model_name[] = {"whole-RAM swap", "swap inside the last RAM window only"};
    UNITY_BEGIN();
    RUN_TEST(test_window_x_bounds);
    for (int m = SWAP_WHOLE; m <= SWAP_WINDOW; m++) {
        c_model = m;
        printf("--- fake chip swap model: %s ---\n", model_name[m]);
        RUN_TEST(test_single_pixel_gets_budget_pulses);
        RUN_TEST(test_empty_change_is_nothing);
        RUN_TEST(test_edges_rows_and_columns);
        RUN_TEST(test_full_screen_change);
        RUN_TEST(test_retarget_reverses);
        RUN_TEST(test_reversal_returns_pulses);
        RUN_TEST(test_fuzz_reversal_balance);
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
        RUN_TEST(test_moving_ball_bytes_bounded);
        RUN_TEST(test_paddle_sideways_bytes_bounded);
        RUN_TEST(test_game_scenario_bytes);
        RUN_TEST(test_fuzz_local_objects);
    }
    return UNITY_END();
}
