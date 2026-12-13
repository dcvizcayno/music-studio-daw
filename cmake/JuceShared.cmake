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
        juce::juce_recommended_config_flags)

# Link-time optimisation (ADR-0071). JUCE recommends it for release apps, but it moves most
# of the work into every link: each test program and the app re-optimise all of JUCE again,
# and on Windows /GL objects cannot be cached. Pull requests, main builds and the local build
# scripts turn it off; tagged releases (v*) keep it on. On by default so a plain configure
# behaves as before.
option(MS_LTO "Link-time optimisation in Release builds" ON)
if(MS_LTO)
    target_link_libraries(ms_juce PUBLIC juce::juce_recommended_lto_flags)
endif()
message(STATUS "Link-time optimisation: ${MS_LTO}")

target_compile_definitions(ms_juce
    PUBLIC
        # Local-first: no web views. HTTPS exists only for the opt-in AI assistant (ADR-0008),
        # which is off until the user adds their own API key. On Linux libcurl is loaded at
        # run time, so the app still starts and works offline on systems without it.
        JUCE_WEB_BROWSER=0
        $<$<PLATFORM_ID:Linux>:JUCE_USE_CURL=1>
        $<$<PLATFORM_ID:Linux>:JUCE_LOAD_CURL_SYMBOLS_LAZILY=1>
        JUCE_STANDALONE_APPLICATION=1
        JUCE_DISPLAY_SPLASH_SCREEN=0
        # ASIO on Windows when the Steinberg SDK was fetched (ADR-0057); WASAPI and DirectSound always.
        $<IF:$<BOOL:${MS_ASIO_INCLUDE_DIR}>,JUCE_ASIO=1,JUCE_ASIO=0>
        # JUCE 8.0.11+ bundles ASIO headers; keep using the SDK we fetched (ADR-0100).
        $<$<BOOL:${MS_ASIO_INCLUDE_DIR}>:JUCE_ASIO_USE_EXTERNAL_SDK=1>
        # Plugin hosting (spike 2). CLAP is hosted by our own adapter, not JUCE.
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_LV2=1
        JUCE_PLUGINHOST_VST=0
        $<$<PLATFORM_ID:Darwin>:JUCE_PLUGINHOST_AU=1>
        $<$<PLATFORM_ID:Linux>:JUCE_JACK=1>
        $<$<PLATFORM_ID:Linux>:JUCE_ALSA=1>)

if(MS_ASIO_INCLUDE_DIR)
    target_include_directories(ms_juce PRIVATE "${MS_ASIO_INCLUDE_DIR}")
endif()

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
