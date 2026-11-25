# PC build: driver unit tests (Unity), the game core and its tests, and the SDL3 PC frontend.
# The device build is targets/sticky (ESP-IDF). Keep this file minimal; targets live in subdirectories.
cmake_minimum_required(VERSION 3.20)
project(inkpulse C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
enable_testing()

option(INKPULSE_BUILD_PC "Build the SDL3 PC frontend (skipped if SDL3 is not found)" ON)

add_library(unity STATIC third_party/unity/unity.c)
target_include_directories(unity PUBLIC third_party/unity)

add_subdirectory(src/game)
add_subdirectory(src/starfall)
add_subdirectory(src/inkwell)
add_subdirectory(tests)
add_subdirectory(tools)
if(INKPULSE_BUILD_PC)
  add_subdirectory(targets/pc)
endif()
