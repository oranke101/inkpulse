/* PC scan-budget model (see scan_budget.h). Mirrors the refresh task of bsp/ssd1677_display.c: policy -> accept + scan,
 * scan while counters are left, sync at the end of a batch. */
#include "scan_budget.h"

#include <string.h>

bool scan_budget_init(scan_budget_t *sb, const scan_budget_cfg_t *cfg) {
    static const scan_budget_cfg_t def = SCAN_BUDGET_CFG_DEFAULT;
    memset(sb, 0, sizeof *sb);
    sb->cfg = cfg ? *cfg : def;
    if (!epd_scan_init(&sb->scan, sb->cnt, sb->drv, sb->cfg.budget)) return false;
    epd_policy_init(&sb->pol, SSD1677_LH);
    epd_policy_set_game(&sb->pol, true);
    epd_policy_allow_scan(&sb->pol, true);
    sb->batch_t0_ms = -1;
    return true;
}

static void sync(scan_budget_t *sb) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_sync_runs(&sb->scan, runs);
    if (n == 0) return;
    uint64_t bytes = 0;
    for (int i = 0; i < n; i++) bytes += 2u * (uint64_t)(runs[i].y1 - runs[i].y0) * 2u * (uint64_t)(runs[i].x1 - runs[i].x0);
    bytes *= 2; /* both planes */
    sb->r.syncs++;
    sb->r.sync_bytes += bytes;
    double ms = sb->cfg.us_per_byte * (double)bytes / 1000.0;
    sb->panel_ms += ms;
    sb->r.busy_ms += ms;
    epd_scan_synced(&sb->scan);
}

double scan_budget_scan_ms(const scan_budget_t *sb, double bytes) {
    return sb->cfg.act_ms + sb->cfg.us_per_byte * bytes / 1000.0;
}

/* scan_one in the driver: plan -> write both planes of every run -> activate -> step; sync when no counter is left. */
static void scan_one(scan_budget_t *sb) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    uint32_t live = sb->scan.live;
    int n = epd_scan_plan(&sb->scan, runs);
    if (n == 0) return;
    uint32_t rows = 0, bytes = 0;
    for (int i = 0; i < n; i++) {
        uint32_t h = (uint32_t)(runs[i].y1 - runs[i].y0);
        rows += h;
        bytes += h * 2u * 2u * (uint32_t)(runs[i].x1 - runs[i].x0);
    }
    bytes *= 2; /* both planes, as s_st.scan_bytes */
    double ms = scan_budget_scan_ms(sb, (double)bytes);
    sb->panel_ms += ms;
    sb->r.busy_ms += ms;
    epd_scan_step(&sb->scan);
    scan_budget_report_t *r = &sb->r;
    r->scans++;
    r->bytes += bytes;
    r->rows += rows;
    r->runs += (uint32_t)n;
    r->live += live;
    if (bytes > r->bytes_max) r->bytes_max = bytes;
    if (rows > r->rows_max) r->rows_max = rows;
    if ((uint32_t)n > r->runs_max) r->runs_max = (uint32_t)n;
    if (live > r->live_max) r->live_max = live;
    uint32_t b = bytes / SCAN_BUDGET_HIST_BIN;
    sb->hist[b < SCAN_BUDGET_HIST_N ? b : SCAN_BUDGET_HIST_N - 1]++;
    if (!epd_scan_active(&sb->scan)) sync(sb);
}

static void accept(scan_budget_t *sb, int y0, int y1) {
    if (!ssd1677_pack_rows(sb->shadow, FB_STRIDE, y0, y1, false, sb->tx)) return;
    uint32_t n = epd_scan_accept(&sb->scan, sb->shown, sb->tx, y0, y1);
    double t_present = sb->batch_t0_ms;
    sb->batch_t0_ms = -1;
    if (n == 0) return; /* already visible */
    sb->r.accepts++;
    sb->r.accepted_px += n;
    scan_one(sb);
    if (t_present >= 0) {
        double lag = sb->panel_ms - t_present;
        sb->lag_sum_ms += lag;
        sb->lag_n++;
        if (lag > sb->r.lag_max_ms) sb->r.lag_max_ms = lag;
    }
}

