# Compiles the JUCE modules we use exactly once, into a static library that the
# engine, the app and the tests all link. Linking JUCE module targets into more
# than one of our own targets would otherwise compile JUCE twice and produce
# duplicate symbols.

add_library(ms_juce STATIC)

target_link_libraries(ms_juce
    PRIVATE
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_recommended_warning_flags
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

target_compile_definitions(ms_juce
    PUBLIC
        # Local-first: no networking or web views compiled into the product.
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_LOAD_CURL_SYMBOLS_LAZILY=0
        JUCE_STANDALONE_APPLICATION=1
        JUCE_DISPLAY_SPLASH_SCREEN=0
        # ASIO stays off until the licence decision (ADR-0001); WASAPI is used on Windows.
        JUCE_ASIO=0
        # Plugin hosting (spike 2). CLAP is hosted by our own adapter, not JUCE.
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_LV2=1
        JUCE_PLUGINHOST_VST=0
        $<$<PLATFORM_ID:Darwin>:JUCE_PLUGINHOST_AU=1>
        $<$<PLATFORM_ID:Linux>:JUCE_JACK=1>
        $<$<PLATFORM_ID:Linux>:JUCE_ALSA=1>)

# Re-export the include paths and definitions that JUCE attaches to its module
# targets, so that code linking ms_juce can include <juce_*/juce_*.h>.
target_include_directories(ms_juce
    INTERFACE $<TARGET_PROPERTY:ms_juce,INCLUDE_DIRECTORIES>)
target_compile_definitions(ms_juce
    INTERFACE $<TARGET_PROPERTY:ms_juce,COMPILE_DEFINITIONS>)

set_target_properties(ms_juce PROPERTIES
    POSITION_INDEPENDENT_CODE TRUE
    VISIBILITY_INLINES_HIDDEN TRUE
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden)
