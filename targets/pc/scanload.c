/* inkpulse_scanload — runs the load-scene matrix (targets/sticky/main/load_scene.c, the same scenes as the device app
 * -DINKPULSE_APP=load) through the scan-budget model (scan_budget.c) and prints one line per scene.
 *
 *   inkpulse_scanload [--seconds S] [--act-ms MS] [--us-per-byte US] [--budget N] [--scene K] [--seed-add N]
 *
 * --seed-add N adds N to every scene's seed (to see how much a scene's numbers depend on its random layout).
 *
 * Frames are presented every 20 ms (the device loop); each scene starts from its own factory full refresh, and the
 * numbers include draining the scans left at the end (the device waits for the panel before logging). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "load_scene.h"
#include "scan_budget.h"

#define FRAME_MS 20

static scan_budget_t s_sb;
static load_scene_t s_sc;
static uint8_t s_fb[FB_SIZE];

static int usage(void) {
    fprintf(stderr, "usage: inkpulse_scanload [--seconds S] [--act-ms MS] [--us-per-byte US] [--budget N] [--scene K] [--seed-add N]\n");
    return 2;
}

int main(int argc, char **argv) {
    scan_budget_cfg_t cfg = SCAN_BUDGET_CFG_DEFAULT;
    int seconds = LOAD_SCENE_SECONDS, only = 0;
    uint32_t seed_add = 0;
    for (int i = 1; i < argc; i++) {
        if (i + 1 >= argc) return usage();
        const char *k = argv[i], *v = argv[++i];
        if (strcmp(k, "--seconds") == 0) seconds = atoi(v);
        else if (strcmp(k, "--act-ms") == 0) cfg.act_ms = atof(v);
        else if (strcmp(k, "--us-per-byte") == 0) cfg.us_per_byte = atof(v);
        else if (strcmp(k, "--budget") == 0) cfg.budget = (uint8_t)atoi(v);
        else if (strcmp(k, "--scene") == 0) only = atoi(v);
        else if (strcmp(k, "--seed-add") == 0) seed_add = (uint32_t)strtoul(v, NULL, 10);
        else return usage();
    }
    if (seconds <= 0 || only < 0 || only > load_scene_matrix_n) return usage();
    printf("scanload: %d s per scene, scan = %.1f ms + %.2f us/byte, %u pulses, frame every %d ms\n", seconds, cfg.act_ms,
           cfg.us_per_byte, (unsigned)cfg.budget, FRAME_MS);
    printf("%-2s %-34s %7s %7s %7s %6s %5s %5s %7s %6s %6s %5s %6s\n", "#", "scene", "B/scan", "p95", "max", "rows",
           "runs", "scn/s", "live", "busy%", "lag", "lagmx", "acc/s");
    for (int i = 0; i < load_scene_matrix_n; i++) {
        if (only && i + 1 != only) continue;
        if (!scan_budget_init(&s_sb, &cfg)) {
            fprintf(stderr, "scanload: budget %u rejected\n", (unsigned)cfg.budget);
            return 2;
        }
        load_scene_params_t p = load_scene_matrix[i];
        p.seed += seed_add;
        load_scene_init(&s_sc, &p);
        for (uint32_t t = 0; t <= (uint32_t)seconds * 1000u; t += FRAME_MS) {
            load_scene_render(&s_sc, s_fb, t);
            load_scene_draw_label(s_fb, i + 1);
            scan_budget_frame(&s_sb, s_fb, (double)t);
        }
        scan_budget_drain(&s_sb);
        scan_budget_report_t r;
        scan_budget_report(&s_sb, &r);
        char d[64];
        load_scene_describe(&load_scene_matrix[i], d, sizeof d);
        printf("%-2d %-34s %7.0f %7u %7u %6.1f %5.2f %5.1f %7.0f %6.1f %6.0f %5.0f %6.1f\n", i + 1, d, r.bytes_avg,
               (unsigned)r.bytes_p95, (unsigned)r.bytes_max, r.rows_avg, r.runs_avg, r.scans_per_s, r.live_avg,
               r.span_ms > 0 ? 100.0 * r.busy_ms / r.span_ms : 0.0, r.lag_avg_ms, r.lag_max_ms,
               r.span_ms > 0 ? r.accepts * 1000.0 / r.span_ms : 0.0);
    }
    return 0;
}
