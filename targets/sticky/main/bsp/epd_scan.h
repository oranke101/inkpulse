#ifndef BSP_EPD_SCAN_H
#define BSP_EPD_SCAN_H

/* Per-pixel scan state for the SSD1677 (pure logic, no hardware). Every changed logical pixel gets a remaining-drive count
 * (4-bit counter); each scan (two frames, command 0x0C) pushes only the pixels with a nonzero counter one pulse towards their
 * target. A new change therefore joins the next scan immediately instead of waiting for a whole refresh. SPI and BUSY
 * belong to ssd1677_display.c (target); this file also compiles on the PC (tests/test_epd_scan.c uses a fake chip: every
 * refresh drives all pixels where RED != BW, then swaps the two planes).
 *
 * Driver sequence (the test fake chip imitates it exactly; this order is the contract):
 *   accept  - the refresh task compares the new panel rows of the present range with shown (the panel-resolution 2x picture),
 *             sets counter = budget - counter on every changed logical pixel and shown <- new picture. A settled pixel
 *             (counter 0) gets the full budget; a pixel still driving is reversed (two colours only) and goes back exactly
 *             as far as it went, so black and white pulses stay equal (DC balance); one armed but not yet driven stops. Run
 *             one scan in the same task right away (cancelling without a scan would leave the change invisible until the
 *             idle wash).
 *   scan    - epd_scan_plan -> runs; per run epd_scan_masks -> write RED (0x26) and BW (0x24) -> activate (0x0C) -> on success
 *             epd_scan_step.
 *   end     - when all counters are 0, rewrite the rectangles from epd_scan_sync_runs with shown on both planes (no activation),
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
 * area differ from the picture there. Ranges are logical rows [y0, y1) and logical bytes [x0, x1) (8 logical pixels each =
 * panel bytes 2*x0 .. 2*x1-1 on panel rows 2*y0 .. 2*y1-1).
 *
 * Banding: instead of one growing window, two per-row byte spans are kept, so a scan writes only the rectangles that need it
 * (for example a ball band and a paddle band, each only as wide as the bytes being driven) and not everything between them:
 *   last  - per row, the bytes that had driven pixels (RED != BW) in the last scan. After the chip's plane swap those bits
 *           point the other way (or, if the swap does not reach them, still point the old way), so these bytes must be
 *           rewritten by the next scan. Every other written byte holds RED = BW (1 on both planes), and a swap - of the whole
 *           RAM or of any part of it - never turns equal planes into differing ones. Only the driven span is kept, not the
 *           written one, so a span follows a moving object instead of growing with it.
 *   dirty - per row, the bytes any scan wrote since the last sync (their planes differ from the picture). The end-of-batch /
 *           cancel sync rewrites these.
 * A scan writes runs = per row the span of bytes with act > 0 united with last (epd_scan_plan, which also marks the written
 * rectangles dirty). Invariant (fake-chip test 2, under both swap models): before and after every scan, no pixel outside the
 * rectangles that scan writes has RED != BW. */


#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ssd1677_pack.h"

#define EPD_SCAN_CNT_BYTES (SSD1677_LH * SSD1677_LW / 2) /* 48,000: 4-bit counters, 200 bytes per row, even x = high nibble */
#define EPD_SCAN_DRV_BYTES (SSD1677_LH * SSD1677_LWB)    /* 12,000: drive bits (1 = counter > 0), MSB = left */
#define EPD_SCAN_BUDGET_MAX 15

/* Logical bytes [x0, x1) of one row; empty when x1 <= x0. */
typedef struct {
    uint8_t x0, x1;
} epd_scan_span_t;

typedef struct {
    uint8_t *cnt; /* caller-provided buffer (kept separate from drv so the counters can live in PSRAM) */
    uint8_t *drv;
    uint16_t act[SSD1677_LH]; /* driven pixels per row */
    uint32_t live;            /* total driven pixels */
    uint8_t budget;
    epd_scan_span_t last[SSD1677_LH];  /* bytes with driven pixels in the last scan (must be rewritten next scan) */
    epd_scan_span_t dirty[SSD1677_LH]; /* bytes written by a scan since the last sync (planes differ from the picture) */
    uint16_t n_dirty;                  /* number of rows with a non-empty dirty span */
} epd_scan_t;

