/* sfx.c — event → sound table. See sfx.h. */
#include "sfx.h"

#include <string.h>

bool game_sfx_set(game_sfx_t *out, const game_note_t *notes, int n, int duty, bool jingle) {
    if (n > GAME_SFX_NOTES_MAX)
        n = GAME_SFX_NOTES_MAX;
    if (n < 0)
        n = 0;
    memcpy(out->notes, notes, (size_t)n * sizeof notes[0]);
    out->n = (uint8_t)n;
    out->duty_pct = (uint8_t)duty;
    out->jingle = jingle;
    return true;
}

static bool blip(game_sfx_t *out, int hz, int ms, int duty) {
    out->notes[0] = (game_note_t){(uint16_t)hz, (uint16_t)ms};
    out->n = 1;
    out->duty_pct = (uint8_t)duty;
    out->jingle = false;
    return true;
}

bool game_sfx(const game_t *g, const game_event_t *e, game_sfx_t *out) {
    static const game_note_t lost[] = {{1800, 90}, {1400, 90}, {1000, 160}};
    static const game_note_t clear[] = {{2600, 70}, {3300, 70}, {3900, 70}, {5200, 140}};
    static const game_note_t over[] = {{1400, 160}, {1000, 160}, {800, 320}};
    static const game_note_t won[] = {{2600, 90}, {3300, 90}, {3900, 90}, {5200, 90}, {3900, 90}, {5200, 300}};
    static const game_note_t caught[] = {{3500, 40}, {4600, 60}};
    static const game_note_t ended[] = {{3000, 40}, {2200, 60}};
    _Static_assert(sizeof won / sizeof won[0] <= GAME_SFX_NOTES_MAX, "longest jingle must fit");
#define JINGLE(t, duty) game_sfx_set(out, t, (int)(sizeof t / sizeof t[0]), duty, true)
    switch (e->type) {
    case GAME_EV_LIFE_LOST: return JINGLE(lost, 50);
    case GAME_EV_LEVEL_CLEAR: /* the last stage gets the longer GAME_WON jingle instead */
        return g->state == GAME_ST_WON ? false : JINGLE(clear, 50);
    case GAME_EV_GAME_OVER: return JINGLE(over, 50);
    case GAME_EV_GAME_WON: return JINGLE(won, 50);
    case GAME_EV_ITEM_CATCH: return JINGLE(caught, 45);
    case GAME_EV_EFFECT_END: return JINGLE(ended, 35);
    case GAME_EV_PADDLE: return blip(out, 2600, 20, 40);
    case GAME_EV_WALL: return blip(out, 2000, 15, 30);
    case GAME_EV_BRICK_SOLID: return blip(out, 1600, 20, 35);
    case GAME_EV_BRICK_HIT: return blip(out, 5000 - 300 * e->arg, 20, 40);
    case GAME_EV_BRICK_DESTROYED: return blip(out, 5000 - 300 * e->arg, 35, 50);
    case GAME_EV_LAUNCH: return blip(out, 3500, 30, 40);
    case GAME_EV_PAUSE: return blip(out, e->arg ? 2200 : 3200, 50, 40);
    case GAME_EV_ITEM_DROP: return blip(out, 3000, 15, 25);
    case GAME_EV_SHOT: return blip(out, 4500, 12, 30);
    case GAME_EV_BALL_LOST: return blip(out, 1500, 60, 40);
    default: return false;
    }
#undef JINGLE
}
