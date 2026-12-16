include(Catch)

# Pure core tests: no JUCE, fast.
add_executable(ms_core_tests
    core/TimeTests.cpp
    core/PathsTests.cpp
    core/RoundTripDetectorTests.cpp)
target_link_libraries(ms_core_tests PRIVATE ms_core Catch2::Catch2WithMain)
catch_discover_tests(ms_core_tests)

add_executable(ms_model_tests
    model/ProjectTests.cpp
    model/RecordingTests.cpp
    model/TakesTests.cpp
    model/ControlsTests.cpp
    model/GeneralMidiTests.cpp
    model/NotationTests.cpp
    model/AnalysisTests.cpp
    model/EditingTests.cpp
    model/NoteToolsTests.cpp
    model/LooperModelTests.cpp
    model/AutomationTests.cpp
    model/AutomationClipsTests.cpp
    model/LaunchTests.cpp
    model/RoutingTests.cpp
    model/TrackGroupsTests.cpp
    model/SongInfoTests.cpp
    model/ScalesTests.cpp
    model/PatternsTests.cpp
    model/RackTests.cpp
    model/PianoRollToolsTests.cpp
    model/HarmonyTests.cpp
    model/HarmonyIdeasTests.cpp
    model/ArrangementsTests.cpp
    model/KeyChangeTests.cpp
    model/GrooveTests.cpp
    model/LyricsTests.cpp
    model/RolesTests.cpp
    model/MasteringTests.cpp
    model/StageTests.cpp
    model/FrequencyTests.cpp
    model/SynthTests.cpp
    model/BeatsTests.cpp
    model/SignalChainsTests.cpp
    model/SampleLibraryTests.cpp
    model/GroovesTests.cpp
    model/PaletteTests.cpp
    model/ArticulationsTests.cpp
    model/FretboardTests.cpp
    model/RhythmEngineTests.cpp
    model/SongStarterTests.cpp
    model/VocalRiderModelTests.cpp
    model/VocalHarmonyTests.cpp
    model/ThemeCodecTests.cpp)
target_link_libraries(ms_model_tests PRIVATE ms_model Catch2::Catch2WithMain)
target_compile_definitions(ms_model_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_model_tests)

if(MS_BUILD_DAW)
add_executable(ms_songfile_tests
    app/ProjectFileTests.cpp
    app/SessionRecoveryTests.cpp
    app/MidiImportTests.cpp
    app/MidiExportTests.cpp
    app/ChordLibraryTests.cpp
    app/ProjectPackagesTests.cpp
    app/GuideLibraryTests.cpp
    app/SignalChainFileTests.cpp
    app/SampleLibraryFileTests.cpp
    app/StageTemplatesTests.cpp
    app/EffectPresetsTests.cpp)
target_link_libraries(ms_songfile_tests PRIVATE ms_songfile ms_guides ms_chains ms_browser Catch2::Catch2WithMain)
catch_discover_tests(ms_songfile_tests)

# Test plugins (not shipped).
add_subdirectory(fixtures/clap-test-synth)
add_subdirectory(fixtures/clap-transport-probe)
add_subdirectory(fixtures/vst3-test-synth)

# Engine tests: drive EngineProcessor and the plugin hosts offline, no audio device needed.
add_executable(ms_engine_tests
    engine/AudioFidelityRegressionTests.cpp
    engine/EngineProcessorTests.cpp
    engine/LooperTests.cpp
    engine/MidiInputQueueTests.cpp
    engine/PluginCatalogTests.cpp
    engine/PluginHostingTests.cpp
    engine/PluginManagerTests.cpp
    engine/PluginSandboxTests.cpp
    engine/PluginTransportTests.cpp
    engine/ProjectPlayerTests.cpp
    engine/RealTimeSafetyTests.cpp
    engine/SoundFontTests.cpp
    engine/StudioSynthTests.cpp
    engine/DrumStyleTests.cpp
    engine/UmpDecoderTests.cpp)
