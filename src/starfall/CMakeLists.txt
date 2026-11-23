# STARFALL game core: pure C11, no target headers, strict warnings. Uses the shared framebuffer and sound types of src/game.
add_library(starfall_game STATIC starfall.c sf_render.c sf_sfx.c sf_demo.c)
target_include_directories(starfall_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(starfall_game PUBLIC inkpulse_game)
set_target_properties(starfall_game PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(starfall_game PRIVATE -Wall -Wextra -Werror -Wshadow -Wdouble-promotion)
endif()
