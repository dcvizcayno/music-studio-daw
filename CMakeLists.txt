cmake_minimum_required(VERSION 3.22)

# Oldest macOS the app runs on. It must be set before project(): afterwards CMake has
# already fixed it to the build machine's own version, and a Mac running anything older
# refuses to open the app ("can't be opened").
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(MusicStudio
    VERSION 0.0.1
    DESCRIPTION "Music Studio DAW (working title), Phase 0"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)

# Windows: link the C++ runtime statically so the app runs on a PC without the
# Visual C++ Redistributable (everything, JUCE included, is built from source here).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MS_BUILD_TESTS "Build unit and engine tests" ON)

include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)
include(cmake/JuceShared.cmake)
include(cmake/Sounds.cmake)

add_subdirectory(src/core)
add_subdirectory(src/model)
add_subdirectory(src/dsp)
add_subdirectory(src/engine-api)
add_subdirectory(src/engine-juce)
add_subdirectory(src/assistant)

# The app folder also defines ms_songfile, which the tests use.
add_subdirectory(src/app)

if(MS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
