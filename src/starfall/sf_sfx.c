/* sf_sfx.c — STARFALL event → sound table. See sf_sfx.h. The buzzer is loudest at 4–5 kHz (plan §7). */
#include "sf_sfx.h"

#include <string.h>

static bool notes(game_sfx_t *out, const game_note_t *n, int count, int duty, bool jingle) {
    memcpy(out->notes, n, (size_t)count * sizeof n[0]);
    out->n = (uint8_t)count;
    out->duty_pct = (uint8_t)duty;
    out->jingle = jingle;
    return true;
}

/* Fake noise: three 10–14 ms notes at pseudo-random pitches from the tick (the table stays pure). */
static bool crackle(game_sfx_t *out, uint32_t seed, int lo, int span, int duty) {
    game_note_t n[3];
    for (int i = 0; i < 3; i++) {
        seed = seed * 1103515245u + 12345u;
        n[i] = (game_note_t){(uint16_t)(lo + (int)((seed >> 16) % (uint32_t)span)), (uint16_t)(10 + i * 2)};
    }
    return notes(out, n, 3, duty, false);
}

bool sf_sfx(const sf_game_t *g, const sf_event_t *e, game_sfx_t *out) {
    static const game_note_t tap[] = {{4400, 14}}, dud[] = {{1100, 25}}, split[] = {{2400, 12}, {3000, 12}};
    static const game_note_t drifter_in[] = {{1500, 70}, {1900, 70}, {1500, 70}, {1900, 70}};
    static const game_note_t drifter_down[] = {{5200, 40}, {4200, 40}, {3300, 40}, {2400, 60}};
    static const game_note_t dome_lost[] = {{1600, 80}, {1200, 80}, {900, 180}};
    static const game_note_t tower_lost[] = {{1400, 60}, {1000, 140}};
    static const game_note_t wave_start[] = {{2600, 60}, {3900, 60}, {5200, 110}};
    static const game_note_t wave_clear[] = {{3300, 70}, {3900, 70}, {4600, 70}, {5200, 170}};
    static const game_note_t bonus_dome[] = {{4600, 45}}, bonus_shell[] = {{5200, 14}};
    static const game_note_t rebuilt[] = {{3900, 60}, {5200, 60}, {3900, 60}, {5200, 130}};
    static const game_note_t over[] = {{1400, 160}, {1100, 160}, {900, 160}, {700, 420}};
#define N(t) t, (int)(sizeof t / sizeof t[0])
    switch (e->type) {
        /* The tap is a one-note jingle: the player's feedback always sounds, even over another jingle. */
    case SF_EV_TAP: return e->arg ? notes(out, N(tap), 40, true) : notes(out, N(dud), 35, true);
    case SF_EV_BURST:
        return e->arg == SF_BURST_IMPACT ? crackle(out, g->tick, 700, 900, 50) : crackle(out, g->tick, 2500, 2500, 45);
    case SF_EV_METEOR_DOWN: {
        int hz = 4800 - 250 * (e->arg > 6 ? 6 : e->arg);
        game_note_t n[2] = {{(uint16_t)hz, 18}, {(uint16_t)(hz - 900), 18}};
        return notes(out, n, 2, 45, false);
    }
    case SF_EV_SPLIT: return notes(out, N(split), 30, false);
    case SF_EV_DRIFTER_IN: return notes(out, N(drifter_in), 30, true);
    case SF_EV_DRIFTER_DOWN: return notes(out, N(drifter_down), 50, true);
    case SF_EV_DOME_LOST: return notes(out, N(dome_lost), 50, true);
    case SF_EV_TOWER_LOST: return notes(out, N(tower_lost), 45, true);
    case SF_EV_WAVE_START: return notes(out, N(wave_start), 45, true);
    case SF_EV_WAVE_CLEAR: return notes(out, N(wave_clear), 50, true);
    case SF_EV_BONUS_TICK: return e->arg ? notes(out, N(bonus_shell), 30, true) : notes(out, N(bonus_dome), 45, true);
    case SF_EV_DOME_REBUILT: return notes(out, N(rebuilt), 50, true);
    case SF_EV_GAME_OVER: return notes(out, N(over), 50, true);
    case SF_EV_PAUSE: return notes(out, (game_note_t[]){{(uint16_t)(e->arg ? 2200 : 3200), 50}}, 1, 40, false);
    default: return false;
    }
#undef N
}
