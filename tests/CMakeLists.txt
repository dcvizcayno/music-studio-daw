include(Catch)

# Pure core tests: no JUCE, fast.
add_executable(ms_core_tests
    core/CallbackStatsTests.cpp
    core/TimeTests.cpp
    core/PathsTests.cpp
    core/RoundTripDetectorTests.cpp)
target_link_libraries(ms_core_tests PRIVATE ms_core Catch2::Catch2WithMain)
catch_discover_tests(ms_core_tests)

add_executable(ms_model_tests
    model/ProjectTests.cpp
    model/PadDrummerTests.cpp
    model/RecordingTests.cpp
    model/TakesTests.cpp
    model/RecordOverTests.cpp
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
    model/NoteShapeTests.cpp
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
    model/TablatureTests.cpp
    model/LyricAlignTests.cpp
    model/RhythmEngineTests.cpp
    model/SongStarterTests.cpp
    model/VocalRiderModelTests.cpp
    model/VocalHarmonyTests.cpp
    model/ThemeCodecTests.cpp
    model/MidiMergeTests.cpp
    model/MrInstrumentsModelTests.cpp)
target_link_libraries(ms_model_tests PRIVATE ms_model Catch2::Catch2WithMain)
target_compile_definitions(ms_model_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_model_tests)

add_executable(ms_songfile_tests
    app/ProjectFileTests.cpp
    app/DrummerFileTests.cpp
    app/SessionRecoveryTests.cpp
    app/MidiImportTests.cpp
    app/MidiExportTests.cpp
    app/ChordLibraryTests.cpp
    app/ProjectPackagesTests.cpp
    app/GuideLibraryTests.cpp
    app/SignalChainFileTests.cpp
    app/FactoryChainsTests.cpp
    app/SampleLibraryFileTests.cpp
    app/StageTemplatesTests.cpp
    app/EffectPresetsTests.cpp
    app/FactoryRoutingBaselineTests.cpp)
target_link_libraries(ms_songfile_tests PRIVATE ms_songfile ms_guides ms_chains ms_browser Catch2::Catch2WithMain)
target_compile_definitions(ms_songfile_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_songfile_tests)

# Test plugins (not shipped).
add_subdirectory(fixtures/clap-test-synth)
add_subdirectory(fixtures/clap-transport-probe)
add_subdirectory(fixtures/vst3-test-synth)

