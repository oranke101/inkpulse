/* pc_sdl.c — see pc_sdl.h. */
#include "pc_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pc_io.h"

#define SCALE 3

void pc_sdl_defaults(pc_sdl_t *a, bool sim_on) {
    a->scans_per_s = 18;
    a->pulses = 6;
    a->sim_on = sim_on;
    a->max_frames = -1;
}

bool pc_sdl_option(pc_sdl_t *a, int argc, char **argv, int *i) {
    const char *o = argv[*i];
    const bool has_value = *i + 1 < argc;
    if (!strcmp(o, "--sim"))
        a->sim_on = true;
    else if (!strcmp(o, "--raw"))
        a->sim_on = false;
    else if (!strcmp(o, "-v"))
        a->verbose = true;
    else if (!strcmp(o, "--frames") && has_value)
        a->max_frames = atol(argv[++*i]);
    else if (!strcmp(o, "--scans") && has_value) {
        a->scans_per_s = atoi(argv[++*i]);
        if (a->scans_per_s < 1) /* titles divide by it */
            a->scans_per_s = 1;
    } else if (!strcmp(o, "--pulses") && has_value)
        a->pulses = atoi(argv[++*i]);
    else
        return false;
    return true;
}

bool pc_sdl_open(pc_sdl_t *a, const char *title) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    if (!SDL_CreateWindowAndRenderer(title, FB_W * SCALE, FB_H * SCALE, 0, &a->win, &a->ren)) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        SDL_Quit();
        return false;
    }
    SDL_SetRenderVSync(a->ren, 1);
    SDL_SetRenderLogicalPresentation(a->ren, FB_W, FB_H, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
    a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, FB_W, FB_H);
    if (!a->tex) {
        fprintf(stderr, "texture: %s\n", SDL_GetError());
        SDL_DestroyRenderer(a->ren);
        SDL_DestroyWindow(a->win);
        SDL_Quit();
        return false;
    }
    SDL_SetTextureScaleMode(a->tex, SDL_SCALEMODE_NEAREST);
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, PC_AUDIO_RATE};
        a->audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (a->audio)
            SDL_ResumeAudioStreamDevice(a->audio);
    }
    if (!a->audio)
        SDL_Log("audio unavailable (%s); continuing without sound", SDL_GetError());
    a->t0 = SDL_GetTicksNS();
    return true;
}

void pc_sdl_start(pc_sdl_t *a) {
    eink_init(&a->sim, a->scans_per_s, 0);
    eink_set_pulses(&a->sim, a->pulses);
    eink_snap(&a->sim, a->fb, 0);
    a->was_quiet = true;
}

bool pc_sdl_key(pc_sdl_t *a, SDL_Keycode key, bool *quit) {
    switch (key) {
    case SDLK_ESCAPE: *quit = true; return true;
    case SDLK_M: a->muted = !a->muted; return true;
    case SDLK_E:
        a->sim_on = !a->sim_on;
        if (a->sim_on) /* a->fb holds the last frame: rendered every frame while the simulator is off */
            eink_snap(&a->sim, a->fb, (int64_t)(a->sim_ns / 1000));
        return true;
    case SDLK_1: a->scans_per_s = 9; eink_set_rate(&a->sim, 9); return true;
    case SDLK_2: a->scans_per_s = 18; eink_set_rate(&a->sim, 18); return true;
    default: return false;
    }
}

static void beep(pc_sdl_t *a, int hz, int ms) { /* hz 0 = rest */
    if (!a->audio || a->muted)
        return;
    int n = PC_AUDIO_RATE * ms / 1000;
    int16_t buf[PC_AUDIO_RATE / 2];
    if (n > (int)(sizeof buf / sizeof buf[0]))
        n = (int)(sizeof buf / sizeof buf[0]);
    pc_square(buf, n, hz, 2500, &a->phase);
    SDL_PutAudioStreamData(a->audio, buf, n * (int)sizeof buf[0]);
}

void pc_sdl_play(pc_sdl_t *a, const game_sfx_t *fx) {
    /* The queue is counted in bytes: 200 ms of 16-bit mono. */
    if (!fx->jingle && a->audio && SDL_GetAudioStreamQueued(a->audio) > PC_AUDIO_RATE * (int)sizeof(int16_t) * 2 / 10)
        return;
    for (int i = 0; i < fx->n; i++)
        beep(a, fx->notes[i].hz, fx->notes[i].ms);
}

int pc_sdl_due(pc_sdl_t *a, uint64_t tick_ns) {
    a->now = SDL_GetTicksNS() - a->t0;
    uint64_t n = a->now > a->sim_ns ? (a->now - a->sim_ns) / tick_ns : 0;
    a->drop_time = n >= 50;
    return a->drop_time ? 50 : (int)n;
}

void pc_sdl_tick(pc_sdl_t *a, uint64_t tick_ns, bool quiet) {
    a->sim_ns += tick_ns;
    if (a->sim_on) { /* present at tick resolution; the panel model coalesces */
        const int64_t us = (int64_t)(a->sim_ns / 1000);
        if (quiet && !a->was_quiet) /* a natural stop: the device's factory full refresh */
            eink_snap(&a->sim, a->fb, us);
        eink_present(&a->sim, a->fb, us);
        eink_advance(&a->sim, us);
    }
    a->was_quiet = quiet;
}

static void blit(pc_sdl_t *a) {
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            uint32_t g = a->sim_on ? eink_grey(&a->sim, x, y) : (fb_get(a->fb, x, y) ? 16u : 255u);
            uint32_t r = g, gg = g * 250 / 255, b = g * 236 / 255; /* slightly warm paper tone */
            a->pixels[y * FB_W + x] = 0xFF000000u | (r << 16) | (gg << 8) | b;
        }
    SDL_UpdateTexture(a->tex, NULL, a->pixels, FB_W * 4);
    SDL_RenderClear(a->ren);
    SDL_RenderTexture(a->ren, a->tex, NULL, NULL);
    SDL_RenderPresent(a->ren);
}

bool pc_sdl_frame_end(pc_sdl_t *a, bool *title_due) {
    if (a->drop_time) /* fell behind (window dragged etc.): drop time */
        a->sim_ns = a->now;
    blit(a);
    *title_due = a->now - a->last_title > 250000000ull;
    if (*title_due)
        a->last_title = a->now;
    return !(a->max_frames >= 0 && ++a->frames >= a->max_frames);
}

void pc_sdl_close(pc_sdl_t *a) {
    if (a->audio)
        SDL_DestroyAudioStream(a->audio);
    SDL_DestroyTexture(a->tex);
    SDL_DestroyRenderer(a->ren);
    SDL_DestroyWindow(a->win);
    SDL_Quit();
}
