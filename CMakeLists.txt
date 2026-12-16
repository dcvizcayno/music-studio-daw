cmake_minimum_required(VERSION 3.22)

# Oldest macOS the app runs on. It must be set before project(): afterwards CMake has
# already fixed it to the build machine's own version, and a Mac running anything older
# refuses to open the app ("can't be opened").
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(MusicStudio
    VERSION 0.1.0
    DESCRIPTION "Mr Music Studio DAW"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)

# Windows: link the C++ runtime statically so the app runs on a PC without the
# Visual C++ Redistributable (everything, JUCE included, is built from source here).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MS_BUILD_TESTS "Build unit and engine tests" ON)
option(MS_BUILD_DAW "Build Mr Music Studio DAW and its engine/app targets" ON)
option(MS_BUILD_VOCAL_STUDIO_DESKTOP "Build Mr. Vocal Studio Desktop Edition (Standalone + VST3/AU)" ON)
set(MVS_DESKTOP_VERSION "1.0.0" CACHE STRING "Mr. Vocal Studio Desktop Edition semantic version")

include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)

add_subdirectory(src/core)
add_subdirectory(src/model)
add_subdirectory(src/dsp)

if(MS_BUILD_DAW)
    include(cmake/JuceShared.cmake)
    include(cmake/Sounds.cmake)

    add_subdirectory(src/engine-api)
    add_subdirectory(src/engine-juce)
    add_subdirectory(src/assistant)

    # The app folder also defines ms_songfile, which the tests use.
    add_subdirectory(src/app)
endif()

if(MS_BUILD_VOCAL_STUDIO_DESKTOP)
    add_subdirectory(src/vocal-studio)
endif()

if(MS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
