# Third-party dependencies, pinned to exact versions.
# Every dependency and its licence is recorded in docs/DECISIONS.md (ADR-0003).

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# JUCE: dual AGPLv3 / commercial. Pinned to 8.0.15, the last 8.x release: it keeps the 8.x
# line of ADR-0002 and adds MIDI 2.0 (UMP) device input and output (ADR-0100).
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.15
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(JUCE)

# Steinberg ASIO SDK 2.3.4: GPLv3 (or Steinberg's proprietary licence), Windows only. Gives
# Windows users the ASIO driver type for low-latency audio interfaces (ADR-0057). Only its
# headers are compiled, into JUCE's ASIO support; the SDK is downloaded, never committed.
# Turn it off with -DMS_WITH_ASIO=OFF to build without network access to Steinberg's server.
option(MS_WITH_ASIO "Windows: build the ASIO driver type (downloads the Steinberg ASIO SDK)" ON)
set(MS_ASIO_INCLUDE_DIR "")
set(MS_ASIO_LICENSE_FILE "")
if(WIN32 AND MS_WITH_ASIO)
    FetchContent_Declare(asiosdk
        URL      https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip
        URL_HASH SHA512=57de2c0cd0df0783275987e08255abfa49da12982f9d462ac40b7f57300c36e024dcb65d100b799fb3c96a9c7c5ee86e61ceb0e68d2839324206c1629d3905ed
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(asiosdk)
    # Found wherever the archive puts it (common/ in SDK 2.3.4).
    file(GLOB_RECURSE _ms_asio_header "${asiosdk_SOURCE_DIR}/iasiodrv.h")
    if(EXISTS "${asiosdk_SOURCE_DIR}/LICENSE.txt")
        set(_ms_asio_licence "${asiosdk_SOURCE_DIR}/LICENSE.txt")
    else()
        file(GLOB_RECURSE _ms_asio_licence "${asiosdk_SOURCE_DIR}/LICENSE*.txt")
    endif()
    if(NOT _ms_asio_header)
        message(FATAL_ERROR "The ASIO SDK download has no iasiodrv.h. Build with -DMS_WITH_ASIO=OFF to skip ASIO.")
    endif()
    list(GET _ms_asio_header 0 _ms_asio_header)
    get_filename_component(MS_ASIO_INCLUDE_DIR "${_ms_asio_header}" DIRECTORY)
    if(_ms_asio_licence)
        list(GET _ms_asio_licence 0 MS_ASIO_LICENSE_FILE)
    endif()
    message(STATUS "ASIO: on (SDK headers in ${MS_ASIO_INCLUDE_DIR})")
endif()

# CLAP: MIT. Headers only; we write our own host adapter (JUCE has no CLAP hosting).
FetchContent_Declare(clap
    GIT_REPOSITORY https://github.com/free-audio/clap.git
    GIT_TAG        1.2.11
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(clap)

if(MS_BUILD_TESTS)
    # Catch2: Boost Software Licence 1.0.
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.8.1
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(Catch2)
endif()
