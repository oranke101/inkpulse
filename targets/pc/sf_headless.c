/* sf_headless.c — STARFALL without a window: the demo plays, the tool reports load per wave.
 *
 *   starfall_headless run [--seconds N] [--seed S] [--wave W] [--fade F] [--bursts B] [--falling M]
 *                         [--shell-speed V]
 *       Plays one demo game (until game over or N seconds). Frames are rendered every 20 ms like the device loop, diffed
 *       into dirty rectangles (≤ 8, as the device presents them), and fed to the scan-budget model of the driver
 *       (scan_budget.h: the real banded-scan code on the PC, scan time modelled). Per wave it prints peak objects alive and
 *       the modelled scan load; at the end the totals. Tuning: F = trail fade, steps/s (0 = trails stay until
 *       the wave ends), B = live rings at most, M = falling meteors at most, V = shell speed, px/s (at least 1).
 *   starfall_headless games [--seeds N]
 *       N demo games: waves cleared, domes lost, length.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fb.h"
#include "scan_budget.h"
#include "sf_demo.h"
#include "starfall.h"

#define FRAME_TICKS (SF_TICK_HZ / 50) /* 20 ms */

typedef struct {
    int frames, peak_falling, peak_bursts, peak_shells, peak_movers;
    long dirty_bytes_sum;
    int dirty_bytes_max;
} wave_stats_t;

static uint8_t s_prev[FB_SIZE], s_cur[FB_SIZE];

static int dirty_panel_bytes(void) {
    fb_rect_t r[8];
    int n = fb_dirty_rects(s_prev, s_cur, r, 8), bytes = 0;
    for (int i = 0; i < n; i++)
        bytes += r[i].h * 2 * (r[i].w / 8) * 2 * 2; /* panel 2× in both directions, both RAM planes */
    return bytes;
}

static void print_wave(const scan_span_t *sp, const scan_budget_report_t *rep, const wave_stats_t *w, int wave,
                       uint32_t ms) {
    printf("%4d %5u  %7d %5d %6d %6d | %12ld %5d | %7.1f %5.1f %6.0f | %14d %5d %5d  %8.1f  %8.2f\n", wave,
           (unsigned)(ms / 1000), w->peak_falling, w->peak_bursts, w->peak_shells, w->peak_movers,
           w->frames ? w->dirty_bytes_sum / w->frames : 0, w->dirty_bytes_max, rep->scans_per_s,
           rep->busy_ms > 0 ? rep->scans * 1000.0 / rep->busy_ms : 0.0, scan_budget_scan_ms(&sp->sb, rep->bytes_p95),
           (int)rep->bytes_avg, (int)rep->bytes_p95, (int)rep->bytes_max, rep->rows_avg, rep->runs_avg);
}

