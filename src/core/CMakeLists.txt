# ms_core: pure C++20, no JUCE and no platform APIs. Must stay real-time friendly.
add_library(ms_core STATIC
    src/CallbackStats.cpp
    src/RoundTripDetector.cpp)

target_include_directories(ms_core PUBLIC include)
target_compile_features(ms_core PUBLIC cxx_std_20)
set_target_properties(ms_core PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

ms_enable_warnings(ms_core)
