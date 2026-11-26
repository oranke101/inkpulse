/* headless.c — SDL-free tool for tuning INKPULSE against the e-ink model.
 *
 *   inkpulse_headless sweep [--scans R] [--pulses P]
 *       Table of ball darkness for ball size x speed, using a synthetic
 *       bouncing ball (no game rules). Default: 9 and 18 scans/s, 6 pulses.
 *   inkpulse_headless shots [--scans R] [--pulses P]
 *       Shot darkness for shot size x speed over real paddle-to-wall flights,
 *       next to the 12 px ball at 50 px/s reference. Default 18 scans/s, 6 pulses.
 *   inkpulse_headless play [--seconds N] [--scans R] [--pulses P] [--speed PXS]
 *                         [--seed S] [--out DIR] [--every MS]
 *       Let the computer player (demo.h) play the real game through the simulator, print stats and
 *       optionally dump frames: DIR/fb_NNNNN.pbm (target) and
 *       DIR/sim_NNNNN.pgm (simulated panel).
 * --pulses is the drive's pulse budget (eink_sim.h); the game's scan shape is
 * 2 x 6, so 6 is the default everywhere here.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demo.h"
#include "eink_sim.h"
#include "fb.h"
#include "game.h"
#include "pc_io.h"

static eink_sim_t g_sim; /* large; tool-local */

#define DEFAULT_SCANS 18
#define DEFAULT_PULSES 6

static void sim_start(int rate, int pulses) {
    eink_init(&g_sim, rate, 0);
    eink_set_pulses(&g_sim, pulses);
}

static bool write_pgm(const char *path, const eink_sim_t *s) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return false;
    }
    static uint8_t row[FB_W];
    bool ok = fprintf(f, "P5\n%d %d\n255\n", FB_W, FB_H) > 0;
    for (int y = 0; y < FB_H && ok; y++) {
        for (int x = 0; x < FB_W; x++)
            row[x] = (uint8_t)eink_grey(s, x, y);
        ok = fwrite(row, 1, FB_W, f) == FB_W;
    }
    if (fclose(f) != 0 || !ok) {
        perror(path);
        return false;
    }
    return true;
}

/* Synthetic ball: size sz, speed px/s, moving 30 degrees from vertical inside
 * a box, presented at the game tick; sampled right after every scan. */
static void sweep_one(int rate, int pulses, int sz, int speed, int *mean_pct, int *full_pct,
                      int *trail) {
    static uint8_t fb[FB_SIZE];
    const int64_t tick_us = 1000000 / GAME_TICK_HZ;
    /* 30 degrees: sin = 0.5, cos ~ 0.866; velocity in 1/256 px per tick. */
    int32_t vx = speed * GAME_FX / 2 / GAME_TICK_HZ;
    int32_t vy = speed * GAME_FX * 866 / 1000 / GAME_TICK_HZ;
    int32_t x = 100 * GAME_FX, y = 100 * GAME_FX;
    const int x0 = 20, x1 = 380, y0 = 30, y1 = 220;
    sim_start(rate, pulses);
    long sum = 0, full = 0, n = 0, tr = 0;
    uint32_t last_scans = 0;
    for (int64_t t = 0; t < 20 * 1000000LL; t += tick_us) {
        x += vx;
        y += vy;
        if (x < x0 * GAME_FX || x + sz * GAME_FX > x1 * GAME_FX)
            vx = -vx, x += 2 * vx;
        if (y < y0 * GAME_FX || y + sz * GAME_FX > y1 * GAME_FX)
            vy = -vy, y += 2 * vy;
        fb_clear(fb);
        fb_fill_rect(fb, x / GAME_FX, y / GAME_FX, sz, sz, 1);
        eink_present(&g_sim, fb, t);
        eink_advance(&g_sim, t);
        if (g_sim.scans != last_scans && t > 2000000) {
            last_scans = g_sim.scans;
            int bx = x / GAME_FX, by = y / GAME_FX;
            sum += eink_rect_ink_pct(&g_sim, bx, by, sz, sz);
            int f = 0;
            for (int yy = by; yy < by + sz; yy++)
                for (int xx = bx; xx < bx + sz; xx++)
                    f += g_sim.ink[yy][xx] == g_sim.levels;
            full += f * 100 / (sz * sz);
            /* Trail: grey pixels (ink, not residue) outside the ball. */
            int grey = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++)
                    if (g_sim.ink[yy][xx] && !fb_get(fb, xx, yy))
                        grey++;
            tr += grey;
            n++;
        }
    }
    *mean_pct = n ? (int)(sum / n) : 0;
    *full_pct = n ? (int)(full / n) : 0;
    *trail = n ? (int)(tr / n) : 0;
}

