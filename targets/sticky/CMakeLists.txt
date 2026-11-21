# Device build for the Seeed reTerminal Sticky (E1005). Activate ESP-IDF v6.1 first, then:
#   idf.py -C targets/sticky -B build-sticky build
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(sticky_breaker)
