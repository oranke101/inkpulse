/* Load test (-DINKPULSE_APP=load): measures what a tap-only missile-defence game (STARFALL) costs the scan driver, to size
 * its caps (growing lines, rings, erasing trails at once) from measurements. Automated like the gap test (D5): no input.
 *
 * - Runs the scene matrix of load_scene.c (the same frames inkpulse_scanload feeds the PC model), LOAD_SCENE_SECONDS each,
 *   in game mode with the game's scan shape (GAME_SCAN_FRAMES x GAME_SCAN_PULSES). Each scene starts with a factory full
 *   refresh; the scene clock starts once it is shown. Every LOOP_MS the scene is rendered whole and only the changed
 *   rectangles are presented (fb_dirty_rects -> hal_display_present, as game_app.c does). The scene number is shown
 *   top-left ("S<n>").
 * - The driver has no stats call, so the app reads its `epd:` diagnostics lines: a log hook (esp_log_set_vprintf) keeps a
 *   copy of the two lines (they print only when the refresh task is idle, at most every 10 s, with cumulative totals). At a
 *   scene end the app stops presenting, waits until the panel is idle (all scans and the sync done) and then for a fresh
 *   `epd:` line, and logs the deltas against the line from the previous scene end:
 *     load: scene N/M start - <params> seed=...
 *     load: scene N result - <params> | ... scans/s=... bytes/scan=... rows/scan=... busy=...ms | inked med/p95=... | ...
 *   "inked" / "first ink" come from the driver's latency rings (the last 128 batches, i.e. the end of this scene).
 *   A scene with cancels > 0 fell back from scan mode and is marked INVALID.
 * - At the end: a summary table (`load: |` lines), a jingle and a frozen "DONE" screen. Power button: hold 2 s = off. */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "buzzer.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "load_scene.h"
#include "ssd1677_display.h"

static const char *TAG = "load";

#define MAX_RECTS 8
#define EPD_LINE_WAIT_MS 15000 /* the driver prints at most every 10 s, and only when idle */
#define LINE_LEN 512

/* ── epd: line capture ── */

static vprintf_like_t s_prev_vprintf = vprintf; /* set before the hook can run */
static char s_line[2][LINE_LEN]; /* [0] "epd: chip=... shown median", [1] "epd: stack free=... inked median" */
static volatile uint32_t s_seq;  /* bumped after each captured [1] line (both are printed by the same diag tick) */

static int pass_on(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = s_prev_vprintf(fmt, ap);
    va_end(ap);
    return n;
}

/* Runs in the logging task (for these lines the display refresh task): one vsnprintf into a static buffer, no parsing. */
static int log_hook(const char *fmt, va_list ap) {
    int which = strstr(fmt, "inked median") ? 1 : strstr(fmt, "shown median") ? 0 : -1;
    if (which < 0) return s_prev_vprintf(fmt, ap);
    (void)vsnprintf(s_line[which], LINE_LEN, fmt, ap);
    int n = pass_on("%s", s_line[which]);
    if (which == 1) s_seq++;
    return n;
}

typedef struct {
    bool ok;
    unsigned presents, accepts, scans, rows_max, cancels, inked_med, inked_p95, shown_med, shown_p95, errors;
    unsigned busy_x10, rows_x10, bytes; /* busy ms and rows avg in tenths (printed %.1f), bytes avg (printed %.0f) */
} epd_stats_t;

/* The number right after key in line, in tenths ("40.3" -> 403, "12" -> 120). Plain digit parsing: the device libc's
 * scanf may lack floats. */
static bool num10(const char *line, const char *key, unsigned *out) {
    const char *p = strstr(line, key);
    if (p == NULL) return false;
    p += strlen(key);
    if (*p < '0' || *p > '9') return false;
    unsigned v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (unsigned)(*p++ - '0');
    v *= 10;
    if (*p == '.' && p[1] >= '0' && p[1] <= '9') v += (unsigned)(p[1] - '0');
    *out = v;
    return true;
}

static bool num(const char *line, const char *key, unsigned *out) {
    unsigned v;
    if (!num10(line, key, &v)) return false;
    *out = v / 10;
    return true;
}

/* Fields of the driver's two epd: lines (diag_tick in bsp/ssd1677_display.c):
 *   epd: chip=... present=N ... shown median=Nms p95=Nms errors=N
 *   epd: stack free=... accept=N scan=N(busy X.Xms rows avg X.X max N bytes avg N) cancel=N inked median=Nms p95=Nms ... */
