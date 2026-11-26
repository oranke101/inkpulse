/* iw_main.c — SDL3 frontend for INKWELL (window, sound, simulator and the shared keys: pc_sdl.h).
 *
 * Window: the 400x240 framebuffer scaled 3x, drawn through the e-ink simulator (on by default; E toggles it).
 * Tilt: the mouse's offset from the window centre (a third of the window's half-width = full tilt), or the arrow keys
 *       (full tilt while held; they win over the mouse). Click or Space = tap (start, resume, restart), P = pause,
 *       E = simulator on/off, 1 / 2 = 9 / 18 scans/s, M = mute, Esc = quit.
 * Like the device, the panel gets a clean full refresh (here: the simulator snaps clean) when a natural stop begins.
 * Options:  --raw (simulator off), --scans N, --pulses P (default 6), --stage N, -v (log events), --frames N (quit
 *           after N frames; for smoke tests).
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "inkwell.h"
#include "iw_sfx.h"
#include "pc_sdl.h"
#include "util.h"

static pc_sdl_t s_pc;
static iw_game_t s_game;

/* Tilt from the mouse's offset from the window centre (none while the pointer is outside the window), or the arrow
 * keys, which win. */
static void read_tilt(const pc_sdl_t *a, int *tx, int *ty) {
    *tx = *ty = 0;
    if (SDL_GetMouseFocus() == a->win) {
        float mx = 0, my = 0;
        int ww = 1, wh = 1;
        SDL_GetMouseState(&mx, &my);
        SDL_GetWindowSize(a->win, &ww, &wh);
        *tx = clamp1000((int)((mx - ww / 2.f) * 3000.f / (float)ww));
        *ty = clamp1000((int)((my - wh / 2.f) * 3000.f / (float)wh));
    }
    const bool *keys = SDL_GetKeyboardState(NULL);
    if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_RIGHT]) *tx = keys[SDL_SCANCODE_RIGHT] ? 1000 : -1000;
    if (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_DOWN]) *ty = keys[SDL_SCANCODE_DOWN] ? 1000 : -1000;
}

int main(int argc, char **argv) {
    pc_sdl_t *a = &s_pc;
    int stage = 1;
    pc_sdl_defaults(a, true);
    for (int i = 1; i < argc; i++) {
        if (pc_sdl_option(a, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--stage") && i + 1 < argc) stage = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: %s [--raw] [--scans N] [--pulses P] [--stage N] [-v] [--frames N]\n", argv[0]);
            return 2;
        }
    }
    if (!pc_sdl_open(a, "INKWELL")) return 1;
    iw_start_at(&s_game, stage);
    iw_render(&s_game, a->fb);
    pc_sdl_start(a);

    const uint64_t tick_ns = 1000000000ull / IW_TICK_HZ;
    bool running = true, quit = false, title_due;
    iw_input_t press = {0};
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) quit = true;
            else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) press.tap = true;
            else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && !pc_sdl_key(a, ev.key.key, &quit)) {
                if (ev.key.key == SDLK_SPACE) press.tap = true;
                else if (ev.key.key == SDLK_P) press.pause = true;
            }
        }
        int tx, ty;
        read_tilt(a, &tx, &ty);
        for (int n = pc_sdl_due(a, tick_ns); n > 0; n--) {
            iw_input_t in = press;
            press = (iw_input_t){0};
            in.tx = (int16_t)tx;
            in.ty = (int16_t)ty;
            iw_step(&s_game, &in);
            for (int i = 0; i < s_game.n_events; i++) {
                const iw_event_t *e = &s_game.events[i];
                if (a->verbose) SDL_Log("tick %u event %s %d", (unsigned)s_game.tick, iw_event_name(e->type), e->arg);
                game_sfx_t fx;
                if (iw_sfx(e, &fx)) pc_sdl_play(a, &fx);
            }
            if (a->sim_on) iw_render(&s_game, a->fb);
            pc_sdl_tick(a, tick_ns, iw_wants_quiet(&s_game));
        }
        if (!a->sim_on) iw_render(&s_game, a->fb);
        running = pc_sdl_frame_end(a, &title_due) && !quit;
        if (title_due) {
            char t[160];
            snprintf(t, sizeof t, "INKWELL  |  %s  |  tilt %+5d %+5d  |  stage %u lap %u", a->sim_on ? "e-ink sim" : "sim off (E)",
                     tx, ty, (unsigned)s_game.stage, (unsigned)s_game.lap);
            SDL_SetWindowTitle(a->win, t);
        }
    }
    pc_sdl_close(a);
    return 0;
}
