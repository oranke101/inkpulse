/* PC frontend helpers (targets/pc/pc_io.c): the square-wave beeps and how key/mouse presses reach the game. */
#include <stdio.h>
#include <string.h>

#include "game.h"
#include "pc_io.h"

static int g_fail;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);                                               \
            g_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

/* Zero crossings in one second of pc_square output = 2 × frequency. */
static int crossings(int hz) {
    static int16_t buf[PC_AUDIO_RATE];
    uint32_t phase = 0;
    pc_square(buf, PC_AUDIO_RATE, hz, 2500, &phase);
    int n = 0;
    for (int i = 1; i < PC_AUDIO_RATE; i++) n += (buf[i] > 0) != (buf[i - 1] > 0);
    return n;
}

/* Regression: an integer half period at 22050 Hz played 5000, 4700, 4400 and 4100 Hz all as 5512 Hz. */
static void test_square_pitch(void) {
    static const int hz[] = {5000, 4700, 4400, 4100, 3800, 3500, 3200, 1000};
    for (unsigned i = 0; i < sizeof hz / sizeof hz[0]; i++) {
        int c = crossings(hz[i]);
        CHECK(c >= 2 * hz[i] - 2 && c <= 2 * hz[i] + 2);
    }
    int16_t rest[64];
    uint32_t phase = 0;
    pc_square(rest, 64, 0, 2500, &phase);
    for (int i = 0; i < 64; i++) CHECK(rest[i] == 0); /* hz 0 = silence */
}

static void step_n(game_t *g, pc_press_t *p, int n) {
    for (int i = 0; i < n; i++) {
        game_input_t in = {.target_x = GAME_NO_TARGET};
        pc_press_take(p, g, &in);
        game_step(g, &in);
    }
}

/* A press during a break is dropped, as on the device (regression: it was held and launched the ball, or replaced GAME
 * OVER with a new game, the moment the break ended). */
static void test_press_during_break_is_dropped(void) {
    game_t g;
    pc_press_t p;
    memset(&p, 0, sizeof p);
    game_init(&g, 7);
    step_n(&g, &p, GAME_BREAK_TICKS + 1); /* the opening READY break */
    CHECK(g.state == GAME_ST_READY && game_quiet_ticks_left(&g) == 0);
    pc_press_action(&p, &g);
    step_n(&g, &p, 1);
    CHECK(g.state == GAME_ST_PLAY); /* launched */
    pc_press_pause(&p, &g);
    step_n(&g, &p, 1);
    CHECK(g.state == GAME_ST_PAUSED && game_quiet_ticks_left(&g) > 0);
    pc_press_action(&p, &g); /* during the pause's break */
    step_n(&g, &p, GAME_BREAK_TICKS + 5);
    CHECK(g.state == GAME_ST_PAUSED); /* not resumed by the dropped press */
    pc_press_action(&p, &g);
    step_n(&g, &p, 1);
    CHECK(g.state != GAME_ST_PAUSED); /* a press after the break resumes */
}

int main(void) {
    test_square_pitch();
    test_press_during_break_is_dropped();
    if (g_fail) {
        printf("test_pc_io: %d checks FAILED\n", g_fail);
        return 1;
    }
    printf("test_pc_io: all checks passed\n");
    return 0;
}