static epd_stats_t parse_epd(void) {
    epd_stats_t s = {0};
    const char *l0 = s_line[0], *l1 = s_line[1], *ink = strstr(l1, "inked median="), *sh = strstr(l0, "shown median=");
    s.ok = num(l1, "accept=", &s.accepts) && num(l1, "scan=", &s.scans) && num10(l1, "(busy ", &s.busy_x10) &&
           num10(l1, "rows avg ", &s.rows_x10) && num(l1, " max ", &s.rows_max) && num(l1, "bytes avg ", &s.bytes) &&
           num(l1, "cancel=", &s.cancels) && ink && num(ink, "inked median=", &s.inked_med) && num(ink, "p95=", &s.inked_p95) &&
           num(l0, "present=", &s.presents) && sh && num(sh, "shown median=", &s.shown_med) && num(sh, "p95=", &s.shown_p95) &&
           num(l0, "errors=", &s.errors);
    return s;
}

/* ── scenes ── */

typedef struct {
    bool valid, have;
    unsigned frames, presents, scene_ms, scans, cancels, inked_med, inked_p95, shown_med, shown_p95, render_max_us, late;
    double scans_per_s, bytes_avg, rows_avg, busy_ms;
} result_t;

static load_scene_t s_sc;
static uint8_t s_cur[FB_SIZE], s_prev[FB_SIZE];
static result_t s_res[16];

static void present_changes(void) {
    fb_rect_t r[MAX_RECTS];
    int n = fb_dirty_rects(s_prev, s_cur, r, MAX_RECTS);
    if (n == 0) return;
    hal_rect_t h[MAX_RECTS];
    for (int i = 0; i < n; i++) h[i] = (hal_rect_t){r[i].x, r[i].y, r[i].w, r[i].h};
    hal_err_t e = hal_display_present(s_cur, h, (size_t)n);
    if (e != HAL_OK) ESP_LOGW(TAG, "present failed %d", (int)e);
    memcpy(s_prev, s_cur, sizeof s_prev);
}

static void present_full_clean(void) {
    esp32s3_display_request_clean();
    hal_err_t e = hal_display_present(s_cur, NULL, 0);
    if (e != HAL_OK) ESP_LOGW(TAG, "present failed %d", (int)e);
    memcpy(s_prev, s_cur, sizeof s_prev);
    esp32s3_display_wait_shown();
}

static void delay_polling(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += LOOP_MS) {
        power_button_poll();
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
}

/* Delta of a cumulative average: (avg2 * n2 - avg1 * n1) / (n2 - n1); the averages are in units of 1/scale. */
static double avg_delta(unsigned a2, unsigned n2, unsigned a1, unsigned n1, double scale) {
    return n2 > n1 ? ((double)a2 * n2 - (double)a1 * n1) / (double)(n2 - n1) / scale : 0.0;
}

static uint32_t s_base_seq; /* s_seq of the line *base was parsed from */

static void run_scene(int i, epd_stats_t *base) {
    const load_scene_params_t *p = &load_scene_matrix[i];
    result_t *r = &s_res[i];
    char d[64];
    load_scene_describe(p, d, sizeof d);
    load_scene_init(&s_sc, p);
    load_scene_render(&s_sc, s_cur, 0);
    load_scene_draw_label(s_cur, i + 1);
    present_full_clean();
    unsigned want_presents = 1; /* driver presents this scene beyond the changed frames: the FULL's present */
    if (s_seq != s_base_seq) { /* a line printed after the FULL: still this scene's start state (FULL included) */
        epd_stats_t b = parse_epd();
        if (b.ok) *base = b, want_presents = 0;
        s_base_seq = s_seq;
    }
    ESP_LOGI(TAG, "load: scene %d/%d start - %s seed=%" PRIu32, i + 1, load_scene_matrix_n, d, p->seed);

    int64_t t0 = esp_timer_get_time(), prev = t0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(LOOP_MS));
        power_button_poll();
        int64_t now = esp_timer_get_time();
        uint32_t t = (uint32_t)((now - t0) / 1000);
        if (t > LOAD_SCENE_SECONDS * 1000u) break;
        if (now - prev > LOOP_MS * 1500) r->late++; /* more than 1.5 loop periods since the last frame */
        prev = now;
        load_scene_render(&s_sc, s_cur, t);
        load_scene_draw_label(s_cur, i + 1);
        uint32_t us = (uint32_t)(esp_timer_get_time() - now);
        if (us > r->render_max_us) r->render_max_us = us;
        if (memcmp(s_prev, s_cur, sizeof s_cur) != 0) r->presents++;
        present_changes();
        r->frames++;
    }
    uint32_t seq0 = s_seq;
    esp32s3_display_wait_shown(); /* scans drained, batch synced */
    r->scene_ms = (unsigned)((esp_timer_get_time() - t0) / 1000);
    for (uint32_t w = 0; s_seq == seq0 && w < EPD_LINE_WAIT_MS; w += LOOP_MS) {
        power_button_poll();
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
    if (s_seq == seq0) {
        ESP_LOGW(TAG, "load: scene %d - no epd: line within %d ms, no driver numbers", i + 1, EPD_LINE_WAIT_MS);
        return;
    }
    epd_stats_t now = parse_epd();
    if (!now.ok) {
        ESP_LOGW(TAG, "load: scene %d - epd: line not understood: %s", i + 1, s_line[1]);
        return;
    }
    r->have = true;
    r->scans = now.scans - base->scans;
    r->cancels = now.cancels - base->cancels;
    unsigned dp = now.presents - base->presents;
    r->valid = r->cancels == 0 && now.errors == base->errors && dp == r->presents + want_presents; /* else a stale line */
    r->scans_per_s = r->scene_ms ? r->scans * 1000.0 / r->scene_ms : 0;
    r->bytes_avg = avg_delta(now.bytes, now.scans, base->bytes, base->scans, 1.0);
    r->rows_avg = avg_delta(now.rows_x10, now.scans, base->rows_x10, base->scans, 10.0);
    r->busy_ms = avg_delta(now.busy_x10, now.scans, base->busy_x10, base->scans, 10.0);
    r->inked_med = now.inked_med, r->inked_p95 = now.inked_p95, r->shown_med = now.shown_med, r->shown_p95 = now.shown_p95;
    ESP_LOGI(TAG,
             "load: scene %d result - %s | frames=%u presents=%u scene=%ums | scans=%u scans/s=%.1f bytes/scan=%.0f "
             "rows/scan=%.1f busy=%.1fms (rows max %u lifetime) | inked med/p95=%u/%ums first-ink med/p95=%u/%ums | "
             "driver presents=%u cancels=%u errors=%u render max=%uus late loops=%u%s",
             i + 1, d, r->frames, r->presents, r->scene_ms, r->scans, r->scans_per_s, r->bytes_avg, r->rows_avg, r->busy_ms,
             now.rows_max, r->inked_med, r->inked_p95, r->shown_med, r->shown_p95, dp, r->cancels, now.errors - base->errors,
             r->render_max_us, r->late, r->valid ? "" : " INVALID");
    *base = now;
    s_base_seq = s_seq;
}

