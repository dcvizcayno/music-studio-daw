# Third-party dependencies, pinned to exact versions.
# Every dependency and its licence is recorded in docs/DECISIONS.md (ADR-0003).

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# JUCE: dual AGPLv3 / commercial. Pinned to 8.0.9, the 8.x line that the
# Tracktion Engine release we plan to evaluate was built against (see ADR-0002).
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.9
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(JUCE)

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
