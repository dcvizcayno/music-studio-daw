# ms_engine_juce: Phase 0 implementation of ms::engine::AudioEngine on JUCE audio devices.
# Expected to be replaced or wrapped by the Tracktion Engine adapter (ADR-0002, spike 3).
add_library(ms_engine_juce STATIC
    src/EngineProcessor.cpp
    src/JuceAudioEngine.cpp)

target_include_directories(ms_engine_juce PUBLIC include)
target_link_libraries(ms_engine_juce PUBLIC ms_engine_api ms_core ms_juce)

ms_enable_warnings(ms_engine_juce)