static int cmd_run(int argc, char **argv) {
    uint32_t seed = 1;
    int seconds = 1800, wave = 1;
    sf_tuning_t tune = sf_default_tuning();
    tune.auto_start = true;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--wave") && i + 1 < argc) wave = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fade") && i + 1 < argc) tune.fade_steps_s = (uint16_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bursts") && i + 1 < argc) tune.max_bursts = (uint8_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--falling") && i + 1 < argc) tune.max_falling = (uint8_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shell-speed") && i + 1 < argc) tune.shell_speed = (uint16_t)atoi(argv[++i]);
        else {
            fprintf(stderr, "run: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    static sf_game_t g;
    sf_demo_t d;
    sf_start_at(&g, seed, wave, &tune);
    sf_demo_init(&d, seed * 31 + 7);
    static scan_span_t span; /* one span per wave: the stop's FULL resets the panel */
    sf_render(&g, s_cur);
    memcpy(s_prev, s_cur, FB_SIZE);
    wave_stats_t w = {0};
    int cur_wave = g.wave;
    uint32_t t_ms = 0, wave_start_ms = 0;
    scan_budget_report_t rep;
    printf("wave  secs  falling rings shells movers | dirty B/frame avg max | scans/s busy  p95 ms | bytes/scan avg p95 max  rows avg  runs avg\n");
    for (uint32_t f = 0; f < (uint32_t)seconds * 50; f++) {
        for (int k = 0; k < FRAME_TICKS; k++) {
            sf_input_t in = {0};
            sf_demo_input(&d, &g, &in);
            sf_step(&g, &in);
        }
        t_ms += 20;
        if (g.state == SF_ST_OVER && g.state_ticks > 2 * SF_TICK_HZ)
            break;
        sf_render(&g, s_cur);
        const bool quiet = sf_wants_quiet(&g);
        const scan_span_ev_t ev = scan_span_frame(&span, s_prev, s_cur, quiet, t_ms, &rep);
        if (ev == SCAN_SPAN_END) /* natural stop: report the wave that just ended */
            print_wave(&span, &rep, &w, cur_wave, t_ms - wave_start_ms);
        if (ev == SCAN_SPAN_START) { /* a wave starts: fresh stats */
            memset(&w, 0, sizeof w);
            cur_wave = g.wave;
            wave_start_ms = t_ms;
        }
        if (!quiet) {
            int bytes = dirty_panel_bytes();
            w.frames++;
            w.dirty_bytes_sum += bytes;
            if (bytes > w.dirty_bytes_max) w.dirty_bytes_max = bytes;
            int fl = sf_falling(&g), bu = sf_live_bursts(&g), sh = sf_live_shells(&g);
            if (fl > w.peak_falling) w.peak_falling = fl;
            if (bu > w.peak_bursts) w.peak_bursts = bu;
            if (sh > w.peak_shells) w.peak_shells = sh;
            if (fl + bu + sh > w.peak_movers) w.peak_movers = fl + bu + sh;
        }
        memcpy(s_prev, s_cur, FB_SIZE);
    }
    if (scan_span_close(&span, &rep)) /* the run ended mid-wave: report that part too */
        print_wave(&span, &rep, &w, cur_wave, t_ms - wave_start_ms);
    printf("end: wave %u, waves cleared %u, score %lu, %s after %u s; meteors down %lu, shots %lu, impacts %lu\n",
           (unsigned)g.wave, (unsigned)g.waves_cleared, (unsigned long)g.score,
           g.state == SF_ST_OVER ? "game over" : "time up", (unsigned)(t_ms / 1000), (unsigned long)g.meteors_down,
           (unsigned long)g.shots, (unsigned long)g.impacts);
    return 0;
}

static int cmd_games(int argc, char **argv) {
    int seeds = 10;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) seeds = atoi(argv[++i]);
        else {
            fprintf(stderr, "games: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    static sf_game_t g;
    sf_tuning_t tune = sf_default_tuning();
    tune.auto_start = true;
    for (int s = 1; s <= seeds; s++) {
        sf_demo_t d;
        sf_start(&g, (uint32_t)s, &tune);
        sf_demo_init(&d, (uint32_t)s * 31 + 7);
        uint32_t ticks = 0;
        int lost = 0;
        while (g.state != SF_ST_OVER && ticks < 3600u * SF_TICK_HZ) {
            sf_input_t in = {0};
            sf_demo_input(&d, &g, &in);
            sf_step(&g, &in);
            for (int k = 0; k < g.n_events; k++)
                lost += g.events[k].type == SF_EV_DOME_LOST;
            ticks++;
        }
        printf("seed %3d: waves cleared %2u, domes lost %2d, score %6lu, %u min %02u s\n", s, (unsigned)g.waves_cleared,
               lost, (unsigned long)g.score, (unsigned)(ticks / SF_TICK_HZ / 60), (unsigned)(ticks / SF_TICK_HZ % 60));
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "run"))
        return cmd_run(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "games"))
        return cmd_games(argc - 2, argv + 2);
    fprintf(stderr,
            "usage: %s run [--seconds N] [--seed S] [--wave W] [--fade F] [--bursts B] [--falling M]"
            " [--shell-speed V]\n"
            "       %s games [--seeds N]\n",
            argv[0], argv[0]);
    return 2;
}
