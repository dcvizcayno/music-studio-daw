# Test-only VST3 instrument built with JUCE. Not shipped; used to test VST3 hosting in CI.
juce_add_plugin(MSTestSineVST3
    PRODUCT_NAME "MS Test Sine VST3"
    COMPANY_NAME "Music Studio Tests"
    BUNDLE_ID "com.musicstudio.test.sinevst3"
    PLUGIN_MANUFACTURER_CODE Mstu
    PLUGIN_CODE Mts3
    FORMATS VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_AUTO_MANIFEST TRUE)

target_sources(MSTestSineVST3 PRIVATE Vst3TestSynth.cpp)
target_compile_definitions(MSTestSineVST3 PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(MSTestSineVST3 PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    PUBLIC
    juce::juce_recommended_config_flags)
