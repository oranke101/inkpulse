/* main.c — SDL3 frontend for BREAKER (working title).
 *
 * Window: the 400x240 framebuffer scaled 3x.
 * Controls: mouse x = touch drag, Left/Right = move, Space or click = launch
 *           (when ready) or fire (while the shooter is active), P = pause,
 *           E = e-ink simulator on/off, 1 / 2 = 9 / 18 scans/s, M = mute,
 *           Esc = quit.
 * Options:  --sim (start with the simulator on), --scans N, --pulses P (drive
 *           pulse budget, default 6 = the game's 2 x 6 scan shape), -v (log
 *           events), --frames N (quit after N frames; for smoke tests), --seed S,
 *           --stage N (start at stage N).
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eink_sim.h"
#include "fb.h"
#include "game.h"
#include "sfx.h"

#define SCALE 3
#define AUDIO_RATE 22050

typedef struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    SDL_AudioStream *audio;
    bool muted;
    bool verbose;
    game_t game;
    uint8_t fb[FB_SIZE];
    eink_sim_t sim;
    bool sim_on;
    int scans_per_s;
    int pulses;
    uint32_t pixels[FB_W * FB_H];
} app_t;

/* ---- Sound: square-wave beeps, the same tones as the device buzzer (sfx.h) ---- */

static void beep(app_t *a, int hz, int ms) { /* hz 0 = rest */
    if (!a->audio || a->muted)
        return;
    int n = AUDIO_RATE * ms / 1000;
    int16_t buf[AUDIO_RATE / 2];
    if (n > (int)(sizeof buf / sizeof buf[0]))
        n = (int)(sizeof buf / sizeof buf[0]);
    int half = hz > 0 ? AUDIO_RATE / (2 * hz) : 0;
    if (hz > 0 && half < 1)
        half = 1;
    for (int i = 0; i < n; i++)
        buf[i] = half ? (((i / half) & 1) ? 2500 : -2500) : 0;
    SDL_PutAudioStreamData(a->audio, buf, n * (int)sizeof buf[0]);
}

static void play_event(app_t *a, const game_event_t *e) {
    if (a->verbose)
        SDL_Log("tick %u event %s %d", (unsigned)a->game.tick, game_event_name(e->type), e->arg);
    game_sfx_t fx;
    if (!game_sfx(&a->game, e, &fx))
        return;
    /* Blips are skipped when sound lags (>200 ms queued); jingles always play in full. */
    if (!fx.jingle && a->audio && SDL_GetAudioStreamQueued(a->audio) > AUDIO_RATE * 2 / 10)
        return;
    for (int i = 0; i < fx.n; i++)
        beep(a, fx.notes[i].hz, fx.notes[i].ms);
}

/* ---- Drawing --------------------------------------------------------------------- */

static void blit(app_t *a) {
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            uint32_t g;
            if (a->sim_on)
                g = eink_grey(&a->sim, x, y);
            else
                g = fb_get(a->fb, x, y) ? 16 : 255;
            /* Slightly warm paper tone. */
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
    int32_t sp = a->game.ball_speed * GAME_TICK_HZ / GAME_FX;
    int whole = (int)(sp * 10 / a->scans_per_s);
    if (a->sim_on)
        snprintf(t, sizeof t,
                 "BREAKER  |  e-ink sim ON  %d scans/s x %d pulses  |  ball %d px, %d px/s = %d.%d px/scan%s%s",
                 a->scans_per_s, a->sim.levels, GAME_BALL_SIZE, (int)sp, whole / 10, whole % 10,
                 eink_washing(&a->sim) ? "  |  WASH" : "",
                 game_wants_quiet(&a->game) ? "  |  quiet" : "");
    else
        snprintf(t, sizeof t,
                 "BREAKER  |  sim off (E)  |  ball %d px, %d px/s = %d.%d px/scan at %d scans/s",
                 GAME_BALL_SIZE, (int)sp, whole / 10, whole % 10, a->scans_per_s);
    SDL_SetWindowTitle(a->win, t);
}

