# INKPULSE game core: pure C11, no target headers, strict warnings.
add_library(inkpulse_game STATIC game.c game_render.c stages.c bg.c fb.c demo.c sfx.c tilt.c)
target_include_directories(inkpulse_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(inkpulse_game PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(inkpulse_game PRIVATE -Wall -Wextra -Werror -Wshadow -Wdouble-promotion)
endif()
