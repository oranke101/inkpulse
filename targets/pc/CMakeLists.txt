# PC frontend for BREAKER: e-ink simulator, headless tuning tool, SDL3 game.

add_library(breaker_eink_sim STATIC eink_sim.c)
target_include_directories(breaker_eink_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(breaker_eink_sim PUBLIC breaker_game)

add_executable(breaker_headless headless.c)
target_link_libraries(breaker_headless PRIVATE breaker_eink_sim breaker_game)

# Simulator unit test and a headless smoke run (sources in tests/).
add_executable(test_eink_sim ${PROJECT_SOURCE_DIR}/tests/test_eink_sim.c)
target_link_libraries(test_eink_sim PRIVATE breaker_eink_sim)
add_test(NAME test_eink_sim COMMAND test_eink_sim)

# Pure helpers of the SDL frontend (beeps, presses), tested without SDL.
add_library(breaker_pc_io STATIC pc_io.c)
target_include_directories(breaker_pc_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(breaker_pc_io PUBLIC breaker_game)
add_executable(test_pc_io ${PROJECT_SOURCE_DIR}/tests/test_pc_io.c)
target_link_libraries(test_pc_io PRIVATE breaker_pc_io)
add_test(NAME test_pc_io COMMAND test_pc_io)
add_test(NAME headless_play_smoke COMMAND breaker_headless play --seconds 20 --scans 20)

# Scan-budget model: the real driver scan state and policy (targets/sticky/main/bsp) fed with the load scenes
# (targets/sticky/main/load_scene.c, shared with the device app -DINKPULSE_APP=load). breaker_scanload prints one line per scene.
set(_sticky_main ${PROJECT_SOURCE_DIR}/targets/sticky/main)
add_library(breaker_scan_budget STATIC scan_budget.c ${_sticky_main}/load_scene.c ${_sticky_main}/bsp/epd_scan.c
            ${_sticky_main}/bsp/epd_policy.c ${_sticky_main}/bsp/ssd1677_pack.c)
target_include_directories(breaker_scan_budget PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${_sticky_main} ${_sticky_main}/bsp)
target_link_libraries(breaker_scan_budget PUBLIC breaker_game)
add_executable(breaker_scanload scanload.c)
target_link_libraries(breaker_scanload PRIVATE breaker_scan_budget)
add_executable(test_scan_budget ${PROJECT_SOURCE_DIR}/tests/test_scan_budget.c)
target_link_libraries(test_scan_budget PRIVATE breaker_scan_budget unity)
add_test(NAME test_scan_budget COMMAND test_scan_budget)
add_test(NAME scanload_smoke COMMAND breaker_scanload --seconds 3)
add_executable(starfall_headless sf_headless.c)
target_link_libraries(starfall_headless PRIVATE breaker_scan_budget starfall_game breaker_game)
add_test(NAME starfall_headless_smoke COMMAND starfall_headless run --seconds 60)

set(_breaker_pc_targets breaker_eink_sim breaker_headless test_eink_sim breaker_pc_io test_pc_io
    breaker_scan_budget breaker_scanload test_scan_budget starfall_headless)

# SDL3 (Homebrew: brew install sdl3). Without it only the headless tool builds.
find_package(SDL3 CONFIG QUIET HINTS /opt/homebrew /usr/local)
if(SDL3_FOUND)
  add_executable(breaker main.c)
  target_link_libraries(breaker PRIVATE breaker_eink_sim breaker_pc_io breaker_game SDL3::SDL3)
  list(APPEND _breaker_pc_targets breaker)
  add_executable(starfall sf_main.c)
  target_link_libraries(starfall PRIVATE breaker_eink_sim breaker_pc_io starfall_game breaker_game SDL3::SDL3)
  list(APPEND _breaker_pc_targets starfall)
else()
  message(STATUS "SDL3 not found: skipping the 'breaker' PC game (headless tool and tests still build)")
endif()

foreach(t IN LISTS _breaker_pc_targets)
  set_target_properties(${t} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${t} PRIVATE -Wall -Wextra -Werror)
  endif()
endforeach()
