/* eink_sim.h — PC-side model of the Sticky's per-pixel scan drive ("mode B").
 *
 * Model (docs/plan.md §1, §2, §5):
 * - Scans happen at a fixed rate; between scans nothing on screen changes.
 * - At each scan, a pixel whose target differs from the target it is being
 *   driven toward is re-armed with `pulses` pulses (the drive's pulse budget,
 *   one pulse per scan) toward the new target. Pixels that keep their target
 *   keep counting. Each pulse moves the ink level one step (0 = white ..
 *   `pulses` = black). Default 4 (the driver's default 2 x 4 shape); the game shape is
 *   2 x 6 (targets/sticky/main/common.h: ~17.8 scans/s, full dark ~0.39 s,
 *   i.e. ~7 scans, which matches one step per scan with 6 levels).
 * - Black->white is weaker: every completed erase leaves a faint residue
 *   (accumulating up to EINK_RESID_MAX) that only a wash removes.
 * - Wash: after EINK_WASH_IDLE_US without any change in the presented image,
 *   the panel washes for EINK_WASH_US, then every pixel shows its target
 *   exactly (as of wash start) with no residue.
 * Not modelled: the "big batch -> factory PART" rule and the safety FULL.
 * No SDL here, so the headless tool can use it.
 */
#ifndef INKPULSE_EINK_SIM_H
#define INKPULSE_EINK_SIM_H

#include <stdbool.h>
#include <stdint.h>

#include "fb.h"

#define EINK_LEVELS 4      /* default pulse budget */
#define EINK_LEVELS_MAX 16
#define EINK_RESID_MAX 3
#define EINK_WASH_IDLE_US 1500000
#define EINK_WASH_US 600000

typedef struct {
    uint8_t ink[FB_H][FB_W];    /* 0..levels shown ink level */
    uint8_t pulses[FB_H][FB_W]; /* pulses left in the current drive */
    uint8_t drive[FB_H][FB_W];  /* target being driven toward (0/1) */
    uint8_t resid[FB_H][FB_W];  /* erase residue 0..EINK_RESID_MAX */
    uint8_t target[FB_SIZE];    /* latest presented image */
    uint8_t wash_img[FB_SIZE];  /* image captured at wash start */

    int levels;                 /* pulse budget per drive = steps to full black */
    int64_t scan_period_us;
    int64_t next_scan_us;
    int64_t last_change_us;
    int64_t wash_end_us;   /* > 0 while washing */
    bool washed_since_change;
    uint32_t scans;        /* total scans run */
    uint32_t washes;
} eink_sim_t;

void eink_init(eink_sim_t *s, int scans_per_s, int64_t now_us);
void eink_set_rate(eink_sim_t *s, int scans_per_s);
/* Pulse budget per drive (1..EINK_LEVELS_MAX); call before presenting. */
void eink_set_pulses(eink_sim_t *s, int pulses);
/* Show `fb` cleanly at once (as after a full refresh), keeping the rate. */
void eink_snap(eink_sim_t *s, const uint8_t *fb, int64_t now_us);
/* Give the panel a new image (coalesces like the driver's shadow buffer). */
void eink_present(eink_sim_t *s, const uint8_t *fb, int64_t now_us);
/* Run every scan (and wash) due up to now. */
void eink_advance(eink_sim_t *s, int64_t now_us);
bool eink_washing(const eink_sim_t *s);
/* Display grey 0 (black) .. 255 (white) for a pixel. */
uint8_t eink_grey(const eink_sim_t *s, int x, int y);
/* Mean ink of a rectangle as a percentage of full black (clipped). */
int eink_rect_ink_pct(const eink_sim_t *s, int x, int y, int w, int h);
/* Pixels whose target is white but still show ink or residue. */
int eink_count_stale_white(const eink_sim_t *s);

#endif