/* One rectangle to write: logical rows [y0, y1) x logical bytes [x0, x1). Runs from plan/sync are sorted by row, disjoint in
 * rows and non-empty. A run's byte range is the union of the spans of its rows. */
typedef struct {
    int16_t y0, y1;
    int16_t x0, x1; /* logical bytes [x0, x1) of each row in the run to write */
} epd_scan_run_t;
#define EPD_SCAN_MAX_RUNS 8 /* more fragments than this are merged across the smallest gaps (writing extra bytes is safe) */

/* Zero the buffers and start with no batch. Rejects (false, state unchanged) a budget outside 1..EPD_SCAN_BUDGET_MAX. */
bool epd_scan_init(epd_scan_t *s, uint8_t *cnt, uint8_t *drv, uint8_t budget);

/* Change the budget (B <-> B8) - only with no batch and no pending sync (otherwise false, state unchanged). */
bool epd_scan_set_budget(epd_scan_t *s, uint8_t budget);

/* accept - rows are the new panel rows for logical rows [y0, y1) (output of ssd1677_pack_rows, 2*(y1-y0) rows x SSD1677_WB);
 * shown is the whole panel-resolution 2x picture (SSD1677_H rows). Every changed logical pixel gets counter = budget - counter
 * (settled: full budget; still driving: the pulses it already received, so it goes back as far as it went; armed but not
 * yet driven: 0, it stops), and those rows of shown <- rows. Returns the number of changed pixels (0 = nothing changed; a
 * nonzero result can leave nothing to scan if every changed pixel stopped). If the range is not 0 <= y0 < y1 <=
 * SSD1677_LH it returns 0 and changes nothing. */
uint32_t epd_scan_accept(epd_scan_t *s, uint8_t *shown, const uint8_t *rows, int y0, int y1);

/* Is any counter left (is there something to scan)? */
bool epd_scan_active(const epd_scan_t *s);

/* Rectangles the next scan must write = per row the bytes with drive bits united with last, as at most EPD_SCAN_MAX_RUNS runs
 * (row groups closer than EPD_SCAN_MERGE_GAP rows are joined). Marks the returned rectangles dirty: call only when that
 * scan's planes will be written. Returns the number of runs, 0 when no counter is left (then call epd_scan_sync_runs). */
#define EPD_SCAN_MERGE_GAP 2
int epd_scan_plan(epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]);

/* Masks for the panel rectangle of run r: panel rows [2*r->y0, 2*r->y1), panel bytes [2*r->x0, 2*r->x1). red and bw are each
 * 2*(y1-y0) rows of 2*(x1-x0) bytes, packed. Call once per run. */
void epd_scan_masks(const epd_scan_t *s, const uint8_t *shown, const epd_scan_run_t *r, uint8_t *red, uint8_t *bw);

/* One scan finished (activation succeeded): last <- per row the bytes that were driving, then every driving pixel's
 * counter - 1. */
void epd_scan_step(epd_scan_t *s);

/* Rectangles (covering every dirty byte) to rewrite with the picture on both planes (no activation); only when no counter is
 * left and some row is dirty. Returns the number of runs (0 = nothing to sync). */
int epd_scan_sync_runs(const epd_scan_t *s, epd_scan_run_t runs[EPD_SCAN_MAX_RUNS]);

/* The sync is done: dirty and last are cleared. */
void epd_scan_synced(epd_scan_t *s);

/* Cancel the batch: all counters and drive bits to 0. Dirty spans stay (what a failed scan wrote was already marked by
 * epd_scan_plan); the caller syncs with epd_scan_sync_runs. */
void epd_scan_cancel(epd_scan_t *s);

#endif /* BSP_EPD_SCAN_H */