/* Parse "--scans R --pulses P" style options shared by sweep and shots. */
static int parse_rate_opts(int argc, char **argv, int *rate, int *pulses) {
    for (int i = 0; i < argc; i += 2) {
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) {
            fprintf(stderr, "missing value for %s\n", argv[i]);
            return 2;
        }
        if (!strcmp(argv[i], "--scans"))
            *rate = atoi(v);
        else if (!strcmp(argv[i], "--pulses"))
            *pulses = atoi(v);
        else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
        if (atoi(v) < 1) {
            fprintf(stderr, "%s must be at least 1\n", argv[i]);
            return 2;
        }
    }
    return 0;
}

static int cmd_sweep(int argc, char **argv) {
    int rates[2] = {9, DEFAULT_SCANS}, n_rates = 2, rate = 0, pulses = DEFAULT_PULSES;
    if (parse_rate_opts(argc, argv, &rate, &pulses))
        return 2;
    if (rate > 0) {
        rates[0] = rate;
        n_rates = 1;
    }
    static const int sizes[] = {8, 10, 12};
    static const int speeds[] = {25, 40, 50, 60, 75, 90, 120};
    printf("Ball darkness right after each scan (synthetic ball, 30 deg from vertical), %d pulses.\n",
           pulses);
    printf("mean = mean ink of ball pixels (100 = black); full = %% of ball pixels fully black;\n");
    printf("trail = grey pixels left behind the ball.\n\n");
    for (int r = 0; r < n_rates; r++) {
        printf("== %d scans/s ==\n", rates[r]);
        printf("%6s %8s", "px/s", "px/scan");
        for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; s++)
            printf("   %2dpx mean/full/trail", sizes[s]);
        printf("\n");
        for (size_t v = 0; v < sizeof speeds / sizeof speeds[0]; v++) {
            printf("%6d %8.1f", speeds[v], (double)speeds[v] / rates[r]);
            for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
                int m, f, t;
                sweep_one(rates[r], pulses, sizes[s], speeds[v], &m, &f, &t);
                printf("   %13d/%3d/%4d", m, f, t);
            }
            printf("\n");
        }
        printf("\n");
    }
    return 0;
}

/* Synthetic shot: a w x h filled bar fired from the paddle top straight up to
 * the top wall at `speed` px/s, moved at the game tick and presented every
 * tick. Ink of the shot's pixels is sampled right after every scan for the
 * whole flight (launch included: a shot's start is its faintest part). 24
 * flights at different scan phases and columns, on a white field. */
static void shot_one(int rate, int pulses, int w, int h, int speed, int *mean_pct, int *full_pct,
                     int *first_pct) {
    static uint8_t fb[FB_SIZE];
    const int64_t tick_us = 1000000 / GAME_TICK_HZ;
    const int32_t vy = speed * GAME_FX / GAME_TICK_HZ;
    long sum = 0, full = 0, n = 0, first = 0, nfirst = 0;
    sim_start(rate, pulses);
    fb_clear(fb);
    eink_snap(&g_sim, fb, 0);
    int64_t t = 0;
    for (int f = 0; f < 24; f++) {
        int x = 12 + f * 15;
        /* Vary the launch phase against the scan clock. */
        t += g_sim.scan_period_us * (f % 6) / 6 + 400000;
        eink_advance(&g_sim, t); /* the gap runs on the blank field */
        int32_t y = (GAME_PADDLE_Y - h) * GAME_FX;
        uint32_t last_scans = g_sim.scans;
        bool got_first = false;
        while (y >= GAME_PF_TOP * GAME_FX) {
            fb_clear(fb);
            fb_fill_rect(fb, x, y / GAME_FX, w, h, 1);
            eink_present(&g_sim, fb, t);
            eink_advance(&g_sim, t);
            if (g_sim.scans != last_scans) {
                last_scans = g_sim.scans;
                int sx = x, sy = y / GAME_FX;
                int m = eink_rect_ink_pct(&g_sim, sx, sy, w, h);
                sum += m;
                int fl = 0;
                for (int yy = sy; yy < sy + h; yy++)
                    for (int xx = sx; xx < sx + w; xx++)
                        fl += g_sim.ink[yy][xx] == g_sim.levels;
                full += fl * 100 / (w * h);
                n++;
                if (!got_first) {
                    first += m;
                    nfirst++;
                    got_first = true;
                }
            }
            t += tick_us;
            y -= vy;
        }
        fb_clear(fb); /* shot gone */
        eink_present(&g_sim, fb, t);
    }
    *mean_pct = n ? (int)(sum / n) : 0;
    *full_pct = n ? (int)(full / n) : 0;
    *first_pct = nfirst ? (int)(first / nfirst) : 0;
}

