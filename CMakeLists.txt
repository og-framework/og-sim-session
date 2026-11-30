# SPDX-License-Identifier: MPL-2.0
# README.md

cmake_minimum_required(VERSION 3.20)
project(OGSimSessionRepository CXX)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    if(MSVC)
        add_compile_options(/Zc:preprocessor /utf-8)
    endif()
    add_compile_definitions(OG_STANDALONE_BUILD)
    enable_testing()
endif()

add_subdirectory(og-sim-net)
add_subdirectory(og-sim-session)
add_subdirectory(og-sim-host)