# Engine tests: drive EngineProcessor and the plugin hosts offline, no audio device needed.
add_executable(ms_engine_tests
    engine/AudioFidelityRegressionTests.cpp
    engine/DrummerTests.cpp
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
    engine/TranslateIsolationTests.cpp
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

add_executable(ms_dsp_tests
    dsp/ChannelStripTests.cpp
    dsp/ControlRoomTests.cpp
    dsp/DspTests.cpp
    dsp/FactoryPresetBanksTests.cpp
    dsp/InsertTapTests.cpp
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
    dsp/MrCompressorTests.cpp
    dsp/MrBritieTests.cpp
    dsp/MrBossTests.cpp
    dsp/MrFabPiTests.cpp
    dsp/MrSootherTests.cpp
    dsp/MrMachinistTests.cpp
    dsp/MrLovendorTests.cpp
    dsp/MrAirTests.cpp
    dsp/MrClarAirTests.cpp
    dsp/MrOssTests.cpp
    dsp/MrMultiCompTests.cpp
    dsp/MrPoorManTecTests.cpp
    dsp/MrSolidEqTests.cpp
    dsp/MrTapeTests.cpp
    dsp/MrEqTests.cpp
    dsp/MrToneEqTests.cpp
    dsp/MrToneShaperTests.cpp
    dsp/MrTranslateTests.cpp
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
    dsp/MrReverbTests.cpp
    dsp/SingleCycleScopeTests.cpp
    dsp/MrSpectralDelayTests.cpp
    dsp/MrGranularTests.cpp
    dsp/PluckedStringTests.cpp
    dsp/MrInstrumentEngineTests.cpp
    dsp/OutputGuardTests.cpp)
target_link_libraries(ms_dsp_tests PRIVATE ms_dsp Catch2::Catch2WithMain)
# Run wall-clock CPU budget test [a09] serially so parallel ctest workers do not distort its timing on CI runners.
catch_discover_tests(ms_dsp_tests TEST_SPEC "~[a09]")
catch_discover_tests(ms_dsp_tests TEST_SPEC "[a09]" PROPERTIES RUN_SERIAL TRUE)

# Mr Air stage 1: offline render for the listening test (not part of the app, not run by ctest).
add_executable(ms_mr_air_audition EXCLUDE_FROM_ALL dsp/MrAirAudition.cpp)
target_link_libraries(ms_mr_air_audition PRIVATE ms_dsp)

# Export: formats, normalizing, stems and the Release Check (offline renders, no device).
add_executable(ms_export_tests app/ExportTests.cpp app/SongInfoTagTests.cpp app/AnalysisTests.cpp app/MasterAnalysisTests.cpp app/FrequencyAnalysisTests.cpp app/VocalPitchTuneTests.cpp app/VocalRiderEndToEndTests.cpp app/VocalHarmonyServiceTests.cpp app/DawProjectExchangeTests.cpp app/PlayableInstrumentTests.cpp app/TranslateExportIsolationTests.cpp)
target_link_libraries(ms_export_tests PRIVATE ms_export ms_analysis_tools ms_songfile ms_audioedit Catch2::Catch2WithMain)
catch_discover_tests(ms_export_tests)

# What the factory chains do to sound (ADR-0215): silence, tails, silent sends, PitchTune.
add_executable(ms_factory_audio_tests app/FactoryAudioTests.cpp)
target_link_libraries(ms_factory_audio_tests PRIVATE ms_export ms_songfile ms_chains Catch2::Catch2WithMain)
catch_discover_tests(ms_factory_audio_tests)

# Records and compares songs for the factory routing work (ADR-0215). Run by hand, not by CTest.
add_executable(ms_song_baseline app/SongBaselineTool.cpp)
target_link_libraries(ms_song_baseline PRIVATE ms_export ms_songfile ms_chains)

# Video through the user's FFmpeg (skipped where FFmpeg is not installed), and the song's video key.
add_executable(ms_video_tests app/VideoTests.cpp)
target_link_libraries(ms_video_tests PRIVATE ms_video ms_songfile Catch2::Catch2WithMain)
catch_discover_tests(ms_video_tests)

# Setup settings: folders, buffer readouts, wireless device warning; stored credentials (audit H8).
add_executable(ms_setup_tests app/SetupSettingsTests.cpp app/SecretsTests.cpp app/TranslatePreferencesTests.cpp)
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
add_executable(ms_effect_picker_tests app/EffectPickerTests.cpp app/ItemTipsTests.cpp)
target_link_libraries(ms_effect_picker_tests PRIVATE ms_effect_picker Catch2::Catch2WithMain)
catch_discover_tests(ms_effect_picker_tests)

# Co-Producer AI Connections: profiles, manual model IDs, mock server acceptance, race safety & UI (ADR-0168).
add_executable(ms_ai_connections_tests app/AiConnectionsTests.cpp)
target_link_libraries(ms_ai_connections_tests PRIVATE ms_ai_connections_ui ms_assistant_store ms_assistant ms_model Catch2::Catch2WithMain)
catch_discover_tests(ms_ai_connections_tests)

# External JSON Theme Manager service + LooksView/ImportReviewDialog UI (ADR-0195, ADR-0196).
add_executable(ms_theme_manager_tests app/ThemeManagerTests.cpp)
target_link_libraries(ms_theme_manager_tests PRIVATE ms_looks_ui ms_theme_manager ms_setup ms_model Catch2::Catch2WithMain)
catch_discover_tests(ms_theme_manager_tests)

# UI Framework v5: Tabler icons, PillSwitch/Segmented/Knob, preset/A-B isolation, Mr Tape reels, UI-04/TM-10 audio renders (ADR-0195).
add_executable(ms_ui_v5_tests
    app/UiFrameworkV5Tests.cpp
    app/InstrumentBrandTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp)
target_link_libraries(ms_ui_v5_tests PRIVATE ms_theme_manager ms_engine_juce ms_dsp ms_model Catch2::Catch2WithMain)
target_compile_definitions(ms_ui_v5_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_ui_v5_tests)

# Mr Lovendor native editor UI & accessibility regression suite (ADR-0197, Gate A08).
add_executable(ms_mr_lovendor_view_tests
    app/MrLovendorViewTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/PluginChrome.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/EffectPresetView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrLovendorView.cpp)
target_link_libraries(ms_mr_lovendor_view_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_mr_lovendor_view_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_mr_lovendor_view_tests PROPERTIES RESOURCE_LOCK app_settings)

# Native v5.1 plugin editor UI, isolation & audio parity regression suite (45 plugins; Mr Lovendor runs in ms_mr_lovendor_view_tests).
add_executable(ms_v51_plugins_ui_tests
    app/MrGlueViewTests.cpp
    app/MrGateViewTests.cpp
    app/MrPoorManTecViewTests.cpp
    app/MrGranularViewTests.cpp
    app/MrLimiterViewTests.cpp
    app/MrEchoDelayViewTests.cpp
    app/MrOssViewTests.cpp
    app/MrBritieViewTests.cpp
    app/MrDiodeCrushViewTests.cpp
    app/MrLowPassFilterViewTests.cpp
    app/MrComperoViewTests.cpp
    app/MrMultiCompViewTests.cpp
    app/MrMachinistViewTests.cpp
    app/MrFetViewTests.cpp
    app/MrToneShaperViewTests.cpp
    app/MrSolidEqViewTests.cpp
    app/MrOptoViewTests.cpp
    app/MrMuCompViewTests.cpp
    app/MrTransientShaperViewTests.cpp
    app/MrSpaceReverbViewTests.cpp
    app/MrDelayViewTests.cpp
    app/MrChorusViewTests.cpp
    app/MrDoublerViewTests.cpp
    app/MrFlangerViewTests.cpp
    app/MrTremoloViewTests.cpp
    app/MrPhaserViewTests.cpp
    app/MrSaturatorViewTests.cpp
    app/MrTapeViewTests.cpp
    app/MrBossViewTests.cpp
    app/MrPitchShifterViewTests.cpp
    app/MrAmpViewTests.cpp
    app/MrDeEsserViewTests.cpp
    app/MrDenoiseViewTests.cpp
    app/MrVocalRiderViewTests.cpp
    app/MrEqViewTests.cpp
    app/MrCompressorViewTests.cpp
    app/MrUtilityViewTests.cpp
    app/MrReverbViewTests.cpp
    app/MrTunerViewTests.cpp
    app/MrToneEqViewTests.cpp
    app/MrSootherViewTests.cpp
    app/MrFabPiViewTests.cpp
    app/StudioEqViewTests.cpp
    app/MrSpectralDelayViewTests.cpp
    app/MrAutoPitchViewTests.cpp
    app/AllPluginsHoverWheelTests.cpp
    app/MrAirViewTests.cpp
    app/MrClarAirViewTests.cpp
    app/LiveDisplayTests.cpp
    app/SoftClipperViewTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/PluginChrome.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/EffectPresetView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/EffectEditor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/FrequencyView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrAmpView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrAutoPitchView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrBossView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrBritieView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrComperoView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrCompressorView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrDenoiseView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrDiodeCrushView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrDoublerView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrEchoDelayView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrEqView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrFabPiView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrFlangerView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrGlueView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrGranularView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrLimiterView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrLovendorView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AirControls.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrAirView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrClarAirView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrMachinistView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrMuCompView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrMultiCompView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrOssView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrPoorManTecView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrReverbView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrSolidEqView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrSootherView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrSpectralDelayView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrTapeView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrToneEqView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrToneShaperView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrTremoloView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrTunerView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrUtilityView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrVocalRiderView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/StudioEqView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/VocalPitchEditorView.cpp)
target_link_libraries(ms_v51_plugins_ui_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_v51_plugins_ui_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_v51_plugins_ui_tests PROPERTIES RESOURCE_LOCK app_settings)

# Piano Roll MIDI Import/Export & Arrangement MIDI Merge Studio + Dialog integration suite.
add_executable(ms_midi_workflow_tests
    app/MidiWorkflowIntegrationTests.cpp
    app/RecordOverStudioTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MidiImportDialog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MidiMergeDialog.cpp)
target_link_libraries(ms_midi_workflow_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_midi_workflow_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_midi_workflow_tests PROPERTIES RESOURCE_LOCK app_settings)

# The arrangement's take lanes (ADR-0218). The arrangement needs most of the app, so this links the
# app's own compiled objects (all but Main.cpp) instead of compiling them again.
add_executable(ms_take_lanes_tests
    app/TakeLanesViewTests.cpp
    app/KeyboardRecordTests.cpp
    app/AutomationLaneViewTests.cpp
    app/TooltipCardTests.cpp
    app/PianoNoteControlsTests.cpp
    app/MixerStripTests.cpp
    "$<FILTER:$<TARGET_OBJECTS:MusicStudio>,EXCLUDE,/Main\\.cpp>")
target_include_directories(ms_take_lanes_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(ms_take_lanes_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_ai_connections_ui ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_take_lanes_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_take_lanes_tests PROPERTIES RESOURCE_LOCK app_settings)

# Routing workspace integration & regression suite (CPU-01..06, WS-01..09, LV-01..03).
add_executable(ms_routing_workspace_tests
    app/RoutingWorkspaceTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/RoutingView.cpp)
target_link_libraries(ms_routing_workspace_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_routing_workspace_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_routing_workspace_tests PROPERTIES RESOURCE_LOCK app_settings)

# The panel that changes a channel's factory chain (ADR-0215).
add_executable(ms_chain_switch_view_tests
    app/ChainSwitchPanelTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ChainSwitchPanel.cpp)
target_link_libraries(ms_chain_switch_view_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_chain_switch_view_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_chain_switch_view_tests PROPERTIES RESOURCE_LOCK app_settings)

# Routing workspace CPU/rendering benchmark harness (standalone executable, not a CTest case).
add_executable(ms_routing_bench
    app/RoutingBenchmarks.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/RoutingView.cpp)
target_link_libraries(ms_routing_bench PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data)
target_compile_definitions(ms_routing_bench PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# Mr Translate UI & UX integration regression suite (UX01..UX07, ADR-0200).
add_executable(ms_translate_view_tests
    app/MrTranslateViewTests.cpp
    app/LiveLoudnessTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/TranslationAnalysis.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/LiveLoudnessCard.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MasterView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrTranslatePanel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ControlRoomDialog.cpp)
target_link_libraries(ms_translate_view_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_translate_view_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_translate_view_tests PROPERTIES RESOURCE_LOCK app_settings)

# Mr Translate offline audio-callback benchmark harness (standalone executable, not a CTest case).
add_executable(ms_translate_bench
    app/TranslateBenchmarks.cpp
    ${PROJECT_SOURCE_DIR}/src/app/TranslationAnalysis.cpp)
target_link_libraries(ms_translate_bench PRIVATE ms_engine_juce ms_dsp ms_model ms_core ms_juce)
target_include_directories(ms_translate_bench PRIVATE ${PROJECT_SOURCE_DIR}/src/app)

# Measured checks for "Test Scripts Music Studio DAW.md", one test per script case (tag [qa]).
# Video cases read fixtures from $MS_QA_VIDEO and skip without FFmpeg; MS_QA_OUT collects measurements.
add_executable(ms_qa_tests qa/QaScriptTests.cpp)
target_link_libraries(ms_qa_tests PRIVATE ms_export ms_audioedit ms_video ms_songfile Catch2::Catch2WithMain)
if(MS_GM_SOUNDFONT)
    target_compile_definitions(ms_qa_tests PRIVATE MS_TEST_SOUNDFONT="${MS_GM_SOUNDFONT}")
endif()
catch_discover_tests(ms_qa_tests)

# Guitar dock regression suite: wheel/transport isolation and neck sizes (ADR-0201, QA G01-G03).
add_executable(ms_guitar_view_tests
    app/GuitarViewTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/RhythmStarterView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/FretboardView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/TabEditor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ScoreView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/SongInfoDialog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/PatternView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/InstrumentPicker.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/GrooveView.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/SynthEditor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ArticulationMapFile.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/InstrumentIcons.cpp)
target_link_libraries(ms_guitar_view_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_guitar_view_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_guitar_view_tests PROPERTIES RESOURCE_LOCK app_settings)

# Native Mr Instruments collection integration & v5.1 UI suite (ADR-0207, B11, I02-I18).
add_executable(ms_mr_instruments_tests
    app/MrInstrumentsViewTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/InstrumentPicker.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrInstrumentEditor.cpp)
target_link_libraries(ms_mr_instruments_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_mr_instruments_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
catch_discover_tests(ms_mr_instruments_tests PROPERTIES RESOURCE_LOCK app_settings)

# Mr Drummer's window, picker entry, Learn and beats (ADR-0226).
add_executable(ms_mr_drummer_tests
    app/MrDrummerViewTests.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/AutomationUi.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Studio.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioWorkflows.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioLaunch.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioProject.cpp
    ${PROJECT_SOURCE_DIR}/src/app/StudioChains.cpp
    ${PROJECT_SOURCE_DIR}/src/app/AppLog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ui/LookAndFeel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/ViewUtils.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/InstrumentPicker.cpp
    ${PROJECT_SOURCE_DIR}/src/app/views/MrDrummerView.cpp)
target_link_libraries(ms_mr_drummer_tests PRIVATE
    ms_build_info ms_looks_ui ms_theme_manager ms_effect_picker ms_assistant_store ms_assistant
    ms_analysis_tools ms_engine_juce ms_export ms_audioedit ms_video ms_songfile ms_setup ms_keys
    ms_browser ms_guides ms_chains ms_model ms_dsp ms_juce ms_app_fonts ms_icon_data Catch2::Catch2WithMain)
target_compile_definitions(ms_mr_drummer_tests PRIVATE MS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(MS_GM_SOUNDFONT)
    target_compile_definitions(ms_mr_drummer_tests PRIVATE MS_TEST_SOUNDFONT="${MS_GM_SOUNDFONT}")
endif()
catch_discover_tests(ms_mr_drummer_tests PROPERTIES RESOURCE_LOCK app_settings)

# Gate P real-time callback & CPU benchmark harness for Mr Instruments (standalone, not a CTest case).
add_executable(ms_mr_instruments_bench
    app/MrInstrumentsBench.cpp)
target_link_libraries(ms_mr_instruments_bench PRIVATE ms_dsp ms_model ms_core ms_juce)
