/* The combined firmware's front end (-DINKPULSE_APP=game, D32): a start screen with INKPULSE, STARFALL and INKWELL, PLAY
 * or DEMO each, and an attract mode — with no choice in MENU_TIMEOUT_MS the three demos take turns (STARFALL, INKPULSE,
 * INKWELL for ATTRACT_MS each, each ending at its next natural stop), with a full refresh at every switch. Any tap or
 * button during a demo goes back to the start screen; so does a natural stop in play (pause + DOWN, or a tap at game over).
 * The attract mode ends after ATTRACT_LIMIT_MS without anyone touching the unit (D46): the start screen then stays, with
 * nothing driven, until someone picks a box; after that game the attract mode works as before.
 * Other builds go straight into one game: demo / tour (INKPULSE, game_app.c), starfall (the STARFALL demo), iwtour (the
 * INKWELL stage tour, inkwell_app.c). */
#include "app_loop.h"
#include "buzzer.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "menu.h"
#include "ssd1677_display.h"

#ifndef APP_DEMO
#define APP_DEMO 0
#endif
#ifndef APP_STARFALL
#define APP_STARFALL 0
#endif
#ifndef APP_IW_TOUR
#define APP_IW_TOUR 0
#endif

#define MENU_TIMEOUT_MS 30000
#define ATTRACT_MS 180000 /* STARFALL: about three waves; INKPULSE: one or two stages; INKWELL: about ten stages */
#define ATTRACT_LIMIT_MS 1800000 /* 30 min of demos, then a still start screen (D46: the panel is not driven for hours) */

static const char *TAG = "front";

const app_game_t *inkpulse_game(void);
const app_game_t *starfall_game(void);
const app_game_t *inkwell_game(void);

static const char *const k_names[3] = {"INKPULSE", "STARFALL", "INKWELL"};

static const app_game_t *game_of(int row) {
    return row == 0 ? inkpulse_game() : row == 1 ? starfall_game() : inkwell_game();
}

/* Returns true when it ended by itself after ATTRACT_LIMIT_MS, false on a tap or button. */
static bool attract(void) {
    static const int order[3] = {1, 0, 2}; /* STARFALL, INKPULSE, INKWELL */
    const int64_t t0 = esp_timer_get_time();
    for (int i = 0;; i = (i + 1) % 3) {
        ESP_LOGI(TAG, "attract: %s demo", k_names[order[i]]);
        app_end_t e = app_run(game_of(order[i]), APP_MODE_SHOW, ATTRACT_MS);
        esp32s3_display_request_clean(); /* the next picture (game or start screen) comes with a FULL */
        if (e == APP_END_INPUT) return false;
        if (esp_timer_get_time() - t0 >= (int64_t)ATTRACT_LIMIT_MS * 1000) {
            ESP_LOGI(TAG, "attract: %d min without input — start screen until a choice", ATTRACT_LIMIT_MS / 60000);
            return true;
        }
    }
}

void game_run(void) {
    if (APP_STARFALL) {
        (void)app_run(starfall_game(), APP_MODE_DEMO, 0); /* never returns */
        return;
    }
    if (APP_IW_TOUR) {
        (void)app_run(inkwell_game(), APP_MODE_DEMO, 0); /* never returns */
        return;
    }
    if (APP_DEMO) {
        (void)app_run(inkpulse_game(), APP_MODE_DEMO, 0); /* demo / tour: never returns */
        return;
    }
    int last = 0;
    bool idle = false; /* the attract mode ran out: wait on the start screen for a choice */
    for (;;) { /* the first start screen is the driver's initial FULL; later ones follow a requested clean */
        int c = menu_grid(k_names, 3, last, idle ? 0 : MENU_TIMEOUT_MS, g_fb);
        buzzer_tone(c < 0 ? 2600 : 3500, 60, 45);
        esp32s3_display_request_clean(); /* wipe the start screen with a FULL */
        if (c < 0) {
            ESP_LOGI(TAG, "menu: no choice — attract mode");
            idle = attract();
            continue;
        }
        idle = false;
        last = c;
        const bool demo = c % 2 == 1;
        ESP_LOGI(TAG, "menu: %s %s", k_names[c / 2], demo ? "demo" : "play");
        (void)app_run(game_of(c / 2), demo ? APP_MODE_SHOW : APP_MODE_PLAY, 0);
        esp32s3_display_request_clean();
    }
}