/* Run the panel until it is free at or after t_until (t_until < 0: until idle). */
static void advance(scan_budget_t *sb, double t_until) {
    while (t_until < 0 || sb->panel_ms < t_until) {
        epd_policy_scan_left(&sb->pol, epd_scan_active(&sb->scan));
        epd_act_t a = epd_policy_next(&sb->pol, (uint32_t)sb->panel_ms);
        if (a.kind == EPD_ACT_DU) {
            accept(sb, a.y0, a.y1);
        } else if (a.kind == EPD_ACT_SCAN) {
            scan_one(sb);
        } else if (a.kind == EPD_ACT_FULL) { /* the game-mode backstop (10 min) — not reached by a scene; untimed */
            if (a.cancel_scan) epd_scan_cancel(&sb->scan);
            sync(sb);
            (void)ssd1677_pack_rows(sb->shadow, FB_STRIDE, 0, SSD1677_LH, false, sb->shown);
        } else { /* NONE, OFF (and PART/WASH, which game mode never takes): idle until the next present */
            if (t_until >= 0) sb->panel_ms = t_until;
            return;
        }
        epd_policy_done(&sb->pol, (uint32_t)sb->panel_ms);
    }
}

void scan_budget_frame(scan_budget_t *sb, const uint8_t *fb, double t_ms) {
    if (!sb->started) { /* the factory full refresh that starts the scene: panel = fb, nothing to scan */
        sb->started = true;
        memcpy(sb->shadow, fb, FB_SIZE);
        (void)ssd1677_pack_rows(fb, FB_STRIDE, 0, SSD1677_LH, false, sb->shown);
        (void)epd_policy_next(&sb->pol, (uint32_t)t_ms); /* takes the initial FULL request */
        sb->t0_ms = sb->panel_ms = sb->last_frame_ms = t_ms;
        return;
    }
    advance(sb, t_ms);
    int c0 = -1, c1 = -1;
    for (int y = 0; y < FB_H; y++) {
        uint8_t *dst = sb->shadow + (size_t)y * FB_STRIDE;
        const uint8_t *src = fb + (size_t)y * FB_STRIDE;
        if (memcmp(dst, src, FB_STRIDE) != 0) {
            memcpy(dst, src, FB_STRIDE);
            if (c0 < 0) c0 = y;
            c1 = y + 1;
        }
    }
    sb->r.frames++;
    sb->last_frame_ms = t_ms;
    if (c0 < 0) return;
    epd_policy_present(&sb->pol, c0, c1, false, (uint32_t)t_ms);
    sb->r.presents++;
    if (sb->batch_t0_ms < 0) sb->batch_t0_ms = t_ms;
}

void scan_budget_drain(scan_budget_t *sb) {
    if (sb->started) advance(sb, -1);
}

void scan_budget_report(const scan_budget_t *sb, scan_budget_report_t *out) {
    *out = sb->r;
    double end = sb->panel_ms > sb->last_frame_ms ? sb->panel_ms : sb->last_frame_ms;
    out->span_ms = sb->started ? end - sb->t0_ms : 0;
    uint32_t n = out->scans;
    if (n) {
        out->bytes_avg = (double)out->bytes / n;
        out->rows_avg = (double)out->rows / n;
        out->runs_avg = (double)out->runs / n;
        out->live_avg = (double)out->live / n;
        uint32_t need = (uint32_t)((uint64_t)n * 95 + 99) / 100, acc = 0;
        for (int b = 0; b < SCAN_BUDGET_HIST_N; b++) {
            acc += sb->hist[b];
            if (acc >= need) {
                uint32_t hi = (uint32_t)(b + 1) * SCAN_BUDGET_HIST_BIN - 1;
                out->bytes_p95 = hi < out->bytes_max ? hi : out->bytes_max;
                break;
            }
        }
    }
    out->scans_per_s = out->span_ms > 0 ? n * 1000.0 / out->span_ms : 0;
    out->lag_avg_ms = sb->lag_n ? sb->lag_sum_ms / sb->lag_n : 0;
}

scan_span_ev_t scan_span_frame(scan_span_t *sp, const uint8_t *prev, const uint8_t *cur, bool quiet, double t_ms,
                               scan_budget_report_t *rep) {
    if (quiet)
        return scan_span_close(sp, rep) ? SCAN_SPAN_END : SCAN_SPAN_NONE;
    scan_span_ev_t ev = SCAN_SPAN_NONE;
    if (!sp->open) {
        (void)scan_budget_init(&sp->sb, NULL); /* the default config is valid */
        scan_budget_frame(&sp->sb, prev, t_ms); /* the stop's picture, as after the FULL */
        sp->open = true;
        ev = SCAN_SPAN_START;
    }
    scan_budget_frame(&sp->sb, cur, t_ms);
    return ev;
}

bool scan_span_close(scan_span_t *sp, scan_budget_report_t *rep) {
    if (!sp->open)
        return false;
    scan_budget_drain(&sp->sb);
    scan_budget_report(&sp->sb, rep);
    sp->open = false;
    return true;
}
