# Design tools built with the PC build. stage_sheet: contact sheet of stages as a BMP (usage in its header).
add_executable(stage_sheet stage_sheet.c)
target_link_libraries(stage_sheet PRIVATE inkpulse_game)
set_target_properties(stage_sheet PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(stage_sheet PRIVATE -Wall -Wextra -Werror)
endif()
