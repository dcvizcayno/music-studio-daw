# Mr. Vocal Studio Desktop Edition (Standalone + VST3/AUv2)
# Cleanly isolated from ms_juce (no JUCE_PLUGINHOST_* or forced JUCE_STANDALONE_APPLICATION in plugins).

option(MS_LTO "Link-time optimisation in Release builds" ON)

set(MS_BUILD_ID "" CACHE STRING "Build identity (short Git commit); empty queries Git HEAD on each build")
set(MS_BUILD_NUMBER "0" CACHE STRING "CI build number (GITHUB_RUN_NUMBER); 0 for local builds")
set(MS_BUILD_ATTEMPT "0" CACHE STRING "CI run attempt (GITHUB_RUN_ATTEMPT); 0 for local builds")
set(MS_BUILD_KIND "" CACHE STRING "Build type (CI, Release, or Local)")
set(MS_MERGE_COMMIT "" CACHE STRING "Distinct merge-test commit when CI checks out a PR merge ref")

set(_mvs_build_id_cpp "${CMAKE_CURRENT_BINARY_DIR}/MvsBuildId.cpp")
set(_mvs_gen_build_id_cmd
    ${CMAKE_COMMAND}
    "-DOUTPUT_FILE=${_mvs_build_id_cpp}"
    "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DVERSION_STRING=${MVS_DESKTOP_VERSION}"
    "-DMS_BUILD_ID=${MS_BUILD_ID}"
    "-DMS_BUILD_NUMBER=${MS_BUILD_NUMBER}"
    "-DMS_BUILD_ATTEMPT=${MS_BUILD_ATTEMPT}"
    "-DMS_BUILD_KIND=${MS_BUILD_KIND}"
    "-DMS_MERGE_COMMIT=${MS_MERGE_COMMIT}"
    -P "${PROJECT_SOURCE_DIR}/cmake/GenerateMvsBuildId.cmake")

execute_process(COMMAND ${_mvs_gen_build_id_cmd})

add_custom_target(mvs_build_id ALL
    COMMAND ${_mvs_gen_build_id_cmd}
    BYPRODUCTS "${_mvs_build_id_cpp}"
    COMMENT "Refreshing Mr. Vocal Studio build identity")

# ==============================================================================
# mvs_core: Pure C++20, NO JUCE, PIC enabled (linked by both Plugin & Standalone)
# ==============================================================================
add_library(mvs_core STATIC
    core/MvsProductInfo.h
    core/MvsProductInfo.cpp
    core/MvsPresetFormat.h
    core/MvsPresetFormat.cpp
    core/MvsSessionFormat.h
    core/MvsSessionFormat.cpp
    core/MvsHostBridge.h
    core/MvsAnalysisWorker.h
    core/MvsAnalysisWorker.cpp
    "${_mvs_build_id_cpp}")

add_dependencies(mvs_core mvs_build_id)

