include(Catch)

# Pure core tests: no JUCE, fast.
add_executable(ms_core_tests
    core/TimeTests.cpp
    core/PathsTests.cpp
    core/RoundTripDetectorTests.cpp)
target_link_libraries(ms_core_tests PRIVATE ms_core Catch2::Catch2WithMain)
catch_discover_tests(ms_core_tests)

# Engine tests: drive EngineProcessor offline, no audio device required (runs in CI).
add_executable(ms_engine_tests
    engine/EngineProcessorTests.cpp)
target_link_libraries(ms_engine_tests PRIVATE ms_engine_juce Catch2::Catch2WithMain)
catch_discover_tests(ms_engine_tests)

