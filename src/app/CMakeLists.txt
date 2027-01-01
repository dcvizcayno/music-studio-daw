# Song file format (JSON), separate so tests can use it without the GUI.
add_library(ms_songfile STATIC ProjectFile.cpp ProjectPackages.cpp SessionRecovery.cpp MidiImport.cpp MidiExport.cpp ChordLibrary.cpp ArticulationMapFile.cpp DrummerFile.cpp)
target_include_directories(ms_songfile PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_songfile PUBLIC ms_model ms_core ms_juce)
ms_enable_warnings(ms_songfile)

# Per-user Setup settings (app.settings keys, folders) and stored credentials (audit H8),
# separate so tests can use them.
add_library(ms_setup STATIC SetupSettings.cpp Secrets.cpp TranslatePreferences.cpp)
target_include_directories(ms_setup PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_setup PUBLIC ms_core ms_dsp ms_juce)
if(WIN32)
    target_link_libraries(ms_setup PRIVATE crypt32)   # DPAPI
endif()
ms_enable_warnings(ms_setup)

# Named Co-Producer AI connection profiles, v1->v2 migration & secret storage (ADR-0168).
add_library(ms_assistant_store STATIC AssistantConnectionsStore.cpp)
target_include_directories(ms_assistant_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_assistant_store PUBLIC ms_assistant ms_setup ms_juce)
ms_enable_warnings(ms_assistant_store)

# Offline export (formats, stems, normalizing, Release Check), separate so tests can use it.
add_library(ms_export STATIC Export.cpp PdfWriter.cpp MixAnalysis.cpp MasterAnalysis.cpp FrequencyAnalysis.cpp VocalRiderOffline.cpp VocalHarmonyService.cpp DawProjectExchange.cpp PlayableInstrument.cpp)
target_include_directories(ms_export PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_export PUBLIC ms_engine_juce ms_audioedit ms_dsp ms_model ms_core ms_juce)
ms_enable_warnings(ms_export)

# The co-producer's analysis tools (ADR-0048): measurements of rendered audio as tool results.
add_library(ms_analysis_tools STATIC AnalysisTools.cpp)
target_include_directories(ms_analysis_tools PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_analysis_tools PUBLIC ms_export ms_assistant ms_model ms_core ms_juce)
ms_enable_warnings(ms_analysis_tools)

# Video frames, thumbnails and probing through the user's FFmpeg tools (ADR-0051).
add_library(ms_video STATIC Video.cpp)
target_include_directories(ms_video PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_video PUBLIC ms_core ms_juce)
ms_enable_warnings(ms_video)

# Audio clip editor operations (delete, crop, fades, normalize, reverse, paste), separate so tests can use them.
add_library(ms_audioedit STATIC AudioEdit.cpp)
target_include_directories(ms_audioedit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_audioedit PUBLIC ms_dsp ms_model ms_core ms_juce)
ms_enable_warnings(ms_audioedit)

# Keyboard layouts: FL Studio keys and the classic set (ADR-0064), separate so tests can use them.
add_library(ms_keys STATIC KeyMap.cpp)
target_include_directories(ms_keys PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_keys PUBLIC ms_juce)
ms_enable_warnings(ms_keys)

# Browser logic: search language, starred items and tags, plugin presets (ADR-0066), separate so tests can use it.
add_library(ms_browser STATIC BrowserLibrary.cpp)
target_include_directories(ms_browser PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_browser PUBLIC ms_juce)
ms_enable_warnings(ms_browser)

# Built-in guides (ADR-0077): JSON files read by the guide panel; separate so tests can read them.
juce_add_binary_data(ms_guide_data
    HEADER_NAME GuideData.h
    NAMESPACE GuideData
    SOURCES
        ${PROJECT_SOURCE_DIR}/resources/guides/mastering.json
        ${PROJECT_SOURCE_DIR}/resources/guides/recording.json
        ${PROJECT_SOURCE_DIR}/resources/guides/stage.json
        ${PROJECT_SOURCE_DIR}/resources/guides/frequency.json
        ${PROJECT_SOURCE_DIR}/resources/guides/synth.json
        ${PROJECT_SOURCE_DIR}/resources/guides/beat.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-britie.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-machinist.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-boss.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-fab-pi.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-soother.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-lovendor.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-air.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-clarair.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-space-reverb.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-delay.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-chorus.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-doubler.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-flanger.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-tremolo.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-phaser.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-saturator.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-soft-clipper.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-tape.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-pitch-shifter.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-amp.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-de-esser.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-denoise.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-vocal-rider.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-eq.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-compressor.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-utility.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-reverb.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-tuner.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-tone-eq.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-studio-eq.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-spectral-delay.json
        ${PROJECT_SOURCE_DIR}/resources/guides/mr-vocal-pitchtune.json)