target_include_directories(mvs_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core")
target_link_libraries(mvs_core PUBLIC ms_dsp ms_model ms_core)
target_compile_features(mvs_core PUBLIC cxx_std_20)
set_target_properties(mvs_core PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
ms_enable_warnings(mvs_core)

# ==============================================================================
# mvs_resources: Self-contained fonts & guide JSON embedded via JUCE BinaryData
# ==============================================================================
juce_add_binary_data(mvs_resources
    HEADER_NAME MvsBinaryData.h
    NAMESPACE MvsBinaryData
    SOURCES
        "${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Regular.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Medium.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Inter-SemiBold.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/JetBrainsMono-Medium.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/InstrumentSerif-Regular.ttf"
        "${PROJECT_SOURCE_DIR}/resources/guides/mr-vocal-studio.json")

set_target_properties(mvs_resources PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

# Shared JUCE UI sources compiled directly into each JUCE target (zero duplicate JUCE symbols)
set(MVS_EDITOR_SOURCES
    editor/MvsTheme.h
    editor/MvsTheme.cpp
    editor/MvsEditorComponent.h
    editor/MvsEditorComponent.cpp)

# ==============================================================================
# MrVocalStudioPlugin: VST3 (Win/macOS/Linux) + AUv2 (macOS)
# ==============================================================================
if(APPLE)
    set(_mvs_plugin_formats VST3 AU)
else()
    set(_mvs_plugin_formats VST3)
endif()

juce_add_plugin(MrVocalStudioPlugin
    VERSION "${MVS_DESKTOP_VERSION}"
    COMPANY_NAME "Danyel OZ"
    COMPANY_COPYRIGHT "Copyright (c) Danyel OZ"
    COMPANY_WEBSITE "https://github.com/dcvizcayno/music-studio-daw"
    PRODUCT_NAME "Mr. Vocal Studio"
    BUNDLE_ID "com.danyeloz.mrvocalstudio.vst3"
    AU_BUNDLE_ID "com.danyeloz.mrvocalstudio.au"
    PLUGIN_MANUFACTURER_CODE Dnoz
    PLUGIN_CODE Mvst
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Vocal
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    FORMATS ${_mvs_plugin_formats})

target_sources(MrVocalStudioPlugin PRIVATE
    ${MVS_EDITOR_SOURCES}
    plugin/MvsPluginProcessor.h
    plugin/MvsPluginProcessor.cpp
    plugin/MvsPluginEditor.h
    plugin/MvsPluginEditor.cpp)

target_include_directories(MrVocalStudioPlugin PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/editor"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugin")

target_compile_definitions(MrVocalStudioPlugin PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(MrVocalStudioPlugin
    PRIVATE
        mvs_core
        mvs_resources
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_gui_extra
        juce::juce_gui_basics
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

if(MS_LTO)
    target_link_libraries(MrVocalStudioPlugin PRIVATE juce::juce_recommended_lto_flags)
endif()

ms_enable_warnings(MrVocalStudioPlugin)

# ==============================================================================
# MrVocalStudioApp: Dedicated Standalone Vocal Recorder & Studio
# ==============================================================================
juce_add_gui_app(MrVocalStudioApp
    VERSION "${MVS_DESKTOP_VERSION}"
    COMPANY_NAME "Danyel OZ"
    COMPANY_COPYRIGHT "Copyright (c) Danyel OZ"
    COMPANY_WEBSITE "https://github.com/dcvizcayno/music-studio-daw"
    PRODUCT_NAME "Mr. Vocal Studio"
    BUNDLE_ID "com.danyeloz.mrvocalstudio"
    ICON_BIG "${PROJECT_SOURCE_DIR}/resources/icon/MusicStudio.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Mr. Vocal Studio records audio from your microphone or interface only when you arm and press Record.")

target_sources(MrVocalStudioApp PRIVATE
    ${MVS_EDITOR_SOURCES}
    standalone/MvsStandaloneEngine.h
    standalone/MvsStandaloneEngine.cpp
    standalone/MvsMainWindow.h
    standalone/MvsMainWindow.cpp
    standalone/MvsMain.cpp)

target_include_directories(MrVocalStudioApp PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/editor"
    "${CMAKE_CURRENT_SOURCE_DIR}/standalone")

target_compile_definitions(MrVocalStudioApp PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_STANDALONE_APPLICATION=1
    $<IF:$<BOOL:${MS_ASIO_INCLUDE_DIR}>,JUCE_ASIO=1,JUCE_ASIO=0>
    $<$<BOOL:${MS_ASIO_INCLUDE_DIR}>:JUCE_ASIO_USE_EXTERNAL_SDK=1>
    $<$<PLATFORM_ID:Linux>:JUCE_JACK=1>
    $<$<PLATFORM_ID:Linux>:JUCE_ALSA=1>)

if(MS_ASIO_INCLUDE_DIR)
    target_include_directories(MrVocalStudioApp PRIVATE "${MS_ASIO_INCLUDE_DIR}")
endif()

target_link_libraries(MrVocalStudioApp
    PRIVATE
        mvs_core
        mvs_resources
        juce::juce_audio_utils
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_gui_extra
        juce::juce_gui_basics
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

if(MS_LTO)
    target_link_libraries(MrVocalStudioApp PRIVATE juce::juce_recommended_lto_flags)
endif()

ms_enable_warnings(MrVocalStudioApp)
