/* main.c — SDL3 frontend for INKPULSE (window, sound, simulator and the shared keys: pc_sdl.h).
 *
 * Window: the 400x240 framebuffer scaled 3x, plain or through the e-ink simulator (off by default; E toggles it).
 * Controls: mouse x = touch drag, Left/Right = move, Space or click = launch (when ready) or fire (while the shooter is
 *           active), P = pause, E = simulator on/off, 1 / 2 = 9 / 18 scans/s, M = mute, Esc = quit.
 * Like the device, the panel gets a clean full refresh (here: the simulator snaps clean) when a natural stop begins.
 * Options:  --sim (start with the simulator on), --scans N, --pulses P (default 6 = the game's 2 x 6 scan shape),
 *           -v (log events), --frames N (quit after N frames; for smoke tests), --seed S, --stage N (start at stage N).
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "pc_io.h"
#include "pc_sdl.h"
#include "sfx.h"

static pc_sdl_t s_pc;
static game_t s_game;

static void update_title(pc_sdl_t *a) {
    char t[200];
    int32_t sp = s_game.ball_speed * GAME_TICK_HZ / GAME_FX;
    int whole = (int)(sp * 10 / a->scans_per_s);
    if (a->sim_on)
        snprintf(t, sizeof t,
                 "INKPULSE  |  e-ink sim ON  %d scans/s x %d pulses  |  ball %d px, %d px/s = %d.%d px/scan%s%s",
                 a->scans_per_s, a->sim.levels, GAME_BALL_SIZE, (int)sp, whole / 10, whole % 10,
                 eink_washing(&a->sim) ? "  |  WASH" : "", game_wants_quiet(&s_game) ? "  |  quiet" : "");
    else
        snprintf(t, sizeof t, "INKPULSE  |  sim off (E)  |  ball %d px, %d px/s = %d.%d px/scan at %d scans/s",
                 GAME_BALL_SIZE, (int)sp, whole / 10, whole % 10, a->scans_per_s);
    SDL_SetWindowTitle(a->win, t);
}

int main(int argc, char **argv) {
    pc_sdl_t *a = &s_pc;
    uint32_t seed = 0;
    int stage = 1;
    pc_sdl_defaults(a, false);
    for (int i = 1; i < argc; i++) {
        if (pc_sdl_option(a, argc, argv, &i))
            continue;
        if (!strcmp(argv[i], "--seed") && i + 1 < argc)
            seed = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc)
            stage = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: %s [--sim] [--scans N] [--pulses P] [-v] [--frames N] [--seed S] [--stage N]\n",
                    argv[0]);
            return 2;
        }
    }
    if (!pc_sdl_open(a, "INKPULSE"))
        return 1;
    if (!seed)
        seed = (uint32_t)a->t0 | 1u;
    game_tuning_t tune = game_default_tuning();
    tune.auto_break_s = 0; /* no silent 2 s freezes while playing on the PC */
    game_start_tuned(&s_game, seed, stage, &tune);
    game_render(&s_game, a->fb);
    pc_sdl_start(a);

    const uint64_t tick_ns = 1000000000ull / GAME_TICK_HZ;
    bool use_mouse = false, running = true, quit = false, title_due;
    pc_press_t press = {0};
    float mouse_x = FB_W / 2.0f;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                quit = true;
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                float lx = ev.motion.x, ly = ev.motion.y;
                SDL_RenderCoordinatesFromWindow(a->ren, ev.motion.x, ev.motion.y, &lx, &ly);
                mouse_x = lx;
                use_mouse = true;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                pc_press_action(&press, &s_game); /* same as Space */
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && !pc_sdl_key(a, ev.key.key, &quit)) {
                switch (ev.key.key) {
                case SDLK_SPACE: pc_press_action(&press, &s_game); break;
                case SDLK_P: pc_press_pause(&press, &s_game); break;
                case SDLK_LEFT:
                case SDLK_RIGHT: use_mouse = false; break;
                default: break;
                }
            }
        }
        const bool *keys = SDL_GetKeyboardState(NULL);
        for (int n = pc_sdl_due(a, tick_ns); n > 0; n--) {
            game_input_t in = {.target_x = GAME_NO_TARGET};
            if (use_mouse)
                in.target_x = (int16_t)(mouse_x < 0 ? 0 : mouse_x > FB_W ? FB_W : mouse_x);
            in.left = keys[SDL_SCANCODE_LEFT];
            in.right = keys[SDL_SCANCODE_RIGHT];
            pc_press_take(&press, &s_game, &in); /* presses go to the first tick only */
            game_step(&s_game, &in);
            for (int i = 0; i < s_game.n_events; i++) {
                const game_event_t *e = &s_game.events[i];
                if (a->verbose)
                    SDL_Log("tick %u event %s %d", (unsigned)s_game.tick, game_event_name(e->type), e->arg);
                game_sfx_t fx;
                if (game_sfx(&s_game, e, &fx))
                    pc_sdl_play(a, &fx);
            }
            if (a->sim_on)
                game_render(&s_game, a->fb);
            pc_sdl_tick(a, tick_ns, game_wants_quiet(&s_game));
        }
        if (!a->sim_on)
            game_render(&s_game, a->fb);
        running = pc_sdl_frame_end(a, &title_due) && !quit;
        if (title_due)
            update_title(a);
    }
    pc_sdl_close(a);
    return 0;
}
