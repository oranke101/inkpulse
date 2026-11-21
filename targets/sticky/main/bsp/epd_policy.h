#ifndef BSP_EPD_POLICY_H
#define BSP_EPD_POLICY_H

/* E-paper refresh policy: a pure state machine (own DU waveform plus wash). The caller supplies the time in ms, so it is
 * tested on the PC (tests/test_epd_policy.c). The refresh task (ssd1677_display.c) accumulates presents with epd_policy_present
 * and, whenever the panel is idle, asks epd_policy_next for one action. Presents that arrive while the panel is busy are merged
 * into the next one (union of their ranges).
 *
 * Actions:
 *   FULL  - factory full refresh (about 1.7 s). The first picture (after init), epd_policy_request_full (before sleep or power
 *           off), and the safety interval (EPD_SAFETY_DU DU without a wash).
 *   PART  - factory-waveform partial refresh (RED = the picture currently on the panel, so only changed pixels are driven,
 *           about 0.5 to 0.64 s). For a present flagged as wide and when the changed rows cover at least half the
 *           height. The range is only this present's range; the range dirtied by DU is left for the idle wash.
 *   WASH  - factory-waveform differential refresh (RED = inverted BW, so every pixel in the window is driven again). Taken when
 *           EPD_IDLE_WASH_MS have passed since the last present, for the range dirtied by DU only. Washing on every wide change
 *           pushed unchanged pixels in the same direction again and again (DC imbalance) and left marks that even a full
 *           refresh did not erase (seen after 36 washes). Therefore wide changes use PART.
 *   DU    - own short waveform (about 183 ms), the normal case. With per-pixel drive (epd_scan.h) it is an accept (counters are
 *           set on the changed pixels); the safety count (EPD_SAFETY_DU) and the dirty range are counted by accepts and their
 *           ranges, not by scans.
 *   SCAN  - one per-pixel scan (range 0, 0; the driver knows the window). Only when the driver reported "counters left" via
 *           epd_policy_scan_left(true) and no present is pending. Priority FULL > PART > DU (accept) > SCAN > wash > OFF; presents
 *           are taken between scans. If PART or FULL comes up while counters are left, cancel_scan is true (the driver cancels
 *           and syncs the batch, then does that action).
 *   OFF   - analog power off (0x03). Only when the driver reported power on via epd_policy_powered(true), nothing is pending, no
 *           scan is left, no range needs washing (game mode never washes, so it does not wait for that), and EPD_IDLE_OFF_MS
 *           have passed since the last action ended (epd_policy_done) — outside game mode, only after the idle wash.
 * The three driver inputs (scan allowed, scan left, powered) start false; with them false the sequence of actions is the
 * plain DU-and-wash policy.
 *
 * Game mode (epd_policy_set_game): no PART for big changes, no idle WASH (repeatedly washing the same rows of the playfield
 * is the DC-imbalance pattern above) and no count-based FULL. The app requests FULL at natural stops (epd_policy_request_full);
 * only if it never does, a time-based safety FULL is taken EPD_GAME_SAFETY_MS after the last clean (time rather than a count,
 * because the accept rate depends on the scan rate; 8 minutes without a FULL showed no ghosting).
 * Ranges are logical rows [y0, y1). */

#include <stdbool.h>
#include <stdint.h>

#define EPD_IDLE_WASH_MS 1500u /* idle wash: insurance against re-write ghosting */
#define EPD_SAFETY_DU 200u     /* a FULL after this many DU without a wash or full (DC balance insurance) */
/* Game-mode backstop: a FULL this long after the last clean if the app has not asked for one. */
#define EPD_GAME_SAFETY_MS 600000u
#define EPD_IDLE_OFF_MS 1500u  /* analog power off after this much rest since the last action (time spent powered was not the cause of the grey band) */

typedef enum { EPD_ACT_NONE = 0, EPD_ACT_DU, EPD_ACT_WASH, EPD_ACT_FULL, EPD_ACT_PART, EPD_ACT_SCAN, EPD_ACT_OFF } epd_act_kind_t;

typedef struct {
    epd_act_kind_t kind;
    int y0, y1;       /* 0, 0 for NONE, SCAN and OFF; FULL is always 0..h */
    bool cancel_scan; /* PART and FULL: cancel the batch with counters left first */
} epd_act_t;

typedef struct {
    int h;              /* logical height */
    int pend_y0, pend_y1; /* accumulated present range (empty when y0 >= y1) */
    bool pend_wide;
    bool pend_full;
    int dirty_y0, dirty_y1; /* range changed by DU since the last wash or full */
    uint32_t du_since_clean; /* DU count since the last wash or full */
    uint32_t last_present_ms;
    bool any_present;
    bool scan_ok;   /* per-pixel drive in use (false for the SSD2677 and for mode A) */
    bool scan_left; /* driver: counters are left */
    bool powered;   /* driver: analog power is on */
    uint32_t last_act_ms; /* when the last action (not NONE or OFF) was taken, or when it ended once the driver reports the end */
    bool game;            /* game mode (epd_policy_set_game) */
    uint32_t clean_ms;    /* when the last WASH or FULL was taken (game-mode backstop clock) */
} epd_policy_t;

/* Initial state: the first action is FULL (the panel content is unknown). */
void epd_policy_init(epd_policy_t *p, int h);

/* One present: clip the range to [0, h) and accumulate it. An empty range is nothing even with wide (nothing changed). */
void epd_policy_present(epd_policy_t *p, int y0, int y1, bool wide, uint32_t now_ms);

/* Make the next action a full refresh (sleep, power off, manual clean). */
void epd_policy_request_full(epd_policy_t *p);

/* Allow per-pixel drive (driver modes B and B8, SSD1677 only). Turning it off also clears scan-left. */
void epd_policy_allow_scan(epd_policy_t *p, bool ok);

/* The driver reports before every epd_policy_next whether counters are left (ignored unless scan is allowed). */
void epd_policy_scan_left(epd_policy_t *p, bool left);

/* The driver reports when analog power changes (on, off, reset, failure). */
void epd_policy_powered(epd_policy_t *p, bool on);

/* The driver finished the action it took (a wash or PART takes about 0.5 s; the OFF deadline counts from the end). */
void epd_policy_done(epd_policy_t *p, uint32_t now_ms);

/* Game mode on/off (see EPD_GAME_SAFETY_MS). Off = the plain DU-and-wash policy. */
void epd_policy_set_game(epd_policy_t *p, bool on);

/* Take one action when the panel is idle (the state moves as if it had finished). NONE when there is nothing to do. */
epd_act_t epd_policy_next(epd_policy_t *p, uint32_t now_ms);

/* With nothing pending: ms until the next time to wake (idle wash or off deadline; 0 if scans are left). UINT32_MAX when there is
 * nothing to wait for, 0 when a deadline has already passed. */
uint32_t epd_policy_wait_ms(const epd_policy_t *p, uint32_t now_ms);

/* Is work pending (accumulated presents or a full request; the idle wash does not count)? */
bool epd_policy_pending(const epd_policy_t *p);

#endif /* BSP_EPD_POLICY_H */