static void summary(void) {
    ESP_LOGI(TAG, "load: summary (%d scenes, %d s each, shape %d x %d)", load_scene_matrix_n, LOAD_SCENE_SECONDS,
             GAME_SCAN_FRAMES, GAME_SCAN_PULSES);
    ESP_LOGI(TAG, "load: | # | scene                              | scans/s | B/scan | rows | busy ms | inked p95 | ok |");
    for (int i = 0; i < load_scene_matrix_n; i++) {
        const result_t *r = &s_res[i];
        char d[64];
        load_scene_describe(&load_scene_matrix[i], d, sizeof d);
        if (!r->have) {
            ESP_LOGI(TAG, "load: | %d | %-34s | no driver numbers |", i + 1, d);
            continue;
        }
        ESP_LOGI(TAG, "load: | %d | %-34s | %7.1f | %6.0f | %4.0f | %7.1f | %9u | %-2s |", i + 1, d, r->scans_per_s,
                 r->bytes_avg, r->rows_avg, r->busy_ms, r->inked_p95, r->valid ? "ok" : "NO");
    }
}

static void done_screen(void) {
    memset(s_cur, 0, sizeof s_cur);
    const char *t = "DONE";
    fb_draw_text(s_cur, (FB_W - fb_text_width(t, 6)) / 2, FB_H / 2 - FB_GLYPH_H * 3 - 10, t, 6, 1);
    const char *u = "LOAD TEST";
    fb_draw_text(s_cur, (FB_W - fb_text_width(u, 2)) / 2, FB_H / 2 + 30, u, 2, 1);
    present_full_clean();
}

void load_run(void) {
    _Static_assert(sizeof s_res / sizeof s_res[0] >= 8, "results for the matrix");
    s_prev_vprintf = esp_log_set_vprintf(log_hook);
    esp32s3_display_set_game_mode(true);
    if (!esp32s3_display_set_scan_shape(GAME_SCAN_FRAMES, GAME_SCAN_PULSES)) ESP_LOGE(TAG, "scan shape rejected");
    ESP_LOGI(TAG, "load: start - %d scenes of %d s, frame every %d ms", load_scene_matrix_n, LOAD_SCENE_SECONDS, LOOP_MS);
    epd_stats_t base = {0};
    int n = load_scene_matrix_n < (int)(sizeof s_res / sizeof s_res[0]) ? load_scene_matrix_n : (int)(sizeof s_res / sizeof s_res[0]);
    for (int i = 0; i < n; i++) run_scene(i, &base);
    summary();
    static const buzzer_note_t k_done[] = {{2600, 120}, {0, 60}, {3500, 120}, {0, 60}, {4400, 250}};
    buzzer_play(k_done, (int)(sizeof k_done / sizeof k_done[0]), 50);
    done_screen();
    ESP_LOGI(TAG, "load: done");
    for (;;) delay_polling(1000);
}
