/* The combined firmware's front end (-DINKPULSE_APP=game, D32): a start screen with INKPULSE and STARFALL, PLAY or DEMO
 * each, and an attract mode — with no choice in MENU_TIMEOUT_MS the two demos take turns (STARFALL for ATTRACT_SF_MS,
 * then INKPULSE for ATTRACT_BR_MS, each ending at its next natural stop), with a full refresh at every switch. Any tap or
 * button during a demo goes back to the start screen; so does a natural stop in play (pause + DOWN, or a tap at game over).
 * Other builds go straight into one game: demo / tour (INKPULSE, game_app.c), starfall (the STARFALL demo). */
#include "app_loop.h"
#include "buzzer.h"
#include "common.h"
#include "esp32s3_display.h"
#include "esp_log.h"
#include "menu.h"
#include "ssd1677_display.h"

#ifndef APP_DEMO
#define APP_DEMO 0
#endif
#ifndef APP_STARFALL
#define APP_STARFALL 0
#endif

#define MENU_TIMEOUT_MS 30000
#define ATTRACT_SF_MS 180000 /* about three waves */
#define ATTRACT_BR_MS 180000 /* one or two stages */

static const char *TAG = "front";

const app_game_t *inkpulse_game(void);
const app_game_t *starfall_game(void);

static void attract(void) {
    bool sf = true;
    for (;;) {
        ESP_LOGI(TAG, "attract: %s demo", sf ? "STARFALL" : "INKPULSE");
        app_end_t e = app_run(sf ? starfall_game() : inkpulse_game(), APP_MODE_SHOW, sf ? ATTRACT_SF_MS : ATTRACT_BR_MS);
        esp32s3_display_request_clean(); /* the next picture (game or start screen) comes with a FULL */
        if (e == APP_END_INPUT) return;
        sf = !sf;
    }
}

void game_run(void) {
    if (APP_STARFALL) {
        (void)app_run(starfall_game(), APP_MODE_DEMO, 0); /* never returns */
        return;
    }
    if (APP_DEMO) {
        (void)app_run(inkpulse_game(), APP_MODE_DEMO, 0); /* demo / tour: never returns */
        return;
    }
    static const char *const rows[2] = {"INKPULSE", "STARFALL"};
    int last = 0;
    for (;;) { /* the first start screen is the driver's initial FULL; later ones follow a requested clean */
        int c = menu_grid(rows, 2, last, MENU_TIMEOUT_MS, g_fb);
        buzzer_tone(c < 0 ? 2600 : 3500, 60, 45);
        esp32s3_display_request_clean(); /* wipe the start screen with a FULL */
        if (c < 0) {
            ESP_LOGI(TAG, "menu: no choice — attract mode");
            attract();
            continue;
        }
        last = c;
        const bool demo = c % 2 == 1;
        ESP_LOGI(TAG, "menu: %s %s", c < 2 ? "INKPULSE" : "STARFALL", demo ? "demo" : "play");
        (void)app_run(c < 2 ? inkpulse_game() : starfall_game(), demo ? APP_MODE_SHOW : APP_MODE_PLAY, 0);
        esp32s3_display_request_clean();
    }
}
