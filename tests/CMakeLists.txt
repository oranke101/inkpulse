# Unit tests.
# 1. Driver: the pure parts (scan state, policy, 2x packing) compile on the PC from targets/sticky/main/bsp (Unity).
set(STICKY_BSP ${CMAKE_SOURCE_DIR}/targets/sticky/main/bsp)

function(inkpulse_test name)
  add_executable(${name} ${name}.c ${ARGN})
  target_link_libraries(${name} PRIVATE unity)
  target_include_directories(${name} PRIVATE ${STICKY_BSP} ${CMAKE_SOURCE_DIR}/src)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

inkpulse_test(test_epd_scan ${STICKY_BSP}/epd_scan.c ${STICKY_BSP}/ssd1677_pack.c)
inkpulse_test(test_epd_policy ${STICKY_BSP}/epd_policy.c)
inkpulse_test(test_epd_game ${STICKY_BSP}/epd_policy.c)
inkpulse_test(test_clean_rule)
target_include_directories(test_clean_rule PRIVATE ${CMAKE_SOURCE_DIR}/targets/sticky/main)

# 2. Game core (plain assert-style executable, no framework). The e-ink simulator test lives in targets/pc.
function(game_test name)
  add_executable(${name} ${name}.c test_game_util.c)
  target_link_libraries(${name} PRIVATE inkpulse_game)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  set_target_properties(${name} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endfunction()

foreach(t core items events demo_bricks bg stages fb tilt)
  game_test(test_game_${t})
endforeach()
target_include_directories(test_game_fb PRIVATE ${CMAKE_SOURCE_DIR}/targets/sticky/main) # credit.h

# 3. STARFALL core (same assert-style helpers).
function(sf_test name)
  add_executable(${name} ${name}.c test_game_util.c)
  target_link_libraries(${name} PRIVATE starfall_game inkpulse_game)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  set_target_properties(${name} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endfunction()

sf_test(test_sf_core)
sf_test(test_sf_demo)

# 4. INKWELL core (same assert-style helpers).
foreach(name test_iw_core test_iw_demo)
  add_executable(${name} ${name}.c test_game_util.c)
  target_link_libraries(${name} PRIVATE inkwell_game inkpulse_game)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  set_target_properties(${name} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endforeach()
