/* test_game_util.h — shared CHECK macros and helpers for the test_game_*.c executables. */
#ifndef TEST_GAME_UTIL_H
#define TEST_GAME_UTIL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bg.h"
#include "fb.h"
#include "demo.h"
#include "game.h"

extern int g_failures;
extern unsigned long long g_checks;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        g_checks++;                                                                    \
        if (!(cond)) {                                                                 \
            g_failures++;                                                              \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);   \
            return;                                                                    \
        }                                                                              \
    } while (0)

#define CHECKF(cond, ...)                                                              \
    do {                                                                               \
        g_checks++;                                                                    \
        if (!(cond)) {                                                                 \
            g_failures++;                                                              \
            fprintf(stderr, "%s:%d: CHECK failed: %s: ", __FILE__, __LINE__, #cond);   \
            fprintf(stderr, __VA_ARGS__);                                              \
            fputc('\n', stderr);                                                       \
            return;                                                                    \
        }                                                                              \
    } while (0)

#define SIZE_TICKS_T ((uint32_t)GAME_SIZE_MS * GAME_TICK_HZ / 1000)
#define SHOOT_TICKS_T ((uint32_t)GAME_SHOOT_MS * GAME_TICK_HZ / 1000)

uint32_t xs(uint32_t *s);
game_input_t no_input(void);
game_input_t random_input(uint32_t *s);
int follow_x(const game_t *g);
int all_up(const game_t *g);
game_input_t auto_input(const game_t *g, uint32_t *s);
void skip_break(game_t *g);
int count_live(const game_t *g);
int brick_overlaps_in(int r, int c, int32_t bx, int32_t by, int32_t inset);
int brick_overlaps(int r, int c, int32_t bx, int32_t by);
int brick_overlaps_box(int r, int c, int32_t x, int32_t y, int32_t w, int32_t h);
int has_event(const game_t *g, int type, int arg);
int count_event(const game_t *g, int type);
int n_items(const game_t *g);
int n_shots(const game_t *g);
void keep_safe(game_t *g);
void start_play(game_t *g, uint32_t seed);
void catch_item(game_t *g, int type);
int32_t paddle_centre2(const game_t *g);
int32_t col_x(int c);
game_input_t pin_under(game_t *g, int c);
int fully_reset(const game_t *g);
void only_bricks(game_t *g, const int (*rc)[3], int n);

/* Runs the summary and returns the process exit code. */
int test_summary(const char *name);

#endif
