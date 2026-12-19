#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ms::app::keys
{
    /** Which base key set the app answers to (ADR-0064). FL Studio keys are the default: the same
        keys do the same jobs as in FL Studio's public manual. Classic is Music Studio's own set
        from before, kept so the switch is one menu click (View > Keyboard layout). User-defined
        overrides (ADR-0182) layer cleanly on top of whichever layout is active. */
    enum class Layout { fl, classic };

    [[nodiscard]] const char* layoutId (Layout) noexcept;             ///< "fl" or "classic", for the app settings
    [[nodiscard]] Layout layoutFromId (const juce::String&) noexcept; ///< anything unknown is fl
    [[nodiscard]] const char* layoutName (Layout) noexcept;           ///< for menus

    /** Where a key works. Views answer their own scope first; what they leave goes to the
        window (global). */
    enum class Scope { global, pianoRoll, arrangement, rack, browser, mixer, routing };

    [[nodiscard]] const char* scopeId (Scope) noexcept;
    [[nodiscard]] std::optional<Scope> scopeFromId (const juce::String&) noexcept;
    [[nodiscard]] const char* scopeName (Scope) noexcept;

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
        audioEditor, looper, score, routing, coProducer, commandPalette,
        // Editing
        addMarker, addAudioTrack, addMidiTrack, typingKeyboard,
        // Piano roll and arrangement
        duplicate, deselect, selectAll, quickQuantize, quantizeMenu, transposeUp, transposeDown, octaveUp, octaveDown,
        toolDraw, toolPaint, toolDelete, toolMute, toolSlice, toolSelect, toolZoom,
        // Piano roll tools (ADR-0068)
        quickLegato, quickChop, chopTool, glueNotes, arpeggiateTool, strumTool, flamTool, limitTool, flipTool,
        randomizeTool, scaleLevelsTool, lfoTool, progressionTool, exportMidi, importPatternMidi, exportPatternMidi, colourToSelection, selectByColour, cycleLane,
        // Rack
        routeToFreeMixerTracks, cloneChannels, moveChannelUp, moveChannelDown, groupChannels, rotateLeft, rotateRight,
        // Browser (ADR-0066)
        browserSearch, nextSampleToChannel, previousSampleToChannel,
        // Mixer (ADR-0069)
        renameMixerChannel, moveMixerChannelLeft, moveMixerChannelRight,
        // Arrangement and recording (ADR-0072)
        stepEdit, pickerPanel, groupClips, ungroupClips, consolidate, consolidateFromStart, mergeMidiClips,
        // Track groups (ADR-0090)
        groupTracks, ungroupTracks,
        // Routing workspace (v5.1)
        routingMaximize, routingArrange, routingFitAll, routingCreateVisualGroup
    };

    [[nodiscard]] const char* actionId (Action) noexcept;
    [[nodiscard]] std::optional<Action> actionFromId (const juce::String&) noexcept;

    struct Binding
    {
        Scope scope;
        Action action;
        juce::KeyPress key;
        juce::String keyText;   ///< how it reads in menus and the shortcut list ("Ctrl+N", "Numpad +")
    };

    /** Metadata for every bindable (scope, action) pair shown in the Command Palette and Shortcuts Editor. */
    struct ActionInfo
    {
        Scope scope;
        Action action;
        const char* id;         ///< stable id, e.g. "global.play"
        const char* category;   ///< e.g. "Transport", "Views", "File", "Edit", "Piano Roll"
        const char* title;      ///< human-readable action title
    };

    /** Conflict reported when a candidate shortcut is already in use by another action in the same scope. */
    struct Conflict
    {
        Scope scope;
        Action action;
        juce::KeyPress key;
        juce::String keyText;
        juce::String actionTitle;
    };

    /** A stored user shortcut override for a (scope, action) pair (ADR-0182). */
    struct Override
    {
        Scope scope;
        Action action;
        juce::KeyPress key;
    };

    /** Strips mouse flags and text characters so captured and table KeyPresses compare identically. */
    [[nodiscard]] juce::KeyPress normalizeKey (const juce::KeyPress&);

    /** Formats any KeyPress consistently for menus, badges, and the shortcut editor ("Ctrl+K", "Cmd+K", "F9"). */
    [[nodiscard]] juce::String formatKey (const juce::KeyPress&);

    /** Stable catalog of every bindable (scope, action) pair with category and display title. */
    [[nodiscard]] const std::vector<ActionInfo>& catalog();
    [[nodiscard]] juce::String actionTitle (Scope, Action);
    [[nodiscard]] juce::String actionCategory (Scope, Action);

    /** Every default binding of a layout, in a stable order (unmodified by user overrides). */
    [[nodiscard]] const std::vector<Binding>& bindings (Layout);

    /** Effective bindings for a layout with active user overrides applied on top of defaults. */
    [[nodiscard]] std::vector<Binding> effectiveBindings (Layout);

    /** The action a key does in a scope, if any. User overrides take precedence over defaults. */
    [[nodiscard]] std::optional<Action> find (Layout, Scope, const juce::KeyPress&);

    /** The main active key of an action in a scope (override if set, else layout default; "" when none). */
    [[nodiscard]] juce::String keyFor (Layout, Scope, Action);

    /** The layout's un-overridden default key for an action in a scope ("" when none). */
    [[nodiscard]] juce::String defaultKeyFor (Layout, Scope, Action);

    /** "Play (Space)": a tooltip with the action's active key when it has one. */
    [[nodiscard]] juce::String withKey (const juce::String& text, Layout, Scope, Action);

    /** The shortcut list (Help > Keyboard shortcuts) for a layout, including active overrides. */
    [[nodiscard]] juce::String describe (Layout);

    // ------------------------------------------------------------------ Customizable Override Layer (ADR-0182)

    /** Checks whether binding `candidate` to `action` conflicts with another action in the same scope
        under `layout` (considering active overrides). */
    [[nodiscard]] std::optional<Conflict> detectConflict (Layout, Action, const Binding& candidate);
    [[nodiscard]] std::optional<Conflict> detectConflict (Layout, Scope, Action, const juce::KeyPress&);

    /** Sets a user shortcut override for an action (takes precedence over default layout bindings). */
    void setOverride (Action, const Binding&);
    void setOverride (Scope, Action, const juce::KeyPress&);

    /** Clears user shortcut override(s) for an action, reverting it to the layout default. */
    void clearOverride (Action);
    void clearOverride (Scope, Action);

    /** Clears all user shortcut overrides, restoring default FL and Classic layouts completely. */
    void resetAllOverrides();

    [[nodiscard]] bool hasOverride (Scope, Action);
    [[nodiscard]] std::optional<juce::KeyPress> overrideFor (Scope, Action);
    [[nodiscard]] std::vector<Override> allOverrides();
    [[nodiscard]] std::size_t overrideCount();

    /** Serializes/deserializes the active overrides as JSON (version 1). */
    [[nodiscard]] juce::String serializeOverridesJson();
    bool deserializeOverridesJson (const juce::String& jsonText);

    /** Saves/loads the active overrides to/from a JSON file (e.g. shortcuts.json next to app.settings). */
    bool saveOverrides (const juce::File& file);
    bool loadOverrides (const juce::File& file);

    // ------------------------------------------------------------------ Command Palette Search & Ranking (ADR-0182)

    struct PaletteItem
    {
        juce::String id;            ///< unique id, e.g. "action:global.play" or "cmd:controlRoom"
        juce::String category;      ///< e.g. "Transport", "Views", "File", "Edit", "Mixer", "Setup", "Plugins", "Guides"
        juce::String title;         ///< display title
        juce::String keywords;      ///< optional extra search terms
        juce::String shortcut;      ///< active shortcut badge text (empty when unbound)
        std::optional<Scope> scope; ///< set when backed by a keys::Action
        std::optional<Action> action;
        int commandId = 0;          ///< optional MainComponent menu command id
    };

    struct PaletteMatch
    {
        std::size_t itemIndex = 0;
        int score = 0;
        std::vector<int> matchedTitleIndices;
    };

    /** Fuzzy/substring scorer for Command Palette search. Returns 0 for no match, higher for stronger matches. */
    [[nodiscard]] int scorePaletteItem (const PaletteItem& item, const juce::String& query,
                                        std::vector<int>* matchedTitleIndices = nullptr);

    /** Filters and ranks `items` for `query` (descending score, stable tie-break). Empty query returns all items. */
    [[nodiscard]] std::vector<PaletteMatch> filterPaletteItems (const std::vector<PaletteItem>& items,
                                                                const juce::String& query);

    /** Builds PaletteItems for all actions in `catalog()`, populated with live active shortcuts for `layout`. */
    [[nodiscard]] std::vector<PaletteItem> buildActionPaletteItems (Layout layout);
}
