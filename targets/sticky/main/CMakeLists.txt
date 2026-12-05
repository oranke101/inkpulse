# bsp/ holds the display, touch and board driver (see bsp/README.md); the apps sit next to it.
# App choice: default (unset) = game; -DINKPULSE_APP=game = all three games with a start screen and attract mode; -DINKPULSE_APP=starfall = STARFALL demo; -DINKPULSE_APP=demo = unattended demo; -DINKPULSE_APP=tour = stage tour with photo stops; -DINKPULSE_APP=iwtour = INKWELL stage tour; -DINKPULSE_APP=soak = ball+paddle soak; -DINKPULSE_APP=gaps = automated gap test; -DINKPULSE_APP=shapes = scan-shape A/B test; -DINKPULSE_APP=load = automated display load test (load_app.c, scenes in load_scene.c shared with the PC tool inkpulse_scanload); -DINKPULSE_APP=bringup = bring-up test
# (e.g. `idf.py -C targets/sticky -B build-gaps -DINKPULSE_APP=gaps build`).
set(SRC_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../src")
idf_component_register(
    SRCS "main.c" "common.c" "buzzer.c" "bringup.c" "soak.c" "app_loop.c" "menu.c" "game_app.c" "front.c" "starfall_app.c" "inkwell_app.c" "load_app.c" "load_scene.c" "notice.c"
         "${SRC_DIR}/game/game.c" "${SRC_DIR}/game/game_render.c" "${SRC_DIR}/game/stages.c" "${SRC_DIR}/game/bg.c" "${SRC_DIR}/game/fb.c" "${SRC_DIR}/game/demo.c" "${SRC_DIR}/game/sfx.c" "${SRC_DIR}/game/tilt.c"
         "${SRC_DIR}/starfall/starfall.c" "${SRC_DIR}/starfall/sf_render.c" "${SRC_DIR}/starfall/sf_sfx.c" "${SRC_DIR}/starfall/sf_demo.c"
         "${SRC_DIR}/inkwell/inkwell.c" "${SRC_DIR}/inkwell/iw_stages.c" "${SRC_DIR}/inkwell/iw_render.c" "${SRC_DIR}/inkwell/iw_sfx.c" "${SRC_DIR}/inkwell/iw_demo.c"
         "bsp/board_init.c" "bsp/ssd1677_display.c" "bsp/ssd1677_pack.c" "bsp/epd_scan.c"
         "bsp/epd_policy.c" "bsp/touch_gt911.c" "bsp/accel_lsm6.c" "bsp/i2c0.c" "bsp/rtc_pcf8563.c" "bsp/pcf8563_clear.c"
    INCLUDE_DIRS "." "bsp" "${SRC_DIR}" "${SRC_DIR}/game" "${SRC_DIR}/starfall" "${SRC_DIR}/inkwell"
    PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_ledc esp_timer esp_psram
                  esp_hw_support esp_rom log)
if(NOT INKPULSE_APP) # a plain `idf.py build` (as the Seeed registry CI runs it) gives the release firmware
    set(INKPULSE_APP game)
endif()
if(INKPULSE_APP STREQUAL "game") # the combined firmware: start screen with INKPULSE, STARFALL and INKWELL, attract mode (front.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_FRONT=1)
elseif(INKPULSE_APP STREQUAL "starfall") # straight into the STARFALL demo (no start screen), for development
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_STARFALL=1)
elseif(INKPULSE_APP STREQUAL "demo") # straight into the unattended demo (no menu); its settings: game_demo_tuning()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_DEMO=1)
elseif(INKPULSE_APP STREQUAL "tour") # stage tour: every stage in turn, the computer plays a little, photo stops (game_app.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_DEMO=1 APP_TOUR=1)
elseif(INKPULSE_APP STREQUAL "iwtour") # INKWELL stage tour: stage picture held for a photo, then the demo plays it (inkwell_app.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_GAME=1 APP_IW_TOUR=1)
elseif(INKPULSE_APP STREQUAL "load")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_LOAD=1)
elseif(INKPULSE_APP STREQUAL "soak")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_SOAK=1)
elseif(INKPULSE_APP STREQUAL "gaps")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_SOAK=1 SOAK_GAPS=1)
elseif(INKPULSE_APP STREQUAL "shapes")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_SOAK=1 SOAK_GAPS=1 SOAK_SHAPES=1)
elseif(INKPULSE_APP STREQUAL "bringup") # bring-up test: no APP_* definition (main.c)
else()
    message(FATAL_ERROR "INKPULSE_APP=${INKPULSE_APP}: unknown app (see the list at the top of this file)")
endif()
if(INKPULSE_NOTICE) # -DINKPULSE_NOTICE=1: game builds show the SSD2677 notice (D48) on any panel, to look at it
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_NOTICE_FORCE=1)
endif()
# Build-time settings without editing code (e.g. `-DGAME_DEMO_SPEED_MAX=100`): ball speeds (the speed blocks in
# src/game/game.h) and BUZZER_MUTE=1 (silent, buzzer.c). Cache variables stick to a build folder: one folder per setting.
foreach(v GAME_BALL_SPEED_BASE GAME_BALL_SPEED_START_MAX GAME_BALL_SPEED_MAX GAME_DEMO_SPEED_BASE GAME_DEMO_SPEED_START_MAX
          GAME_DEMO_SPEED_MAX GAME_DEMO_SPEEDUP_HITS GAME_DEMO_SPEEDUP_STEP BUZZER_MUTE)
    if(DEFINED ${v})
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ${v}=${${v}})
    endif()
endforeach()
# The scan loops (masks, counters, packing) and the renderer are byte and pixel loops; a debug (-Og) build slows them.
# sdkconfig.defaults asks for -O2. A sdkconfig made before that keeps -Og: delete targets/sticky/sdkconfig and rebuild.
if(CONFIG_COMPILER_OPTIMIZATION_DEBUG)
    message(FATAL_ERROR "inkpulse: built with -Og (CONFIG_COMPILER_OPTIMIZATION_DEBUG). Delete targets/sticky/sdkconfig so sdkconfig.defaults applies.")
endif()
