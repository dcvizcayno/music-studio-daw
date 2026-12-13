#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <vector>

namespace ms::app::keys
{
    /** Which key set the app answers to (ADR-0064). FL Studio keys are the default: the same
        keys do the same jobs as in FL Studio's public manual. Classic is Music Studio's own set
        from before, kept so the switch is one menu click (View > Keyboard layout). There is no
        shortcut editor (dropped on purpose). */
    enum class Layout { fl, classic };

    [[nodiscard]] const char* layoutId (Layout) noexcept;            ///< "fl" or "classic", for the app settings
    [[nodiscard]] Layout layoutFromId (const juce::String&) noexcept; ///< anything unknown is fl
    [[nodiscard]] const char* layoutName (Layout) noexcept;          ///< for menus

    /** Where a key works. Views answer their own scope first; what they leave goes to the
        window (global). */
    enum class Scope { global, pianoRoll, arrangement, rack, browser, mixer };

    enum class Action
    {
        // Transport
        play, record, songPatternMode, loop, metronome, goToStart, previousMarker, nextMarker, loopIn, loopOut, panic,
        // Song and files
        newSong, open, save, saveAs, saveNewVersion, exportDialog, exportWav, exportMp3, importMidi, importAudio,
        undo, undoStep, redo, setup, quit,
        // Patterns
        nextPattern, previousPattern, nextEmptyPattern,
        // Windows
        toggleArrangement, maximiseArrangement, cycleDock, pluginPicker, browser, rack, pianoRoll, mixer, takes,
        audioEditor, looper, score, routing, coProducer,
        // Editing
        addMarker, addAudioTrack, addMidiTrack, typingKeyboard,
        // Piano roll and arrangement
        duplicate, deselect, selectAll, quickQuantize, quantizeMenu, transposeUp, transposeDown, octaveUp, octaveDown,
        toolDraw, toolPaint, toolDelete, toolMute, toolSlice, toolSelect, toolZoom,
        // Piano roll tools (ADR-0068)
        quickLegato, quickChop, chopTool, glueNotes, arpeggiateTool, strumTool, flamTool, limitTool, flipTool,
        randomizeTool, scaleLevelsTool, lfoTool, progressionTool, exportMidi, colourToSelection, selectByColour, cycleLane,
        // Rack
        routeToFreeMixerTracks, cloneChannels, moveChannelUp, moveChannelDown, groupChannels, rotateLeft, rotateRight,
        // Browser (ADR-0066)
        browserSearch, nextSampleToChannel, previousSampleToChannel,
        // Mixer (ADR-0069)
        renameMixerChannel, moveMixerChannelLeft, moveMixerChannelRight,
        // Arrangement and recording (ADR-0072)
        stepEdit, pickerPanel, groupClips, ungroupClips, consolidate, consolidateFromStart,
        // Track groups (ADR-0090)
        groupTracks, ungroupTracks
    };

    struct Binding
    {
        Scope scope;
        Action action;
        juce::KeyPress key;
        juce::String keyText;   ///< how it reads in menus and the shortcut list ("Ctrl+N", "Numpad +")
    };

    /** Every binding of a layout, in a stable order (the first key of an action is its main one). */
    [[nodiscard]] const std::vector<Binding>& bindings (Layout);

    /** The action a key does in a scope, if any. Scope global only finds global keys. */
    [[nodiscard]] std::optional<Action> find (Layout, Scope, const juce::KeyPress&);

    /** The main key of an action in a scope, as text for menus and tooltips ("" when it has none). */
    [[nodiscard]] juce::String keyFor (Layout, Scope, Action);

    /** "Play (Space)": a tooltip with the action's key when it has one. */
    [[nodiscard]] juce::String withKey (const juce::String& text, Layout, Scope, Action);

    /** The shortcut list (Help > Keyboard shortcuts) for a layout, grouped by where keys work. */
    [[nodiscard]] juce::String describe (Layout);
}
