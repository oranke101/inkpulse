#ifndef BSP_EPD_SCAN_H
#define BSP_EPD_SCAN_H

/* Per-pixel scan state for the SSD1677 (pure logic, no hardware). Every changed logical pixel gets a remaining-drive count
 * (4-bit counter); each scan (two frames, command 0x0C) pushes only the pixels with a nonzero counter one pulse towards their
 * target. A new glyph therefore joins the next scan immediately instead of waiting for a short refresh per key. SPI and BUSY
 * belong to ssd1677_display.c (target); this file also compiles on the PC (tests/test_epd_scan.c uses a fake chip: every
 * refresh drives all pixels where RED != BW, then swaps the two planes).
 *
 * Driver sequence (the test fake chip imitates it exactly; this order is the contract):
 *   accept  - the refresh task compares the new panel rows of the present range with shown (the panel-resolution 2x picture),
 *             sets counter = budget on every changed logical pixel and shown <- new picture. Run one scan in the same task
 *             right away (cancelling without a scan would leave the change invisible until the idle wash).
 *   scan    - epd_scan_plan -> runs; per run epd_scan_masks -> write RED (0x26) and BW (0x24) -> activate (0x0C) -> on success
 *             epd_scan_step.
 *   end     - when all counters are 0, rewrite the rows from epd_scan_sync_runs with shown on both planes (no activation),
 *             then epd_scan_synced. Do this before any other refresh (factory PART, wash, full): after a differential
 *             refresh plus plane swap the two planes inside the window differ from the picture, and a mode-2 refresh scans the
 *             whole panel regardless of the window.
 *   cancel  - PART, FULL, sleep and so on: epd_scan_cancel, then the same sync as at the end. The leftover faintness is covered
 *             by a later clean (the accept range is in the policy's dirty range). shown already holds the target, so the only
 *             way to redraw a cancelled pixel is a wash (RED = inverted): differential refreshes (DU-style, PART) do not drive
 *             that pixel. Recovery from a failed activation is therefore "cancel, sync, wash that range"
 *             (test_cancel_loses_todo_wash_recovers).
 *
 * Masks: T = shown panel bit (1 = white), D = drive bit (logical, doubled to 2x). RED = ~(T & D), BW = T | ~D. A driven pixel has
 * RED != BW (to white: RED 0, BW 1; to black: RED 1, BW 0); a stopped pixel has 1 on both planes. So the planes of a written
 * window differ from the picture, and the previous window is the whole written window. Ranges are logical rows [y0, y1).
 *
 * Banding: instead of one growing window, two row sets are kept, so a scan writes only the rows that need it (for example a
 * ball band and a paddle band) and not everything between them:
 *   last  - rows that had driven pixels (RED != BW) in the last scan. After the chip's plane swap those bits point the other
 *           way, so these rows must be rewritten by the next scan. Rows whose pixels are all stopped hold RED = BW = 1, which
 *           the swap leaves unchanged.
 *   dirty - rows any scan wrote since the last sync (their planes differ from the picture). The end-of-batch / cancel sync
 *           rewrites these.
 * A scan writes runs = rows with act > 0 plus last (epd_scan_plan, which also marks them dirty). Invariant (fake-chip test 2):
 * before and after every scan, no pixel outside the rows that scan writes has RED != BW. */


#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ssd1677_pack.h"

#define EPD_SCAN_CNT_BYTES (SSD1677_LH * SSD1677_LW / 2) /* 48,000: 4-bit counters, 200 bytes per row, even x = high nibble */
#define EPD_SCAN_DRV_BYTES (SSD1677_LH * SSD1677_LWB)    /* 12,000: drive bits (1 = counter > 0), MSB = left */
#define EPD_SCAN_BUDGET_MAX 15

typedef struct {
    uint8_t *cnt; /* caller-provided buffer (kept separate from drv so the counters can live in PSRAM) */
    uint8_t *drv;
    uint16_t act[SSD1677_LH]; /* driven pixels per row */
    uint32_t live;            /* total driven pixels */
    uint8_t budget;
    uint8_t last[SSD1677_LH];  /* 1 = row had driven pixels in the last scan (must be rewritten next scan) */
    uint8_t dirty[SSD1677_LH]; /* 1 = row written by a scan since the last sync (planes differ from the picture) */
    uint16_t n_dirty;          /* number of dirty rows */
} epd_scan_t;

/* One run of logical rows [y0, y1) to write. Runs from plan/sync are sorted, disjoint and non-empty. */
typedef struct {
    int16_t y0, y1;
} epd_scan_run_t;
#define EPD_SCAN_MAX_RUNS 8 /* more fragments than this are merged across the smallest gaps (writing extra rows is safe) */

/* Zero the buffers and start with no batch. Rejects (false, state unchanged) a budget outside 1..EPD_SCAN_BUDGET_MAX. */
bool epd_scan_init(epd_scan_t *s, uint8_t *cnt, uint8_t *drv, uint8_t budget);

/* Change the budget (B <-> B8) - only with no batch and no pending sync (otherwise false, state unchanged). */
bool epd_scan_set_budget(epd_scan_t *s, uint8_t budget);

/* accept - rows are the new panel rows for logical rows [y0, y1) (output of ssd1677_pack_rows, 2*(y1-y0) rows x SSD1677_WB);
 * shown is the whole panel-resolution 2x picture (SSD1677_H rows). Every changed logical pixel (even if already driving) gets
 * counter = budget, and those rows of shown <- rows. Returns the number of pixels re-armed (0 = nothing changed). If the range
 * is not 0 <= y0 < y1 <= SSD1677_LH it returns 0 and changes nothing. */
uint32_t epd_scan_accept(epd_scan_t *s, uint8_t *shown, const uint8_t *rows, int y0, int y1);

/* Is any counter left (is there something to scan)? */
bool epd_scan_active(const epd_scan_t *s);

/* Rows the next scan must write = rows with act > 0 plus last, as at most EPD_SCAN_MAX_RUNS runs (runs closer than
 * EPD_SCAN_MERGE_GAP rows are joined). Marks the returned rows dirty: call only when that scan's planes will be written.
 * Returns the number of runs, 0 when no counter is left (then call epd_scan_sync_runs). */
#define EPD_SCAN_MERGE_GAP 2
int epd_scan_plan(epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]);

/* Masks for panel rows 2*w0..2*w1 of window [w0, w1); red and bw are each 2*(w1-w0) rows x SSD1677_WB. Call once per run. */
void epd_scan_masks(const epd_scan_t *s, const uint8_t *shown, int w0, int w1, uint8_t *red, uint8_t *bw);

/* One scan finished (activation succeeded): last <- rows that were driving, then every driving pixel's counter - 1. */
void epd_scan_step(epd_scan_t *s);

/* Rows to rewrite with the picture on both planes (no activation); only when no counter is left and some row is dirty.
 * Returns the number of runs (0 = nothing to sync). */
int epd_scan_sync_runs(const epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]);

/* The sync is done: dirty and last are cleared. */
void epd_scan_synced(epd_scan_t *s);

/* Cancel the batch: all counters and drive bits to 0. Dirty rows stay (rows a failed scan wrote were already marked by
 * epd_scan_plan); the caller syncs with epd_scan_sync_runs. */
void epd_scan_cancel(epd_scan_t *s);

#endif /* BSP_EPD_SCAN_H */
