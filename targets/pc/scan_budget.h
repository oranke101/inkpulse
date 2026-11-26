#ifndef SCAN_BUDGET_H
#define SCAN_BUDGET_H

/* PC scan-budget model: feeds a stream of presented frames through the real per-pixel scan state
 * (targets/sticky/main/bsp/epd_scan.c) and refresh policy (epd_policy.c, game mode) in the order the driver uses them
 * (bsp/ssd1677_display.c refresh task), with a modeled panel clock:
 *   - a present compares the frame with the latest one and adds the changed rows to the policy's pending range;
 *   - whenever the modeled panel is free: pending rows -> accept (pack the latest frame, epd_scan_accept) and, if any pixel
 *     changed, one scan in the same job; otherwise one scan while counters are left; otherwise idle until the next present.
 *     Presents that arrive while a scan runs are merged (the coalescing);
 *   - one scan takes act_ms + us_per_byte * RAM data bytes of both planes (the bytes the driver counts as "bytes avg");
 *     the end-of-batch sync costs us_per_byte * its bytes and is reported apart (the device does not count it either).
 * The first frame after scan_budget_init is the picture of the factory full refresh that starts a scene (no scans).
 * Pure C; one scan_budget_t is about 200 KB (allocate it statically or on the heap). */

#include <stdbool.h>
#include <stdint.h>

#include "epd_policy.h"
#include "epd_scan.h"
#include "fb.h"
#include "ssd1677_pack.h"

typedef struct {
    double act_ms;      /* activation (0x0C, BUSY) per scan; default 40 */
    double us_per_byte; /* SPI + mask cost per RAM data byte (both planes); default 1.66 */
    uint8_t budget;     /* pulses per changed pixel (GAME_SCAN_PULSES in targets/sticky/main/common.h); default 6 */
} scan_budget_cfg_t;

#define SCAN_BUDGET_CFG_DEFAULT {40.0, 1.66, 6}
#define SCAN_BUDGET_HIST_BIN 16 /* bytes per histogram bin (p95) */
#define SCAN_BUDGET_HIST_N (2 * SSD1677_H * SSD1677_WB / SCAN_BUDGET_HIST_BIN + 1)

typedef struct {
    uint32_t frames, presents;          /* frames fed after the first; frames with changed rows */
    uint32_t accepts, scans;            /* accepts that re-armed pixels; scans */
    uint64_t bytes, rows, runs, live;   /* sums over scans: RAM bytes (both planes), rows written, runs, pixels driven */
    uint32_t bytes_max, rows_max, runs_max, live_max;
    uint32_t bytes_p95;                 /* upper bound of the p95 bin */
    uint64_t accepted_px, sync_bytes;   /* pixels re-armed by accepts; bytes of end-of-batch syncs */
    uint32_t syncs;
    double span_ms;                     /* first frame to the end of the last scan (or the last frame if later) */
    double busy_ms;                     /* modeled panel time (scans + syncs) */
    double scans_per_s, bytes_avg, rows_avg, runs_avg, live_avg;
    double lag_avg_ms, lag_max_ms;      /* present -> end of the scan that accepted it ("first ink") */
} scan_budget_report_t;

typedef struct {
    scan_budget_cfg_t cfg;
    epd_scan_t scan;
    epd_policy_t pol;
    uint8_t cnt[EPD_SCAN_CNT_BYTES], drv[EPD_SCAN_DRV_BYTES];
    uint8_t shown[SSD1677_H * SSD1677_WB]; /* 2x picture on the panel */
    uint8_t tx[SSD1677_H * SSD1677_WB];    /* packed accept rows */
    uint8_t shadow[FB_SIZE];               /* latest presented frame */
    bool started;
    double t0_ms, panel_ms, last_frame_ms; /* panel_ms: when the modeled panel is free */
    double batch_t0_ms;                    /* earliest present not yet accepted (-1 = none) */
    double lag_sum_ms;
    uint32_t lag_n;
    scan_budget_report_t r;
    uint32_t hist[SCAN_BUDGET_HIST_N];
} scan_budget_t;

/* Reset with cfg (NULL = defaults). false (state unusable) if the budget is outside 1..EPD_SCAN_BUDGET_MAX. */
bool scan_budget_init(scan_budget_t *sb, const scan_budget_cfg_t *cfg);

/* Present fb (FB layout, 1 = ink) at t_ms (non-decreasing). The first call after init is the full-refresh picture. */
void scan_budget_frame(scan_budget_t *sb, const uint8_t *fb, double t_ms);

/* Run the modeled panel until nothing is pending and no counter is left (the device's wait_shown). */
void scan_budget_drain(scan_budget_t *sb);

/* Modeled time of one scan that writes `bytes` RAM bytes (both planes): activation plus transfer. */
double scan_budget_scan_ms(const scan_budget_t *sb, double bytes);

/* Totals and averages so far (call after scan_budget_drain to match the device's per-scene numbers). */
void scan_budget_report(const scan_budget_t *sb, scan_budget_report_t *out);

/* Play spans as the device cleans them: a span runs from the end of a natural stop (whose FULL resets the panel) to the
 * start of the next. Feed every 20 ms frame with the game's quiet flag; keep the scan_span_t static (it holds a model). */
typedef struct {
    scan_budget_t sb;
    bool open; /* a span is being measured */
} scan_span_t;

typedef enum { SCAN_SPAN_NONE, SCAN_SPAN_START, SCAN_SPAN_END } scan_span_ev_t;

/* prev = the frame before cur (the stop's picture when a span starts). On SCAN_SPAN_END *rep holds the span's report. */
scan_span_ev_t scan_span_frame(scan_span_t *sp, const uint8_t *prev, const uint8_t *cur, bool quiet, double t_ms,
                               scan_budget_report_t *rep);
/* At the end of a run: closes a span still open (drained, reported in *rep) and returns true; false if none was open. */
bool scan_span_close(scan_span_t *sp, scan_budget_report_t *rep);

#endif /* SCAN_BUDGET_H */