add_library(ms_guides STATIC GuideLibrary.cpp)
target_include_directories(ms_guides PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_guides PUBLIC ms_model ms_juce PRIVATE ms_guide_data)
ms_enable_warnings(ms_guides)

# Signal chains (ADR-0093) and Stage templates (ADR-0094) on disk; separate so tests can use them.
juce_add_binary_data(ms_chain_data
    HEADER_NAME ChainData.h
    NAMESPACE ChainData
    SOURCES ${PROJECT_SOURCE_DIR}/resources/chains/signal_chains.json
            ${PROJECT_SOURCE_DIR}/resources/chains/shipped_chains.json
            ${PROJECT_SOURCE_DIR}/resources/chains/factory_chains.json)
add_library(ms_chains STATIC SignalChainFile.cpp StageTemplates.cpp SampleLibraryFile.cpp EffectPresets.cpp)
target_include_directories(ms_chains PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_chains PUBLIC ms_model ms_dsp ms_juce PRIVATE ms_chain_data)
ms_enable_warnings(ms_chains)

# The owner's 48 instrument icons (ADR-0097), colour stripped; drawn in each family's colour.
file(GLOB MS_INSTRUMENT_ICONS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/resources/icons/instruments/*.svg)
juce_add_binary_data(ms_icon_data
    HEADER_NAME InstrumentIconData.h
    NAMESPACE InstrumentIconData
    SOURCES ${MS_INSTRUMENT_ICONS})

juce_add_binary_data(ms_app_fonts
    HEADER_NAME BinaryData.h
    NAMESPACE BinaryData
    SOURCES
        ${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Regular.ttf
        ${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Medium.ttf
        ${PROJECT_SOURCE_DIR}/resources/fonts/Inter-SemiBold.ttf
        ${PROJECT_SOURCE_DIR}/resources/fonts/JetBrainsMono-Medium.ttf
        ${PROJECT_SOURCE_DIR}/resources/fonts/InstrumentSerif-Regular.ttf
        ${PROJECT_SOURCE_DIR}/resources/fonts/Bravura.otf)

# Build identity (FIX-01 / ADR-0169): product version from root CMakeLists.txt + CI run number/attempt +
# Git short revision refreshed on incremental local builds (works in source archives without .git too).
set(MS_BUILD_ID "" CACHE STRING "Build identity (short Git commit); empty queries Git HEAD on each build")
set(MS_BUILD_NUMBER "0" CACHE STRING "CI build number (GITHUB_RUN_NUMBER); 0 for local builds")
set(MS_BUILD_ATTEMPT "0" CACHE STRING "CI run attempt (GITHUB_RUN_ATTEMPT); 0 for local builds")
set(MS_BUILD_KIND "" CACHE STRING "Build type (CI, Release, or Local)")
set(MS_MERGE_COMMIT "" CACHE STRING "Distinct merge-test commit when CI checks out a PR merge ref")

set(_ms_build_id_cpp "${CMAKE_CURRENT_BINARY_DIR}/BuildId.cpp")
set(_ms_gen_build_id_cmd
    ${CMAKE_COMMAND}
    "-DOUTPUT_FILE=${_ms_build_id_cpp}"
    "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DVERSION_STRING=${PROJECT_VERSION}"
    "-DMS_BUILD_ID=${MS_BUILD_ID}"
    "-DMS_BUILD_NUMBER=${MS_BUILD_NUMBER}"
    "-DMS_BUILD_ATTEMPT=${MS_BUILD_ATTEMPT}"
    "-DMS_BUILD_KIND=${MS_BUILD_KIND}"
    "-DMS_MERGE_COMMIT=${MS_MERGE_COMMIT}"
    -P "${PROJECT_SOURCE_DIR}/cmake/GenerateBuildId.cmake")
execute_process(COMMAND ${_ms_gen_build_id_cmd} RESULT_VARIABLE _ms_gen_rc)
if(NOT _ms_gen_rc EQUAL 0)
    message(FATAL_ERROR "GenerateBuildId.cmake failed")
endif()
add_custom_target(ms_generate_build_id ALL COMMAND ${_ms_gen_build_id_cmd} COMMENT "Checking build identity")

add_library(ms_build_info STATIC BuildInfo.cpp "${_ms_build_id_cpp}")
add_dependencies(ms_build_info ms_generate_build_id)
target_include_directories(ms_build_info PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_build_info PUBLIC ms_juce)
ms_enable_warnings(ms_build_info)

# Shared Add Effect call-out picker (ADR-0042, ADR-0167), linked by MusicStudio and its UI regression tests.
add_library(ms_effect_picker STATIC Theme.cpp ItemTips.cpp views/EffectPicker.cpp)
target_include_directories(ms_effect_picker PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_effect_picker PUBLIC ms_dsp ms_engine_juce ms_model ms_juce PRIVATE ms_app_fonts)
ms_enable_warnings(ms_effect_picker)

# Central External JSON Theme Manager service (ADR-0195), separate so tests can link it directly.
add_library(ms_theme_manager STATIC ThemeManager.cpp ui/TablerIcons.cpp)
target_include_directories(ms_theme_manager PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_theme_manager PUBLIC ms_effect_picker ms_setup ms_model ms_juce)
ms_enable_warnings(ms_theme_manager)

# Theme Manager UI (LooksView + ImportReviewDialog, ADR-0196), linked by MusicStudio and headless tests.
add_library(ms_looks_ui STATIC views/LooksView.cpp ui/Widgets.cpp ui/InstrumentIcons.cpp)
target_include_directories(ms_looks_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_looks_ui PUBLIC ms_theme_manager ms_setup ms_model ms_juce PRIVATE ms_icon_data)
ms_enable_warnings(ms_looks_ui)

# Shared Co-Producer AI Connections editor (ADR-0168), linked by MusicStudio and headless UI tests.
add_library(ms_ai_connections_ui STATIC views/AiConnectionsDialog.cpp)
target_include_directories(ms_ai_connections_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ms_ai_connections_ui PUBLIC ms_assistant_store ms_effect_picker ms_juce)
ms_enable_warnings(ms_ai_connections_ui)

juce_add_gui_app(MusicStudio
    PRODUCT_NAME "Music Studio"
    COMPANY_NAME "Danyel OZ"
    BUNDLE_ID "com.danyeloz.musicstudio"
    VERSION ${PROJECT_VERSION}
    ICON_BIG "${PROJECT_SOURCE_DIR}/resources/icon/MusicStudio.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Mr Music Studio records audio from your inputs only when you press Record.")

target_sources(MusicStudio PRIVATE
    Main.cpp
    AppLog.cpp
    MainComponent.cpp
    Studio.cpp
    StudioWorkflows.cpp
    StudioLaunch.cpp
    StudioProject.cpp
    StudioChains.cpp
    TranslationAnalysis.cpp
    ui/LookAndFeel.cpp
    ui/PluginChrome.cpp
    views/ViewUtils.cpp
    views/FloatingStrip.cpp
    views/ThirdPartyPluginsPage.cpp
    views/TempoImportDialog.cpp
    views/GroupDialog.cpp
    views/ArrangementView.cpp
    views/AssistantPanel.cpp
    views/AudioEditorView.cpp
    views/BrowserPanel.cpp
    views/CommandPaletteDialog.cpp
    views/PluginPicker.cpp
    views/EffectEditor.cpp
    views/MrAmpView.cpp
    views/MrAutoPitchView.cpp
    views/MrComperoView.cpp
    views/MrCompressorView.cpp
    views/VocalPitchEditorView.cpp
    views/PlayableInstrumentView.cpp
    views/VocalHarmonyView.cpp
    views/MrDenoiseView.cpp
    views/MrDiodeCrushView.cpp
    views/MrDoublerView.cpp
    views/MrEchoDelayView.cpp
    views/MrEqView.cpp
    views/MrFlangerView.cpp
    views/MrGlueView.cpp
    views/MrLimiterView.cpp
    views/MrMuCompView.cpp
    views/MrBritieView.cpp
    views/MrMachinistView.cpp
    views/MrBossView.cpp
    views/MrLovendorView.cpp
    views/AirControls.cpp
    views/MrAirView.cpp
    views/MrClarAirView.cpp
    views/MrFabPiView.cpp
    views/MrSootherView.cpp
    views/MrMultiCompView.cpp
    views/MrOssView.cpp
    views/MrPoorManTecView.cpp
    views/MrReverbView.cpp
    views/MrSolidEqView.cpp
    views/MrTapeView.cpp
    views/MrToneEqView.cpp
    views/MrToneShaperView.cpp
    views/MrTremoloView.cpp
    views/MrTunerView.cpp
    views/MrUtilityView.cpp
    views/MrVocalRiderView.cpp
    views/StudioEqView.cpp
    views/InstrumentPicker.cpp
    views/DawProjectExportDialog.cpp
    views/ExportDialog.cpp
    views/ControlRoomDialog.cpp
    views/PhaseAlignDialog.cpp
    views/RetrospectiveRecordDialog.cpp
    views/VocalAlignDialog.cpp
    views/SongInfoDialog.cpp
    views/MidiImportDialog.cpp
    views/MidiMergeDialog.cpp
    views/AutomationUi.cpp
    views/ChannelPanel.cpp
    views/MixerView.cpp
    views/PatternView.cpp
    views/PianoRollView.cpp
    views/PianoRollTools.cpp
    views/PianoRollNoteControls.cpp
    views/FretboardView.cpp
    views/TabEditor.cpp
    views/RhythmStarterView.cpp
    views/LoudnessPanel.cpp
    views/LooperView.cpp
    views/LaunchView.cpp
    views/ChordEditing.cpp
    views/ChordLane.cpp
    views/KeyPanel.cpp
    views/AutomationClipEditor.cpp
    views/LyricsLane.cpp
    views/GuidePanel.cpp
    views/LiveLoudnessCard.cpp
    views/MasterView.cpp
    views/MrTranslatePanel.cpp
    views/StageView.cpp
    views/FrequencyView.cpp
    views/ChainSwitchPanel.cpp
    views/ChainsView.cpp
    views/GrooveView.cpp
    views/EffectPresetView.cpp
    views/SynthEditor.cpp
    views/ChordsView.cpp
    views/RoutingView.cpp
    views/VideoViews.cpp
    views/ScoreView.cpp
    views/SetupWindow.cpp
    views/ShortcutsPage.cpp
    views/TakesView.cpp
    views/TransportBar.cpp
    views/MrSpectralDelayView.cpp
    views/MrGranularView.cpp
    views/PluckedStringEditor.cpp
    views/MrInstrumentEditor.cpp
    views/MrDrummerView.cpp)

target_include_directories(MusicStudio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(MusicStudio PRIVATE ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_ai_connections_ui ms_assistant_store ms_engine_juce ms_assistant ms_analysis_tools ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys ms_browser ms_guides ms_chains ms_model ms_juce ms_app_fonts ms_icon_data)
target_compile_definitions(MusicStudio PRIVATE MS_VERSION_STRING="${PROJECT_VERSION}")

# Linux: carry the C++ runtime inside the binary, so the AppImage runs on distributions
# with an older libstdc++ than the build machine (glibc is still the build machine's).
if(UNIX AND NOT APPLE)
    target_link_options(MusicStudio PRIVATE -static-libstdc++ -static-libgcc)
endif()
if(MSVC)
    # Match Linux/macOS 8 MB main-thread stack so --screenshots and deep UI scenes never overflow Windows' 1 MB default.
    target_link_options(MusicStudio PRIVATE /STACK:8388608)
endif()

ms_enable_warnings(MusicStudio)

# Licence texts go next to the app (inside the bundle on macOS) so every build carries them:
# our AGPLv3 licence, the third-party notices, and the licence texts our dependencies require.
if(APPLE)
    set(_ms_licences_dir "$<TARGET_BUNDLE_CONTENT_DIR:MusicStudio>/Resources/Licences")
else()
    set(_ms_licences_dir "$<TARGET_FILE_DIR:MusicStudio>/Licences")
endif()
set(_ms_licence_copies
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/LICENSE" "${_ms_licences_dir}/LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${_ms_licences_dir}/THIRD_PARTY_NOTICES.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${juce_SOURCE_DIR}/LICENSE.md" "${_ms_licences_dir}/JUCE-LICENSE.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${juce_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt" "${_ms_licences_dir}/VST3-SDK-LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${clap_SOURCE_DIR}/LICENSE" "${_ms_licences_dir}/CLAP-LICENSE.txt")
if(MS_ASIO_LICENSE_FILE)
    list(APPEND _ms_licence_copies
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MS_ASIO_LICENSE_FILE}" "${_ms_licences_dir}/ASIO-SDK-LICENSE.txt")
endif()
foreach(_ms_font Inter JetBrainsMono InstrumentSerif Bravura)
    list(APPEND _ms_licence_copies
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/resources/fonts/${_ms_font}-OFL.txt" "${_ms_licences_dir}/${_ms_font}-OFL.txt")
endforeach()
add_custom_command(TARGET MusicStudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_ms_licences_dir}"
    ${_ms_licence_copies}
    VERBATIM)

# The General MIDI SoundFont goes next to the app (inside the bundle on macOS).
if(MS_GM_SOUNDFONT)
    if(APPLE)
        set(_ms_sounds_dir "$<TARGET_BUNDLE_CONTENT_DIR:MusicStudio>/Resources/Sounds")
    else()
        set(_ms_sounds_dir "$<TARGET_FILE_DIR:MusicStudio>/Sounds")
    endif()
    add_custom_command(TARGET MusicStudio POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_ms_sounds_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MS_GM_SOUNDFONT}" "${_ms_sounds_dir}/GeneralUser-GS.sf2"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/third_party/generaluser-gs/LICENSE.txt" "${_ms_sounds_dir}/GeneralUser-GS-LICENSE.txt"
        VERBATIM)
endif()
