# bsp/ holds the display, touch and board driver (see bsp/README.md); the apps sit next to it.
# App choice: default = bring-up; -DBREAKER_APP=game = the game with a start menu (play or demo); -DBREAKER_APP=demo = unattended demo; -DBREAKER_APP=tour = stage tour with photo stops; -DBREAKER_APP=soak = ball+paddle soak; -DBREAKER_APP=gaps = automated gap test; -DBREAKER_APP=shapes = scan-shape A/B test
# (e.g. `idf.py -C targets/sticky -B build-gaps -DBREAKER_APP=gaps build`).
set(SRC_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../src")
idf_component_register(
    SRCS "main.c" "common.c" "buzzer.c" "bringup.c" "soak.c" "game_app.c"
         "${SRC_DIR}/game/game.c" "${SRC_DIR}/game/game_render.c" "${SRC_DIR}/game/stages.c" "${SRC_DIR}/game/bg.c" "${SRC_DIR}/game/fb.c" "${SRC_DIR}/game/demo.c" "${SRC_DIR}/game/sfx.c"
         "bsp/board_init.c" "bsp/ssd1677_display.c" "bsp/ssd1677_pack.c" "bsp/epd_scan.c"
         "bsp/epd_policy.c" "bsp/touch_gt911.c"
    INCLUDE_DIRS "." "bsp" "${SRC_DIR}" "${SRC_DIR}/game"
    PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_ledc esp_timer esp_psram
                  esp_hw_support esp_rom log)
# Game core on the device: no 20 s auto break — the gap test showed 8 min without a FULL stays clean; game_app.c asks
# for a break before the driver's 10-min backstop instead (plan §10).
target_compile_definitions(${COMPONENT_LIB} PRIVATE GAME_AUTO_BREAK_MS=0)
if(BREAKER_APP STREQUAL "game")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1)
elseif(BREAKER_APP STREQUAL "demo") # straight into the unattended demo (no menu); its settings: game_demo_tuning()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_DEMO=1)
elseif(BREAKER_APP STREQUAL "tour") # stage tour: every stage in turn, the computer plays a little, photo stops (game_app.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_DEMO=1 APP_TOUR=1)
elseif(BREAKER_APP STREQUAL "soak")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_SOAK=1)
elseif(BREAKER_APP STREQUAL "gaps")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_SOAK=1 SOAK_GAPS=1)
elseif(BREAKER_APP STREQUAL "shapes")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_SOAK=1 SOAK_GAPS=1 SOAK_SHAPES=1)
endif()
