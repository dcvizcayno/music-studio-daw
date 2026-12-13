# ms_engine_juce: Phase 0 implementation of ms::engine::AudioEngine on JUCE audio devices.
# Expected to be replaced or wrapped by the Tracktion Engine adapter (ADR-0002, spike 3).
add_library(ms_engine_juce STATIC
    src/EngineProcessor.cpp
    src/UmpDecoder.cpp
    src/JuceAudioEngine.cpp
    src/plugins/ClapPluginHost.cpp
    src/plugins/JucePluginHost.cpp
    src/plugins/PluginCatalog.cpp
    src/plugins/PluginLoader.cpp
    src/project/BuiltInInstruments.cpp
    src/project/ProjectPlayer.cpp
    src/project/SamplerInstrument.cpp
    src/project/SoundFontInstrument.cpp
    src/project/TrackFreeze.cpp)

target_include_directories(ms_engine_juce PUBLIC include PRIVATE ${PROJECT_SOURCE_DIR}/third_party/tinysoundfont)
target_link_libraries(ms_engine_juce PUBLIC ms_engine_api ms_core ms_model ms_dsp ms_juce PRIVATE clap)

ms_enable_warnings(ms_engine_juce)