int main(int argc, char **argv) {
    static app_t app;
    app_t *a = &app;
    long max_frames = -1;
    uint32_t seed = 0;
    int stage = 1;
    a->scans_per_s = 18;
    a->pulses = 6;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--sim"))
            a->sim_on = true;
        else if (!strcmp(argv[i], "-v"))
            a->verbose = true;
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            max_frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--scans") && i + 1 < argc) {
            a->scans_per_s = atoi(argv[++i]);
            if (a->scans_per_s < 1) /* update_title() divides by it */
                a->scans_per_s = 1;
        }
        else if (!strcmp(argv[i], "--pulses") && i + 1 < argc)
            a->pulses = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc)
            seed = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc)
            stage = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: %s [--sim] [--scans N] [--pulses P] [-v] [--frames N] [--seed S] [--stage N]\n",
                    argv[0]);
            return 2;
        }
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (!SDL_CreateWindowAndRenderer("BREAKER", FB_W * SCALE, FB_H * SCALE, 0, &a->win, &a->ren)) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(a->ren, 1);
    SDL_SetRenderLogicalPresentation(a->ren, FB_W, FB_H, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
    a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, FB_W,
                               FB_H);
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
    game_tuning_t tune = game_default_tuning();
    tune.auto_break_s = 0; /* no silent 2 s freezes while playing on the PC */
    game_start_tuned(&a->game, seed, stage, &tune);
    game_render(&a->game, a->fb);
    eink_init(&a->sim, a->scans_per_s, 0);
    eink_set_pulses(&a->sim, a->pulses);
    eink_snap(&a->sim, a->fb, 0);

    const uint64_t tick_ns = 1000000000ull / GAME_TICK_HZ;
    uint64_t sim_ns = 0; /* game time simulated so far */
    bool use_mouse = false, launch = false, pause = false, fire = false, running = true;
    float mouse_x = FB_W / 2.0f;
    long frames = 0;
    uint64_t last_title = 0;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_MOUSE_MOTION: {
                float lx = ev.motion.x, ly = ev.motion.y;
                SDL_RenderCoordinatesFromWindow(a->ren, ev.motion.x, ev.motion.y, &lx, &ly);
                mouse_x = lx;
                use_mouse = true;
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                /* Same as Space: fire while the shooter runs, else launch. */
                if (game_shooter_active(&a->game) && a->game.state == GAME_ST_PLAY)
                    fire = true;
                else
                    launch = true;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (ev.key.repeat)
                    break;
                switch (ev.key.key) {
                case SDLK_ESCAPE:
                    running = false;
                    break;
                case SDLK_SPACE:
                    if (game_shooter_active(&a->game) && a->game.state == GAME_ST_PLAY)
                        fire = true;
                    else
                        launch = true;
                    break;
                case SDLK_P:
                    pause = true;
                    break;
                case SDLK_LEFT:
                case SDLK_RIGHT:
                    use_mouse = false;
                    break;
                case SDLK_M:
                    a->muted = !a->muted;
                    break;
                case SDLK_E:
                    a->sim_on = !a->sim_on;
                    if (a->sim_on)
                        eink_snap(&a->sim, a->fb, (int64_t)(sim_ns / 1000));
                    break;
                case SDLK_1:
                    a->scans_per_s = 9;
                    eink_set_rate(&a->sim, a->scans_per_s);
                    break;
                case SDLK_2:
                    a->scans_per_s = 18;
                    eink_set_rate(&a->sim, a->scans_per_s);
                    break;
                default:
                    break;
                }
                break;
            default:
                break;
            }
        }

        const bool *keys = SDL_GetKeyboardState(NULL);
        uint64_t now = SDL_GetTicksNS() - t0;
        int steps = 0;
        while (sim_ns + tick_ns <= now && steps < 50) {
            game_input_t in = {.target_x = GAME_NO_TARGET};
            if (use_mouse)
                in.target_x = (int16_t)(mouse_x < 0 ? 0 : mouse_x > FB_W ? FB_W : mouse_x);
            in.left = keys[SDL_SCANCODE_LEFT];
            in.right = keys[SDL_SCANCODE_RIGHT];
            in.launch = launch;
            in.pause = pause;
            in.fire = fire;
            fire = false; /* a shot is never held over a break */
            /* Input is ignored during a break; keep presses latched until
             * the game can take them. */
            if (game_quiet_ticks_left(&a->game) == 0)
                launch = pause = false;
            game_step(&a->game, &in);
            for (int i = 0; i < a->game.n_events; i++)
                play_event(a, &a->game.events[i]);
            sim_ns += tick_ns;
            steps++;
            /* Present to the panel model at tick resolution (it coalesces). */
            game_render(&a->game, a->fb);
            if (a->sim_on) {
                eink_present(&a->sim, a->fb, (int64_t)(sim_ns / 1000));
                eink_advance(&a->sim, (int64_t)(sim_ns / 1000));
            }
        }
        if (steps == 50)
            sim_ns = now; /* fell behind (window dragged etc.): drop time */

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
