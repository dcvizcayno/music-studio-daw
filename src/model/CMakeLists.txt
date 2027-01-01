# ms_model: the project document (tracks, clips, patterns, mixer). Pure C++20, no JUCE.
add_library(ms_model STATIC src/Project.cpp src/Recording.cpp src/Takes.cpp src/RecordOver.cpp src/Controls.cpp src/GeneralMidi.cpp src/Notation.cpp src/Analysis.cpp src/Editing.cpp src/NoteTools.cpp src/NoteShape.cpp src/Looper.cpp src/AutomationWriter.cpp src/Routing.cpp src/SongInfo.cpp src/Scales.cpp src/Harmony.cpp
    src/HarmonyIdeas.cpp src/Patterns.cpp src/Rack.cpp src/Arrangements.cpp src/AutomationClips.cpp src/Launch.cpp src/Groove.cpp src/History.cpp src/Files.cpp src/Lyrics.cpp src/Roles.cpp src/CatalogRoles.cpp src/Guides.cpp src/Mastering.cpp src/Stage.cpp src/Frequency.cpp src/Synth.cpp src/Beats.cpp src/TrackGroups.cpp src/SignalChains.cpp src/DrumStyles.cpp src/SampleLibrary.cpp src/Grooves.cpp src/InstrumentIcons.cpp src/Palette.cpp src/ThemeCodec.cpp src/Articulations.cpp src/Fretboard.cpp src/Tablature.cpp src/LyricAlign.cpp src/RhythmEngine.cpp src/SongStarter.cpp src/VocalRiderModel.cpp src/VocalHarmony.cpp src/MidiMerge.cpp src/RoutingLayout.cpp src/MrInstruments.cpp src/PadDrummer.cpp)
target_include_directories(ms_model PUBLIC include)
target_link_libraries(ms_model PUBLIC ms_core)
set_target_properties(ms_model PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
ms_enable_warnings(ms_model)