target_link_libraries(ms_engine_tests PRIVATE ms_engine_juce clap Catch2::Catch2WithMain)
# A stand-in for the app's --probe-plugin child process.
add_executable(ms_probe_helper engine/ProbeHelper.cpp)
target_link_libraries(ms_probe_helper PRIVATE ms_engine_juce)
add_dependencies(ms_engine_tests ms_clap_test_synth ms_clap_transport_probe MSTestSineVST3_VST3 ms_probe_helper)
target_compile_definitions(ms_engine_tests PRIVATE
    MS_TEST_CLAP_PLUGIN="$<TARGET_FILE:ms_clap_test_synth>"
    MS_TEST_CLAP_TRANSPORT_PROBE="$<TARGET_FILE:ms_clap_transport_probe>"
    MS_PROBE_HELPER="$<TARGET_FILE:ms_probe_helper>"
    MS_TEST_VST3_PLUGIN="$<GENEX_EVAL:$<TARGET_PROPERTY:MSTestSineVST3_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
if(MS_GM_SOUNDFONT)
    target_compile_definitions(ms_engine_tests PRIVATE MS_TEST_SOUNDFONT="${MS_GM_SOUNDFONT}")
endif()
catch_discover_tests(ms_engine_tests)

add_executable(ms_assistant_tests
    assistant/AssistantTests.cpp
    assistant/MixToolsTests.cpp
    assistant/GeminiClientTests.cpp
    assistant/LocalModelTests.cpp)
target_link_libraries(ms_assistant_tests PRIVATE ms_assistant Catch2::Catch2WithMain)
catch_discover_tests(ms_assistant_tests)
endif()

add_executable(ms_dsp_tests
    dsp/ChannelStripTests.cpp
    dsp/ControlRoomTests.cpp
    dsp/DspTests.cpp
    dsp/FactoryPresetBanksTests.cpp
    dsp/InterpolationTests.cpp
    dsp/MrAmpTests.cpp
    dsp/MrAutoPitchTests.cpp
    dsp/MrDenoiseTests.cpp
    dsp/MrDoublerTests.cpp
    dsp/MrFlangerTests.cpp
    dsp/MrGlueTests.cpp
    dsp/MrMuCompTests.cpp
    dsp/MrDiodeCrushTests.cpp
    dsp/MrComperoTests.cpp
    dsp/MrBritieTests.cpp
    dsp/MrBossTests.cpp
    dsp/MrFabPiTests.cpp
    dsp/MrSootherTests.cpp
    dsp/MrVocalStudioTests.cpp
    dsp/MrMachinistTests.cpp
    dsp/MrOssTests.cpp
    dsp/MrMultiCompTests.cpp
    dsp/MrPoorManTecTests.cpp
    dsp/MrSolidEqTests.cpp
    dsp/MrTapeTests.cpp
    dsp/MrToneEqTests.cpp
    dsp/MrToneShaperTests.cpp
    dsp/MrTremoloTests.cpp
    dsp/MrTunerTests.cpp
    dsp/MrUtilityTests.cpp
    dsp/VocalPitchEditorTests.cpp
    dsp/VocalRiderTests.cpp
    dsp/SpectralRepairTests.cpp
    dsp/DeReverbTests.cpp
    dsp/MouthRepairTests.cpp
    dsp/StudioEqTests.cpp
    dsp/StudioEqPresetsTests.cpp
    dsp/AudioLogTests.cpp
    dsp/CompAnalysisTests.cpp
    dsp/PhaseAlignTests.cpp
    dsp/VocalAlignTests.cpp
    dsp/PolyTimeStretchTests.cpp
    dsp/TempoDetectTests.cpp
    dsp/DynamicsTests.cpp
    dsp/SpaceTests.cpp
    dsp/SingleCycleScopeTests.cpp
    dsp/MrSpectralDelayTests.cpp
    dsp/MrGranularTests.cpp
    dsp/PluckedStringTests.cpp
    dsp/OutputGuardTests.cpp)
target_link_libraries(ms_dsp_tests PRIVATE ms_dsp Catch2::Catch2WithMain)
catch_discover_tests(ms_dsp_tests)

if(MS_BUILD_DAW)
# Export: formats, normalizing, stems and the Release Check (offline renders, no device).
add_executable(ms_export_tests app/ExportTests.cpp app/AnalysisTests.cpp app/MasterAnalysisTests.cpp app/FrequencyAnalysisTests.cpp app/VocalPitchTuneTests.cpp app/VocalRiderEndToEndTests.cpp app/VocalHarmonyServiceTests.cpp app/DawProjectExchangeTests.cpp app/PlayableInstrumentTests.cpp)
target_link_libraries(ms_export_tests PRIVATE ms_export ms_analysis_tools ms_songfile ms_audioedit Catch2::Catch2WithMain)
catch_discover_tests(ms_export_tests)

# Video through the user's FFmpeg (skipped where FFmpeg is not installed), and the song's video key.
add_executable(ms_video_tests app/VideoTests.cpp)
target_link_libraries(ms_video_tests PRIVATE ms_video ms_songfile Catch2::Catch2WithMain)
catch_discover_tests(ms_video_tests)

# Setup settings: folders, buffer readouts, wireless device warning; stored credentials (audit H8).
add_executable(ms_setup_tests app/SetupSettingsTests.cpp app/SecretsTests.cpp)
target_link_libraries(ms_setup_tests PRIVATE ms_setup Catch2::Catch2WithMain)
catch_discover_tests(ms_setup_tests)

# Keyboard layouts (ADR-0064): no clashes, FL keys where the manual puts them.
add_executable(ms_keys_tests app/KeyMapTests.cpp)
target_link_libraries(ms_keys_tests PRIVATE ms_keys Catch2::Catch2WithMain)
catch_discover_tests(ms_keys_tests)

# Browser (ADR-0066): search language, starred items and tags, presets, sample stepping.
add_executable(ms_browser_tests app/BrowserLibraryTests.cpp)
target_link_libraries(ms_browser_tests PRIVATE ms_browser Catch2::Catch2WithMain)
catch_discover_tests(ms_browser_tests)

# Audio clip editor: edits in memory, clip window maths and new files on disk.
add_executable(ms_audioedit_tests app/AudioEditTests.cpp)
target_link_libraries(ms_audioedit_tests PRIVATE ms_audioedit Catch2::Catch2WithMain)
catch_discover_tests(ms_audioedit_tests)

# Build identity, window title formatter, About diagnostics & CLI version tokens (FIX-01 / ADR-0169).
add_executable(ms_build_info_tests app/BuildInfoTests.cpp)
target_link_libraries(ms_build_info_tests PRIVATE ms_build_info Catch2::Catch2WithMain)
catch_discover_tests(ms_build_info_tests)

# Add Effect call-out picker: bounds, scrolling, policy filtering, keyboard/mouse navigation (ADR-0167).
add_executable(ms_effect_picker_tests app/EffectPickerTests.cpp)
target_link_libraries(ms_effect_picker_tests PRIVATE ms_effect_picker Catch2::Catch2WithMain)
catch_discover_tests(ms_effect_picker_tests)

# Co-Producer AI Connections: profiles, manual model IDs, mock server acceptance, race safety & UI (ADR-0168).
add_executable(ms_ai_connections_tests app/AiConnectionsTests.cpp)
target_link_libraries(ms_ai_connections_tests PRIVATE ms_ai_connections_ui ms_assistant_store ms_assistant ms_model Catch2::Catch2WithMain)
catch_discover_tests(ms_ai_connections_tests)

# External JSON Theme Manager service: migration, scale, lifecycle, recovery, live preview, publish, UI-06 (ADR-0195).
add_executable(ms_theme_manager_tests app/ThemeManagerTests.cpp)
target_link_libraries(ms_theme_manager_tests PRIVATE ms_theme_manager ms_setup ms_model Catch2::Catch2WithMain)
catch_discover_tests(ms_theme_manager_tests)

# UI Framework v5: Tabler icons, PillSwitch/Segmented/Knob, preset/A-B isolation, Mr Tape reels, UI-04/TM-10 audio renders (ADR-0195).
add_executable(ms_ui_v5_tests
    app/UiFrameworkV5Tests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp)
target_link_libraries(ms_ui_v5_tests PRIVATE ms_theme_manager ms_engine_juce ms_dsp ms_model Catch2::Catch2WithMain)
target_compile_definitions(ms_ui_v5_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_ui_v5_tests)

# Measured checks for "Test Scripts Music Studio DAW.md", one test per script case (tag [qa]).
# Video cases read fixtures from $MS_QA_VIDEO and skip without FFmpeg; MS_QA_OUT collects measurements.
add_executable(ms_qa_tests qa/QaScriptTests.cpp)
target_link_libraries(ms_qa_tests PRIVATE ms_export ms_audioedit ms_video ms_songfile Catch2::Catch2WithMain)
if(MS_GM_SOUNDFONT)
    target_compile_definitions(ms_qa_tests PRIVATE MS_TEST_SOUNDFONT="${MS_GM_SOUNDFONT}")
endif()
catch_discover_tests(ms_qa_tests)
endif()

if(MS_BUILD_VOCAL_STUDIO_DESKTOP)
    set(_mvs_dir "${PROJECT_SOURCE_DIR}/src/vocal-studio")
    add_executable(mvs_desktop_tests
        vocal-studio/MvsDesktopTests.cpp
        "${_mvs_dir}/editor/MvsTheme.cpp"
        "${_mvs_dir}/editor/MvsEditorComponent.cpp"
        "${_mvs_dir}/plugin/MvsPluginProcessor.cpp"
        "${_mvs_dir}/plugin/MvsPluginEditor.cpp"
        "${_mvs_dir}/standalone/MvsStandaloneEngine.cpp")
    target_include_directories(mvs_desktop_tests PRIVATE
        "${_mvs_dir}/core"
        "${_mvs_dir}/editor"
        "${_mvs_dir}/plugin"
        "${_mvs_dir}/standalone")
    target_compile_definitions(mvs_desktop_tests PRIVATE
        JUCE_STANDALONE_APPLICATION=0
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_ASIO=0
        MVS_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/resources/manifests/mr_vocal_studio_desktop_manifest.json")
    target_link_libraries(mvs_desktop_tests PRIVATE
        mvs_core
        mvs_resources
        ms_dsp
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_gui_extra
        juce::juce_gui_basics
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        Catch2::Catch2WithMain)
    catch_discover_tests(mvs_desktop_tests)
endif()
