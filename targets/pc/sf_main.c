/* sf_main.c — SDL3 frontend for STARFALL.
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

#include "eink_sim.h"
#include "fb.h"
#include "pc_io.h"
#include "sf_demo.h"
#include "sf_sfx.h"
#include "starfall.h"

#define SCALE 3
#define AUDIO_RATE PC_AUDIO_RATE

typedef struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    SDL_AudioStream *audio;
    bool muted, verbose, sim_on, demo;
    uint32_t phase;
    sf_game_t game;
    sf_demo_t bot;
    uint8_t fb[FB_SIZE];
    eink_sim_t sim;
    int scans_per_s, pulses;
    uint32_t pixels[FB_W * FB_H];
} app_t;

static void beep(app_t *a, int hz, int ms) {
    if (!a->audio || a->muted)
        return;
    int n = AUDIO_RATE * ms / 1000;
    int16_t buf[AUDIO_RATE / 2];
    if (n > (int)(sizeof buf / sizeof buf[0]))
        n = (int)(sizeof buf / sizeof buf[0]);
    pc_square(buf, n, hz, 2500, &a->phase);
    SDL_PutAudioStreamData(a->audio, buf, n * (int)sizeof buf[0]);
}

static void play_event(app_t *a, const sf_event_t *e) {
    if (a->verbose)
        SDL_Log("tick %u event %s %d", (unsigned)a->game.tick, sf_event_name(e->type), e->arg);
    game_sfx_t fx;
    if (!sf_sfx(&a->game, e, &fx))
        return;
    if (!fx.jingle && a->audio && SDL_GetAudioStreamQueued(a->audio) > AUDIO_RATE * (int)sizeof(int16_t) * 2 / 10)
        return;
    for (int i = 0; i < fx.n; i++)
        beep(a, fx.notes[i].hz, fx.notes[i].ms);
}

static void blit(app_t *a) {
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            uint32_t g = a->sim_on ? eink_grey(&a->sim, x, y) : (fb_get(a->fb, x, y) ? 16u : 255u);
            uint32_t r = g, gg = g * 250 / 255, b = g * 236 / 255;
            a->pixels[y * FB_W + x] = 0xFF000000u | (r << 16) | (gg << 8) | b;
        }
    SDL_UpdateTexture(a->tex, NULL, a->pixels, FB_W * 4);
    SDL_RenderClear(a->ren);
    SDL_RenderTexture(a->ren, a->tex, NULL, NULL);
    SDL_RenderPresent(a->ren);
}

static void update_title(app_t *a) {
    char t[200];
    const sf_game_t *g = &a->game;
    snprintf(t, sizeof t, "STARFALL%s  |  %s  |  wave %u  falling %d  rings %d  shells up %d", a->demo ? " (demo)" : "",
             a->sim_on ? "e-ink sim" : "sim off (E)", (unsigned)g->wave, sf_falling(g), sf_live_bursts(g),
             sf_live_shells(g));
    SDL_SetWindowTitle(a->win, t);
}

int main(int argc, char **argv) {
    static app_t app;
    app_t *a = &app;
    long max_frames = -1;
    uint32_t seed = 0;
    int wave = 1;
    a->scans_per_s = 18;
    a->pulses = 6;
    a->sim_on = true;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--raw"))
            a->sim_on = false;
        else if (!strcmp(argv[i], "-v"))
            a->verbose = true;
        else if (!strcmp(argv[i], "--demo"))
            a->demo = true;
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            max_frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--scans") && i + 1 < argc) {
            a->scans_per_s = atoi(argv[++i]);
            if (a->scans_per_s < 1)
                a->scans_per_s = 1;
        } else if (!strcmp(argv[i], "--pulses") && i + 1 < argc)
            a->pulses = atoi(argv[++i]);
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
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (!SDL_CreateWindowAndRenderer("STARFALL", FB_W * SCALE, FB_H * SCALE, 0, &a->win, &a->ren)) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(a->ren, 1);
    SDL_SetRenderLogicalPresentation(a->ren, FB_W, FB_H, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
    a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, FB_W, FB_H);
    if (!a->tex) {
        fprintf(stderr, "texture: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetTextureScaleMode(a->tex, SDL_SCALEMODE_NEAREST);
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, AUDIO_RATE};
        a->audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (a->audio)
            SDL_ResumeAudioStreamDevice(a->audio);
    }
    if (!a->audio)
        SDL_Log("audio unavailable (%s); continuing without sound", SDL_GetError());

    uint64_t t0 = SDL_GetTicksNS();
    if (!seed)
        seed = (uint32_t)t0 | 1u;
    sf_tuning_t tune = sf_default_tuning();
    tune.auto_start = a->demo;
    sf_start_at(&a->game, seed, wave, &tune);
    sf_demo_init(&a->bot, seed ^ 0xA5A5u);
    sf_render(&a->game, a->fb);
    eink_init(&a->sim, a->scans_per_s, 0);
    eink_set_pulses(&a->sim, a->pulses);
    eink_snap(&a->sim, a->fb, 0);

    const uint64_t tick_ns = 1000000000ull / SF_TICK_HZ;
    uint64_t sim_ns = 0, last_title = 0;
    bool running = true, was_quiet = true;
    sf_input_t press = {0};
    long frames = 0;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                float lx = ev.button.x, ly = ev.button.y;
                SDL_RenderCoordinatesFromWindow(a->ren, ev.button.x, ev.button.y, &lx, &ly);
                press.tap = true;
                press.x = (int16_t)lx;
                press.y = (int16_t)ly;
                break;
            }
            case SDL_EVENT_KEY_DOWN:
                if (ev.key.repeat)
                    break;
                switch (ev.key.key) {
                case SDLK_ESCAPE: running = false; break;
                case SDLK_SPACE: press.start = true; break;
                case SDLK_P: press.pause = true; break;
                case SDLK_D:
                    a->demo = !a->demo;
                    a->game.tune.auto_start = a->demo;
                    break;
                case SDLK_M: a->muted = !a->muted; break;
                case SDLK_E:
                    a->sim_on = !a->sim_on;
                    if (a->sim_on)
                        eink_snap(&a->sim, a->fb, (int64_t)(sim_ns / 1000));
                    break;
                case SDLK_1: a->scans_per_s = 9; eink_set_rate(&a->sim, 9); break;
                case SDLK_2: a->scans_per_s = 18; eink_set_rate(&a->sim, 18); break;
                default: break;
                }
                break;
            default:
                break;
            }
        }
        uint64_t now = SDL_GetTicksNS() - t0;
        int steps = 0;
        while (sim_ns + tick_ns <= now && steps < 50) {
            sf_input_t in = press;
            press = (sf_input_t){0};
            if (a->demo)
                sf_demo_input(&a->bot, &a->game, &in);
            sf_step(&a->game, &in);
            for (int i = 0; i < a->game.n_events; i++)
                play_event(a, &a->game.events[i]);
            sim_ns += tick_ns;
            steps++;
            sf_render(&a->game, a->fb);
            bool quiet = sf_wants_quiet(&a->game);
            if (a->sim_on) {
                if (quiet && !was_quiet) /* a natural stop: the device's factory full refresh */
                    eink_snap(&a->sim, a->fb, (int64_t)(sim_ns / 1000));
                eink_present(&a->sim, a->fb, (int64_t)(sim_ns / 1000));
                eink_advance(&a->sim, (int64_t)(sim_ns / 1000));
            }
            was_quiet = quiet;
        }
        if (steps == 50)
            sim_ns = now;
        blit(a);
        if (now - last_title > 250000000ull) {
            update_title(a);
            last_title = now;
        }
        if (max_frames >= 0 && ++frames >= max_frames)
            running = false;
    }
    if (a->audio)
        SDL_DestroyAudioStream(a->audio);
    SDL_DestroyTexture(a->tex);
    SDL_DestroyRenderer(a->ren);
    SDL_DestroyWindow(a->win);
    SDL_Quit();
    return 0;
}
