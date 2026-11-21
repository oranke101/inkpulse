/* tools/stage_sheet.c — contact sheet of stages for design review: renders stages first..last (ball on the paddle, no
 * message box) into one 24-bit BMP, `cols` per row, each with its number in the HUD.
 * Built with the PC build (build/tools/stage_sheet).
 * Use:   build/tools/stage_sheet out.bmp 1 10 2   (then e.g. `sips -s format png out.bmp --out out.png`)
 * With a 5th argument N the demo player plays each stage for N seconds first (bricks knocked out, balls in flight). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demo.h"
#include "game.h"

static void put32(FILE *f, uint32_t v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); fputc((v >> 16) & 255, f); fputc(v >> 24, f); }

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s out.bmp first last [cols [play_seconds]]\n", argv[0]);
        return 2;
    }
    int first = atoi(argv[2]), last = atoi(argv[3]), cols = argc > 4 ? atoi(argv[4]) : 2, play = argc > 5 ? atoi(argv[5]) : 0;
    if (first < 1 || last > game_level_count() || last < first || cols < 1) {
        fprintf(stderr, "stages are 1..%d\n", game_level_count());
        return 2;
    }
    const int n = last - first + 1, rows = (n + cols - 1) / cols, pad = 8;
    const int W = cols * (FB_W + pad) + pad, H = rows * (FB_H + pad) + pad;
    uint8_t *img = malloc((size_t)W * H);
    if (!img) return 1;
    memset(img, 150, (size_t)W * H);
    for (int i = 0; i < n; i++) {
        static uint8_t fb[FB_SIZE];
        game_t g;
        game_demo_t d;
        game_start_at(&g, 7, first + i);
        game_demo_init(&d, 7);
        for (int t = 0; t < (play ? play * GAME_TICK_HZ + GAME_BREAK_TICKS : 0); t++) {
            game_input_t in;
            game_demo_input(&d, &g, &in);
            game_step(&g, &in);
            if (g.level != first + i) break; /* cleared: stop on the next stage's first frame */
        }
        if (g.level == first + i) g.msg[0] = '\0';
        game_render(&g, fb);
        int ox = pad + (i % cols) * (FB_W + pad), oy = pad + (i / cols) * (FB_H + pad);
        for (int y = 0; y < FB_H; y++)
            for (int x = 0; x < FB_W; x++) img[(size_t)(oy + y) * W + ox + x] = fb_get(fb, x, y) ? 30 : 235;
    }
    FILE *f = fopen(argv[1], "wb");
    if (!f) return 1;
    const uint32_t stride = (uint32_t)((W * 3 + 3) & ~3), size = 54 + stride * (uint32_t)H;
    fputc('B', f); fputc('M', f); put32(f, size); put32(f, 0); put32(f, 54);
    put32(f, 40); put32(f, (uint32_t)W); put32(f, (uint32_t)H); fputc(1, f); fputc(0, f); fputc(24, f); fputc(0, f);
    put32(f, 0); put32(f, stride * (uint32_t)H); put32(f, 2835); put32(f, 2835); put32(f, 0); put32(f, 0);
    for (int y = H - 1; y >= 0; y--) {
        for (int x = 0; x < W; x++) { uint8_t v = img[(size_t)y * W + x]; fputc(v, f); fputc(v, f); fputc(v, f); }
        for (uint32_t p = (uint32_t)W * 3; p < stride; p++) fputc(0, f);
    }
    fclose(f);
    free(img);
    printf("%s: stages %d..%d, %d x %d\n", argv[1], first, last, W, H);
    return 0;
}