static int cmd_shots(int argc, char **argv) {
    int rate = DEFAULT_SCANS, pulses = DEFAULT_PULSES;
    if (parse_rate_opts(argc, argv, &rate, &pulses))
        return 2;
    /* Candidates along (and around) the ball's dwell time: 12 px / 50 px/s. */
    static const int cand[][3] = {
        {4, 8, 40},   {4, 10, 40},  {4, 10, 50},  {4, 12, 60},  {4, 14, 70},  {5, 12, 60},
        {4, 12, 50},  {4, 16, 60},  {4, 16, 70},  {4, 20, 80},  {4, 20, 100}, {4, 24, 100},
        {4, 24, 120}, {4, 30, 120}, {4, 30, 150}, {4, 36, 150}, {6, 16, 70},  {6, 20, 80},
        {6, 24, 100}, {GAME_SHOT_W, GAME_SHOT_H, GAME_SHOT_SPEED}};
    int bm, bf, bt;
    sweep_one(rate, pulses, GAME_BALL_SIZE, 50, &bm, &bf, &bt);
    printf("Shot darkness at %d scans/s, %d pulses (mean ink of shot pixels right after each scan,\n"
           "whole paddle-to-wall flights; full = %% of pixels fully black; first = first scan).\n",
           rate, pulses);
    printf("Reference: %d px ball at 50 px/s (%.1f px/scan): mean %d%%, full %d%%\n\n",
           GAME_BALL_SIZE, 50.0 / rate, bm, bf);
    printf("%5s %5s %6s %8s %7s %6s %6s %6s\n", "w", "h", "px/s", "px/scan", "dwell", "mean",
           "full", "first");
    for (size_t i = 0; i < sizeof cand / sizeof cand[0]; i++) {
        int m, f, fi;
        shot_one(rate, pulses, cand[i][0], cand[i][1], cand[i][2], &m, &f, &fi);
        printf("%5d %5d %6d %8.1f %5dms %5d%% %5d%% %5d%%%s\n", cand[i][0], cand[i][1], cand[i][2],
               (double)cand[i][2] / rate, cand[i][1] * 1000 / cand[i][2], m, f, fi,
               i + 1 == sizeof cand / sizeof cand[0] ? "  <- game (GAME_SHOT_*)" : "");
    }
    return 0;
}

