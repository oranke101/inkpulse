/* sf_main.c — SDL3 frontend for STARFALL (window, sound, simulator and the shared keys: pc_sdl.h).
 *
 * Window: the 400x240 framebuffer scaled 3x, drawn through the e-ink simulator (on by default; E toggles it).
 * Controls: click = tap (fire; start / resume / restart when stopped), Space = start / resume, P = pause, D = demo on/off,
 *           E = simulator on/off, 1 / 2 = 9 / 18 scans/s, M = mute, Esc = quit.
 * Like the device, the panel gets a clean full refresh (here: the simulator snaps clean) when a natural stop begins.
 * Options:  --raw (simulator off), --scans N, --pulses P (default 6 = the game's 2 × 6 shape), --demo, --wave N,
 *           --seed S, -v (log events), --frames N (quit after N frames; for smoke tests).
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pc_sdl.h"
#include "sf_demo.h"
#include "sf_sfx.h"
#include "starfall.h"

static pc_sdl_t s_pc;
static sf_game_t s_game;
static sf_demo_t s_bot;

static void update_title(pc_sdl_t *a, bool demo) {
    char t[200];
    const sf_game_t *g = &s_game;
    snprintf(t, sizeof t, "STARFALL%s  |  %s  |  wave %u  falling %d  rings %d  shells up %d", demo ? " (demo)" : "",
             a->sim_on ? "e-ink sim" : "sim off (E)", (unsigned)g->wave, sf_falling(g), sf_live_bursts(g),
             sf_live_shells(g));
    SDL_SetWindowTitle(a->win, t);
}

int main(int argc, char **argv) {
    pc_sdl_t *a = &s_pc;
    uint32_t seed = 0;
    int wave = 1;
    bool demo = false;
    pc_sdl_defaults(a, true);
    for (int i = 1; i < argc; i++) {
        if (pc_sdl_option(a, argc, argv, &i))
            continue;
        if (!strcmp(argv[i], "--demo"))
            demo = true;
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc)
            seed = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--wave") && i + 1 < argc)
            wave = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: %s [--raw] [--scans N] [--pulses P] [--demo] [--wave N] [--seed S] [-v] [--frames N]\n",
                    argv[0]);
            return 2;
        }
    }
    if (!pc_sdl_open(a, "STARFALL"))
        return 1;
    if (!seed)
        seed = (uint32_t)a->t0 | 1u;
    sf_tuning_t tune = sf_default_tuning();
    tune.auto_start = demo;
    sf_start_at(&s_game, seed, wave, &tune);
    sf_demo_init(&s_bot, seed ^ 0xA5A5u);
    sf_render(&s_game, a->fb);
    pc_sdl_start(a);

    const uint64_t tick_ns = 1000000000ull / SF_TICK_HZ;
    bool running = true, quit = false, title_due;
    sf_input_t press = {0};
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                quit = true;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                float lx = ev.button.x, ly = ev.button.y;
                SDL_RenderCoordinatesFromWindow(a->ren, ev.button.x, ev.button.y, &lx, &ly);
                press.tap = true;
                press.x = (int16_t)lx;
                press.y = (int16_t)ly;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && !pc_sdl_key(a, ev.key.key, &quit)) {
                switch (ev.key.key) {
                case SDLK_SPACE: press.start = true; break;
                case SDLK_P: press.pause = true; break;
                case SDLK_D:
                    demo = !demo;
                    s_game.tune.auto_start = demo;
                    break;
                default: break;
                }
            }
        }
        for (int n = pc_sdl_due(a, tick_ns); n > 0; n--) {
            sf_input_t in = press;
            press = (sf_input_t){0};
            if (demo)
                sf_demo_input(&s_bot, &s_game, &in);
            sf_step(&s_game, &in);
            for (int i = 0; i < s_game.n_events; i++) {
                const sf_event_t *e = &s_game.events[i];
                if (a->verbose)
                    SDL_Log("tick %u event %s %d", (unsigned)s_game.tick, sf_event_name(e->type), e->arg);
                game_sfx_t fx;
                if (sf_sfx(&s_game, e, &fx))
                    pc_sdl_play(a, &fx);
            }
            if (a->sim_on)
                sf_render(&s_game, a->fb);
            pc_sdl_tick(a, tick_ns, sf_wants_quiet(&s_game));
        }
        if (!a->sim_on)
            sf_render(&s_game, a->fb);
        running = pc_sdl_frame_end(a, &title_due) && !quit;
        if (title_due)
            update_title(a, demo);
    }
    pc_sdl_close(a);
    return 0;
}
