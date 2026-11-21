/* E-paper refresh policy: see epd_policy.h. Pure C (time is injected), tested by tests/test_epd_policy.c. */
#include "epd_policy.h"

static bool range_empty(int y0, int y1) { return y0 >= y1; }

static void range_union(int *y0, int *y1, int a0, int a1) {
    if (range_empty(a0, a1)) return;
    if (range_empty(*y0, *y1)) {
        *y0 = a0;
        *y1 = a1;
        return;
    }
    if (a0 < *y0) *y0 = a0;
    if (a1 > *y1) *y1 = a1;
}

void epd_policy_init(epd_policy_t *p, int h) {
    *p = (epd_policy_t){0};
    p->h = h;
    p->pend_full = true; /* the panel content is unknown at first */
}

void epd_policy_present(epd_policy_t *p, int y0, int y1, bool wide, uint32_t now_ms) {
    if (y0 < 0) y0 = 0;
    if (y1 > p->h) y1 = p->h;
    if (range_empty(y0, y1)) return;
    range_union(&p->pend_y0, &p->pend_y1, y0, y1);
    p->pend_wide = p->pend_wide || wide;
    p->last_present_ms = now_ms;
    p->any_present = true;
}

void epd_policy_request_full(epd_policy_t *p) { p->pend_full = true; }

static void clean(epd_policy_t *p) {
    p->dirty_y0 = p->dirty_y1 = 0;
    p->du_since_clean = 0;
}

static void clear_pending(epd_policy_t *p) {
    p->pend_y0 = p->pend_y1 = 0;
    p->pend_wide = false;
    p->pend_full = false;
}

void epd_policy_allow_scan(epd_policy_t *p, bool ok) {
    p->scan_ok = ok;
    if (!ok) p->scan_left = false;
}

void epd_policy_scan_left(epd_policy_t *p, bool left) { p->scan_left = p->scan_ok && left; }

void epd_policy_powered(epd_policy_t *p, bool on) { p->powered = on; }

void epd_policy_done(epd_policy_t *p, uint32_t now_ms) { p->last_act_ms = now_ms; }

void epd_policy_set_game(epd_policy_t *p, bool on) { p->game = on; }

static bool off_due(const epd_policy_t *p, uint32_t now_ms, uint32_t *left_ms) {
    /* A dirty range waits for its wash with power on, but game mode never washes (the range only empties at a FULL), so
     * there it must not keep power on. */
    if (!p->powered || p->scan_left || (!p->game && !range_empty(p->dirty_y0, p->dirty_y1))) return false;
    uint32_t since = (uint32_t)(now_ms - p->last_act_ms);
    *left_ms = since >= EPD_IDLE_OFF_MS ? 0 : EPD_IDLE_OFF_MS - since;
    return true;
}

epd_act_t epd_policy_next(epd_policy_t *p, uint32_t now_ms) {
    epd_act_t a = {EPD_ACT_NONE, 0, 0, false};
    const bool have = !range_empty(p->pend_y0, p->pend_y1);
    const bool big = have && (p->pend_y1 - p->pend_y0) * 2 >= p->h; /* changed rows cover at least half the height */
    uint32_t off_left;
    const bool safety = p->game ? (have && (uint32_t)(now_ms - p->clean_ms) >= EPD_GAME_SAFETY_MS)
                                : (have && !p->pend_wide && !big && p->du_since_clean >= EPD_SAFETY_DU);
    if (p->pend_full || safety) {
        a = (epd_act_t){EPD_ACT_FULL, 0, p->h, p->scan_left};
        clean(p);
        p->clean_ms = now_ms;
        clear_pending(p);
        p->scan_left = false;
    } else if (have && (p->pend_wide || (big && !p->game))) {
        a = (epd_act_t){EPD_ACT_PART, p->pend_y0, p->pend_y1, p->scan_left}; /* no wash here: marks from DU are left to the idle wash (epd_policy.h) */
        clear_pending(p);
        p->scan_left = false;
    } else if (have) {
        a = (epd_act_t){EPD_ACT_DU, p->pend_y0, p->pend_y1, false};
        range_union(&p->dirty_y0, &p->dirty_y1, p->pend_y0, p->pend_y1);
        p->du_since_clean++;
        clear_pending(p);
    } else if (p->scan_left) {
        a.kind = EPD_ACT_SCAN; /* the driver reports the state again before the next call to next */
    } else if (!p->game && !range_empty(p->dirty_y0, p->dirty_y1) && p->any_present &&
               (uint32_t)(now_ms - p->last_present_ms) >= EPD_IDLE_WASH_MS) {
        a = (epd_act_t){EPD_ACT_WASH, p->dirty_y0, p->dirty_y1, false};
        clean(p);
        p->clean_ms = now_ms;
    } else if (off_due(p, now_ms, &off_left) && off_left == 0) {
        a.kind = EPD_ACT_OFF;
        p->powered = false;
        return a;
    }
    if (a.kind != EPD_ACT_NONE) p->last_act_ms = now_ms;
    return a;
}

uint32_t epd_policy_wait_ms(const epd_policy_t *p, uint32_t now_ms) {
    if (p->pend_full || !range_empty(p->pend_y0, p->pend_y1) || p->scan_left) return 0;
    uint32_t w = UINT32_MAX, off_left;
    if (!p->game && !range_empty(p->dirty_y0, p->dirty_y1) && p->any_present) {
        uint32_t since = (uint32_t)(now_ms - p->last_present_ms);
        w = since >= EPD_IDLE_WASH_MS ? 0 : EPD_IDLE_WASH_MS - since;
    } else if (off_due(p, now_ms, &off_left)) {
        w = off_left;
    }
    return w;
}

bool epd_policy_pending(const epd_policy_t *p) {
    return p->pend_full || !range_empty(p->pend_y0, p->pend_y1);
}