static int cmd_play(int argc, char **argv) {
    int seconds = 60, rate = DEFAULT_SCANS, pulses = DEFAULT_PULSES, speed = 0, every_ms = 0;
    uint32_t seed = 1;
    const char *out = NULL;
    for (int i = 0; i < argc; i += 2) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) {
            fprintf(stderr, "missing value for %s\n", a);
            return 2;
        }
        if (!strcmp(a, "--seconds"))
            seconds = atoi(v);
        else if (!strcmp(a, "--scans"))
            rate = atoi(v);
        else if (!strcmp(a, "--pulses"))
            pulses = atoi(v);
        else if (!strcmp(a, "--speed"))
            speed = atoi(v);
        else if (!strcmp(a, "--seed"))
            seed = (uint32_t)strtoul(v, NULL, 0);
        else if (!strcmp(a, "--out"))
            out = v;
        else if (!strcmp(a, "--every"))
            every_ms = atoi(v);
        else {
            fprintf(stderr, "unknown option %s\n", a);
            return 2;
        }
    }
    if (rate < 1 || pulses < 1 || seconds < 1) {
        fprintf(stderr, "play: --scans, --pulses and --seconds must be at least 1\n");
        return 2;
    }
    if (out && every_ms <= 0) {
        fprintf(stderr, "play: --out needs --every MS (milliseconds between dumps)\n");
        return 2;
    }
    static game_t g;
    static uint8_t fb[FB_SIZE];
    const int64_t tick_us = 1000000 / GAME_TICK_HZ;
    static game_demo_t demo;
    game_init(&g, seed);
    game_demo_init(&demo, seed);
    game_render(&g, fb);
    sim_start(rate, pulses);
    eink_snap(&g_sim, fb, 0);
    long ink_sum = 0, ink_n = 0, stale_sum = 0, stale_n = 0, presents = 0;
    long ev_count[GAME_EV_COUNT] = {0};
    uint32_t last_scans = 0;
    int frame = 0;
    int64_t next_dump = 0;
    for (int64_t t = 0; t < seconds * 1000000LL; t += tick_us) {
        game_input_t in;
        game_demo_input(&demo, &g, &in);
        if (speed && g.state == GAME_ST_READY)
            game_set_ball_speed(&g, speed);
        game_step(&g, &in);
        for (int i = 0; i < g.n_events; i++)
            ev_count[g.events[i].type]++;
        game_render(&g, fb);
        if (memcmp(fb, g_sim.target, FB_SIZE) != 0)
            presents++;
        eink_present(&g_sim, fb, t);
        eink_advance(&g_sim, t);
        if (g_sim.scans != last_scans) {
            last_scans = g_sim.scans;
            if (g.state == GAME_ST_PLAY)
                for (int i = 0; i < GAME_BALL_MAX; i++)
                    if (g.balls[i].active) {
                        ink_sum += eink_rect_ink_pct(&g_sim, g.balls[i].x / GAME_FX,
                                                     g.balls[i].y / GAME_FX, GAME_BALL_SIZE,
                                                     GAME_BALL_SIZE);
                        ink_n++;
                    }
            stale_sum += eink_count_stale_white(&g_sim);
            stale_n++;
        }
        if (out && every_ms > 0 && t >= next_dump) {
            char path[512];
            snprintf(path, sizeof path, "%s/fb_%05d.pbm", out, frame);
            bool ok = pc_write_pbm(path, fb);
            snprintf(path, sizeof path, "%s/sim_%05d.pgm", out, frame);
            if (!ok || !write_pgm(path, &g_sim))
                return 1; /* e.g. the --out directory does not exist */
            frame++;
            next_dump = t + every_ms * 1000LL;
        }
    }
    int32_t sp = g.ball_speed * GAME_TICK_HZ / GAME_FX;
    printf("played %d s at %d scans/s, %d pulses: level %d score %u lives %d\n", seconds, rate,
           pulses, g.level, (unsigned)g.score, g.lives);
    printf("ball %d px, %d px/s = %.2f px/scan\n", GAME_BALL_SIZE, (int)sp, (double)sp / rate);
    printf("scans %u, washes %u, presents %ld\n", (unsigned)g_sim.scans, (unsigned)g_sim.washes,
           presents);
    printf("ball mean ink while playing: %ld%%\n", ink_n ? ink_sum / ink_n : 0);
    printf("stale white pixels (trail + residue), mean per scan: %ld\n",
           stale_n ? stale_sum / stale_n : 0);
    printf("events:");
    for (int i = 0; i < GAME_EV_COUNT; i++)
        printf(" %s=%ld", game_event_name(i), ev_count[i]);
    printf("\n");
    if (out)
        printf("wrote %d frame pairs to %s\n", frame, out);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "sweep"))
        return cmd_sweep(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "shots"))
        return cmd_shots(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "play"))
        return cmd_play(argc - 2, argv + 2);
    fprintf(stderr, "usage: %s sweep [--scans R] [--pulses P] | shots [--scans R] [--pulses P] | "
                    "play [--seconds N] [--scans R] [--pulses P] [--speed PXS] [--seed S] "
                    "[--out DIR --every MS]\n",
            argv[0]);
    return 2;
}
