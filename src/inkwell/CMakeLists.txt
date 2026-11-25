# INKWELL game core: pure C11, no target headers, strict warnings. Uses the shared framebuffer and sound types of src/game.
add_library(inkwell_game STATIC inkwell.c iw_stages.c iw_render.c iw_sfx.c iw_demo.c)
target_include_directories(inkwell_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(inkwell_game PUBLIC inkpulse_game)
set_target_properties(inkwell_game PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(inkwell_game PRIVATE -Wall -Wextra -Werror -Wshadow -Wdouble-promotion)
endif()
