# PC frontends: e-ink simulator, headless tuning tools, the three SDL3 games.

add_library(inkpulse_eink_sim STATIC eink_sim.c)
target_include_directories(inkpulse_eink_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(inkpulse_eink_sim PUBLIC inkpulse_game)

add_executable(inkpulse_headless headless.c)
target_link_libraries(inkpulse_headless PRIVATE inkpulse_eink_sim inkpulse_pc_io inkpulse_game)

# Simulator unit test and a headless smoke run (sources in tests/).
add_executable(test_eink_sim ${PROJECT_SOURCE_DIR}/tests/test_eink_sim.c)
target_link_libraries(test_eink_sim PRIVATE inkpulse_eink_sim)
add_test(NAME test_eink_sim COMMAND test_eink_sim)

# Pure helpers of the SDL frontend (beeps, presses), tested without SDL.
add_library(inkpulse_pc_io STATIC pc_io.c)
target_include_directories(inkpulse_pc_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(inkpulse_pc_io PUBLIC inkpulse_game)
add_executable(test_pc_io ${PROJECT_SOURCE_DIR}/tests/test_pc_io.c)
target_link_libraries(test_pc_io PRIVATE inkpulse_pc_io)
add_test(NAME test_pc_io COMMAND test_pc_io)
add_test(NAME headless_play_smoke COMMAND inkpulse_headless play --seconds 20 --scans 20)

# Scan-budget model: the real driver scan state and policy (targets/sticky/main/bsp) fed with the load scenes
# (targets/sticky/main/load_scene.c, shared with the device app -DINKPULSE_APP=load). inkpulse_scanload prints one line per scene.
set(_sticky_main ${PROJECT_SOURCE_DIR}/targets/sticky/main)
add_library(inkpulse_scan_budget STATIC scan_budget.c ${_sticky_main}/load_scene.c ${_sticky_main}/bsp/epd_scan.c
            ${_sticky_main}/bsp/epd_policy.c ${_sticky_main}/bsp/ssd1677_pack.c)
target_include_directories(inkpulse_scan_budget PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${_sticky_main} ${_sticky_main}/bsp)
target_link_libraries(inkpulse_scan_budget PUBLIC inkpulse_game)
add_executable(inkpulse_scanload scanload.c)
target_link_libraries(inkpulse_scanload PRIVATE inkpulse_scan_budget)
add_executable(test_scan_budget ${PROJECT_SOURCE_DIR}/tests/test_scan_budget.c)
target_link_libraries(test_scan_budget PRIVATE inkpulse_scan_budget unity)
add_test(NAME test_scan_budget COMMAND test_scan_budget)
add_test(NAME scanload_smoke COMMAND inkpulse_scanload --seconds 3)
add_executable(starfall_headless sf_headless.c)
target_link_libraries(starfall_headless PRIVATE inkpulse_scan_budget starfall_game inkpulse_game)
add_test(NAME starfall_headless_smoke COMMAND starfall_headless run --seconds 60)

add_executable(inkwell_headless iw_headless.c)
target_link_libraries(inkwell_headless PRIVATE inkpulse_scan_budget inkpulse_pc_io inkwell_game inkpulse_game)
add_test(NAME inkwell_headless_smoke COMMAND inkwell_headless run --seconds 60)

set(_inkpulse_pc_targets inkwell_headless inkpulse_eink_sim inkpulse_headless test_eink_sim inkpulse_pc_io test_pc_io
    inkpulse_scan_budget inkpulse_scanload test_scan_budget starfall_headless)

# SDL3 (Homebrew: brew install sdl3). Without it only the headless tool builds.
find_package(SDL3 CONFIG QUIET HINTS /opt/homebrew /usr/local)
if(SDL3_FOUND)
  add_library(inkpulse_pc_sdl STATIC pc_sdl.c) # window, sound, simulator, clock and keys the three games share
  target_link_libraries(inkpulse_pc_sdl PUBLIC inkpulse_eink_sim inkpulse_pc_io inkpulse_game SDL3::SDL3)
  add_executable(inkpulse main.c)
  target_link_libraries(inkpulse PRIVATE inkpulse_pc_sdl)
  add_executable(starfall sf_main.c)
  target_link_libraries(starfall PRIVATE inkpulse_pc_sdl starfall_game)
  add_executable(inkwell iw_main.c)
  target_link_libraries(inkwell PRIVATE inkpulse_pc_sdl inkwell_game)
  list(APPEND _inkpulse_pc_targets inkpulse_pc_sdl inkpulse starfall inkwell)
  # Smoke runs without a window (SDL's dummy video and audio drivers, software renderer).
  add_test(NAME inkpulse_sdl_smoke COMMAND inkpulse --frames 300 --sim)
  add_test(NAME starfall_sdl_smoke COMMAND starfall --frames 300 --demo) # the demo plays: ticks, sounds, simulator
  add_test(NAME inkwell_sdl_smoke COMMAND inkwell --frames 300 --raw)
  set_tests_properties(inkpulse_sdl_smoke starfall_sdl_smoke inkwell_sdl_smoke PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_RENDER_DRIVER=software")
else()
  message(STATUS "SDL3 not found: skipping the SDL3 PC games (headless tools and tests still build)")
endif()

foreach(t IN LISTS _inkpulse_pc_targets)
  set_target_properties(${t} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${t} PRIVATE -Wall -Wextra -Werror)
  endif()
endforeach()
