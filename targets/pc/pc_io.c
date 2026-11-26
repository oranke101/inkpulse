/* pc_io.c — see pc_io.h. */
#include "pc_io.h"

#include <stdio.h>

#include "fb.h"

void pc_square(int16_t *buf, int n, int hz, int16_t amp, uint32_t *phase) {
    /* 32-bit phase accumulator: the top bit is the square wave; one sample advances hz/rate of a period. */
    const uint32_t step = hz > 0 ? (uint32_t)(((uint64_t)hz << 32) / PC_AUDIO_RATE) : 0;
    for (int i = 0; i < n; i++) {
        buf[i] = step ? ((*phase & 0x80000000u) ? amp : (int16_t)-amp) : 0;
        *phase += step;
    }
}

/* During a break the game ignores input; a press then is dropped, as on the device, instead of being held and acted on
 * the moment the break ends (a launch the player did not mean, or a new game over the GAME OVER screen). */
static bool in_break(const game_t *g) { return game_quiet_ticks_left(g) > 0; }

void pc_press_action(pc_press_t *p, const game_t *g) {
    if (in_break(g))
        return;
    if (game_shooter_active(g) && g->state == GAME_ST_PLAY)
        p->fire = true;
    else
        p->launch = true;
}

void pc_press_pause(pc_press_t *p, const game_t *g) {
    if (!in_break(g))
        p->pause = true;
}

void pc_press_take(pc_press_t *p, const game_t *g, game_input_t *in) {
    (void)g;
    in->launch = p->launch;
    in->pause = p->pause;
    in->fire = p->fire;
    p->launch = p->pause = p->fire = false; /* edges count once */
}

bool pc_write_pbm(const char *path, const uint8_t *fb) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return false;
    }
    fprintf(f, "P4\n%d %d\n", FB_W, FB_H);
    const bool ok = fwrite(fb, 1, FB_SIZE, f) == FB_SIZE;
    if (fclose(f) != 0 || !ok) {
        perror(path);
        return false;
    }
    return true;
}
