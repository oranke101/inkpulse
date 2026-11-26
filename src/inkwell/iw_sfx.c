/* iw_sfx.c — INKWELL event → sound table. See iw_sfx.h. The buzzer is loudest at 4–5 kHz (plan §7); a wall click is a
 * short note whose pitch and length grow with the impact speed (plan §15). */
#include "iw_sfx.h"

bool iw_sfx(const iw_event_t *e, game_sfx_t *out) {
    static const game_note_t start[] = {{3200, 40}, {4400, 60}};
    static const game_note_t hole[] = {{2600, 60}, {2000, 60}, {1500, 60}, {1100, 70}, {800, 200}};
    static const game_note_t time_up[] = {{1400, 120}, {1000, 260}};
    static const game_note_t goal[] = {{3300, 70}, {3900, 70}, {4600, 70}, {5200, 170}};
    static const game_note_t lap[] = {{3300, 60}, {4600, 60}, {3300, 60}, {4600, 60}, {5200, 200}};
    static const game_note_t over[] = {{1400, 160}, {1100, 160}, {900, 160}, {700, 420}};
#define N(t) t, (int)(sizeof t / sizeof t[0])
    switch (e->type) {
    case IW_EV_START: return game_sfx_set(out, N(start), 45, true);
    case IW_EV_WALL: {
        const int v = e->arg; /* px/s, IW_CLICK_MIN..IW_SPEED_MAX */
        const int hz = 1800 + v * 36 > 5000 ? 5000 : 1800 + v * 36;
        const int ms = 5 + v / 10 > 14 ? 14 : 5 + v / 10;
        const int duty = 15 + v / 3 > 45 ? 45 : 15 + v / 3;
        return game_sfx_set(out, (game_note_t[]){{(uint16_t)hz, (uint16_t)ms}}, 1, duty, false);
    }
    case IW_EV_HOLE: return game_sfx_set(out, N(hole), 50, true);
    case IW_EV_TIME_UP: return game_sfx_set(out, N(time_up), 50, true);
    case IW_EV_TIME_TICK: return game_sfx_set(out, (game_note_t[]){{(uint16_t)(e->arg <= 3 ? 4400 : 3600), 12}}, 1, 30, false);
    case IW_EV_GOAL: return game_sfx_set(out, N(goal), 50, true);
    case IW_EV_LAP: return game_sfx_set(out, N(lap), 50, true);
    case IW_EV_GAME_OVER: return game_sfx_set(out, N(over), 50, true);
    case IW_EV_PAUSE: return game_sfx_set(out, (game_note_t[]){{(uint16_t)(e->arg ? 2200 : 3200), 50}}, 1, 40, false);
    default: return false;
    }
#undef N
}
