/* iw_headless.c — INKWELL without a window.
 *
 *   inkwell_headless run [--seconds N] [--stage S] [--seed X]
 *       A wandering player (the tilt changes direction every 0.4–1.4 s, a tap at every READY) rolls the ball. Frames are
 *       rendered every 20 ms like the device loop and fed to the scan-budget model of the driver (scan_budget.h). One
 *       line per attempt (start → hole, goal, time up or pause) with the modelled scan load; totals at the end.
 *   inkwell_headless games [--seeds N]
 *       The demo player over N whole games: stages cleared, balls lost, length.
 *   inkwell_headless pbm --stage S FILE
 *       Writes the stage's READY picture as a PBM (to look at a layout).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fb.h"
#include "inkwell.h"
#include "iw_demo.h"
#include "pc_io.h"
#include "scan_budget.h"
#include "util.h"

#define FRAME_TICKS (IW_TICK_HZ / 50) /* 20 ms */

static uint8_t s_prev[FB_SIZE], s_cur[FB_SIZE];

/* One line per attempt; adds the attempt to the totals. */
static void print_attempt(const scan_span_t *sp, const scan_budget_report_t *rep, int stage, uint32_t ms,
                          const char *end, uint32_t walls, scan_budget_report_t *tot, double *busy_sum) {
    printf("%5u %5u  %-8s %6u | %7.1f %7.0f | %14d %5d %5d  %8.1f %4u | %7.0f %4.0f\n", (unsigned)stage,
           (unsigned)(ms / 1000), end, (unsigned)walls, rep->scans_per_s, scan_budget_scan_ms(&sp->sb, rep->bytes_p95),
           (int)rep->bytes_avg, (int)rep->bytes_p95, (int)rep->bytes_max, rep->rows_avg, (unsigned)rep->rows_max,
           rep->lag_avg_ms, rep->lag_max_ms);
    tot->scans += rep->scans;
    tot->bytes += rep->bytes;
    tot->rows += rep->rows;
    *busy_sum += rep->span_ms;
}

static int cmd_run(int argc, char **argv) {
    int seconds = 600, stage = 1;
    uint32_t seed = 1;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) stage = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (uint32_t)strtoul(argv[++i], NULL, 0) | 1u;
        else {
            fprintf(stderr, "run: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    static iw_game_t g;
    static scan_span_t span; /* one span per attempt: the stop's FULL resets the panel */
    iw_start_at(&g, stage);
    iw_render(&g, s_cur);
    memcpy(s_prev, s_cur, FB_SIZE);
    iw_input_t tilt = {0};
    uint32_t next_turn = 0, t_ms = 0, start_ms = 0, walls0 = 0, walls = 0, holes = 0, goals = 0;
    scan_budget_report_t rep, tot = {0};
    double busy_sum = 0;
    printf("stage  secs  end       walls | scans/s  p95 ms | bytes/scan avg p95 max  rows avg max | lag avg max ms\n");
    for (uint32_t f = 0; f < (uint32_t)seconds * 50; f++) {
        for (int k = 0; k < FRAME_TICKS; k++) {
            iw_input_t in = tilt;
            in.tap = g.state == IW_ST_READY || (g.state == IW_ST_OVER && g.state_ticks > 2 * IW_TICK_HZ);
            if (next_turn > g.tick + 280) /* a restart counts ticks from 0 again: drop the old game's turn */
                next_turn = g.tick;
            if (g.tick >= next_turn) {
                tilt.tx = (int16_t)((int)(xorshift32(&seed) % 1601) - 800);
                tilt.ty = (int16_t)((int)(xorshift32(&seed) % 1601) - 800);
                next_turn = g.tick + (uint32_t)(80 + xorshift32(&seed) % 200);
            }
            iw_step(&g, &in);
            for (int e = 0; e < g.n_events; e++) { /* totals over every game (a restart zeroes the core's counts) */
                walls += g.events[e].type == IW_EV_WALL;
                holes += g.events[e].type == IW_EV_HOLE;
                goals += g.events[e].type == IW_EV_GOAL;
            }
        }
        t_ms += 20;
        iw_render(&g, s_cur);
        const scan_span_ev_t ev = scan_span_frame(&span, s_prev, s_cur, iw_wants_quiet(&g), t_ms, &rep);
        if (ev == SCAN_SPAN_END) {
            const char *end = g.state == IW_ST_PAUSED ? "pause"
                              : g.state == IW_ST_OVER ? "over"
                              : g.next_stage          ? "goal"
                              : g.visible             ? "time up"
                                                      : "hole";
            print_attempt(&span, &rep, g.stage, t_ms - start_ms, end, g.walls - walls0, &tot, &busy_sum);
        } else if (ev == SCAN_SPAN_START) {
            start_ms = t_ms;
            walls0 = g.walls;
        }
        memcpy(s_prev, s_cur, FB_SIZE);
    }
    if (scan_span_close(&span, &rep)) /* the run ended mid-attempt: report that part too */
        print_attempt(&span, &rep, g.stage, t_ms - start_ms, "cut", g.walls - walls0, &tot, &busy_sum);
    if (tot.scans)
        printf("total: %u scans, %.1f scans/s of play, bytes/scan avg %.0f, rows avg %.1f; walls %u holes %u goals %u, "
               "stage %u lap %u\n",
               (unsigned)tot.scans, busy_sum > 0 ? tot.scans * 1000.0 / busy_sum : 0.0, (double)tot.bytes / tot.scans,
               (double)tot.rows / tot.scans, (unsigned)walls, (unsigned)holes, (unsigned)goals, (unsigned)g.stage,
               (unsigned)g.lap);
    return 0;
}

/* The demo player over whole games: stages cleared, balls lost by cause, length. */
static int cmd_games(int argc, char **argv) {
    int seeds = 10;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) seeds = atoi(argv[++i]);
        else {
            fprintf(stderr, "games: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    static iw_game_t g;
    for (int s = 1; s <= seeds; s++) {
        iw_demo_t d;
        iw_start(&g);
        iw_demo_init(&d, (uint32_t)s * 31 + 7);
        uint32_t ticks = 0, timeups = 0;
        while (g.state != IW_ST_OVER && ticks < 3600u * IW_TICK_HZ) {
            iw_input_t in = {0};
            iw_demo_input(&d, &g, &in);
            iw_step(&g, &in);
            for (int k = 0; k < g.n_events; k++) timeups += g.events[k].type == IW_EV_TIME_UP;
            ticks++;
        }
        printf("seed %3d: stages cleared %2u, holes %u, time up %u, walls %4u, score %5u, %u min %02u s\n", s,
               (unsigned)g.goals, (unsigned)g.holes, (unsigned)timeups, (unsigned)g.walls, (unsigned)g.score,
               (unsigned)(ticks / IW_TICK_HZ / 60), (unsigned)(ticks / IW_TICK_HZ % 60));
    }
    return 0;
}

static int cmd_pbm(int argc, char **argv) {
    int stage = 1;
    const char *out = NULL;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--stage")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "pbm: missing value for --stage\n");
                return 2;
            }
            stage = atoi(argv[++i]);
        } else {
            out = argv[i];
        }
    }
    if (!out) {
        fprintf(stderr, "pbm: no output file\n");
        return 2;
    }
    static iw_game_t g;
    iw_start_at(&g, stage);
    iw_render(&g, s_cur);
    return pc_write_pbm(out, s_cur) ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "run")) return cmd_run(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "pbm")) return cmd_pbm(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "games")) return cmd_games(argc - 2, argv + 2);
    fprintf(stderr, "usage: %s run [--seconds N] [--stage S] [--seed X]\n       %s pbm --stage S FILE\n       %s games [--seeds N]\n",
            argv[0], argv[0], argv[0]);
    return 2;
}
