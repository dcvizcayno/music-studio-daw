#include <KeyMap.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

using namespace ms::app::keys;

namespace
{
    juce::KeyPress key (int code, juce::ModifierKeys mods = {}) { return juce::KeyPress (code, mods, 0); }
    const auto cmd = juce::ModifierKeys::commandModifier;
    const auto shift = juce::ModifierKeys::shiftModifier;
    const auto alt = juce::ModifierKeys::altModifier;

    struct ScopedOverrideReset
    {
        ScopedOverrideReset() { resetAllOverrides(); }
        ~ScopedOverrideReset() { resetAllOverrides(); }
    };
}

TEST_CASE ("No key does two things in the same place", "[keys]")
{
    for (const auto layout : { Layout::fl, Layout::classic })
    {
        const auto& all = bindings (layout);
        for (size_t i = 0; i < all.size(); ++i)
            for (size_t j = i + 1; j < all.size(); ++j)
            {
                const bool clash = all[i].scope == all[j].scope && all[i].key == all[j].key && all[i].action != all[j].action;
                INFO (layoutName (layout) << ": " << all[i].keyText << " in scope " << static_cast<int> (all[i].scope));
                CHECK_FALSE (clash);
            }
    }
}

TEST_CASE ("FL keys do what the FL Studio manual says", "[keys]")
{
    const auto fl = Layout::fl;
    const auto g = Scope::global;
    CHECK (find (fl, g, key ('m', cmd)) == Action::metronome);
    CHECK (find (fl, g, key ('t', cmd)) == Action::typingKeyboard);
    CHECK (find (fl, g, key ('n', cmd)) == Action::saveNewVersion);
    CHECK (find (fl, g, key ('r', cmd)) == Action::exportWav);
    CHECK (find (fl, g, key ('r', cmd | shift)) == Action::exportMp3);
    CHECK (find (fl, g, key ('h', cmd)) == Action::panic);
    CHECK (find (fl, g, key ('z', cmd | alt)) == Action::undoStep);
    CHECK (find (fl, g, key ('l')) == Action::songPatternMode);
    CHECK (find (fl, g, key (juce::KeyPress::F4Key)) == Action::nextEmptyPattern);
    CHECK (find (fl, g, key (juce::KeyPress::F5Key)) == Action::toggleArrangement);
    CHECK (find (fl, g, key (juce::KeyPress::F8Key)) == Action::pluginPicker);
    CHECK (find (fl, g, key (juce::KeyPress::F8Key, alt)) == Action::browser);
    CHECK (find (fl, g, key (juce::KeyPress::numberPadAdd)) == Action::nextPattern);
    CHECK (find (fl, g, key (juce::KeyPress::numberPadSubtract)) == Action::previousPattern);
    CHECK (find (fl, g, key (juce::KeyPress::tabKey)) == Action::cycleDock);
    CHECK (find (fl, g, key (juce::KeyPress::returnKey)) == Action::maximiseArrangement);
    CHECK (find (fl, g, key ('t', alt)) == Action::addMarker);
    CHECK (find (fl, Scope::pianoRoll, key ('b', cmd)) == Action::duplicate);
    CHECK (find (fl, Scope::pianoRoll, key ('q', juce::ModifierKeys::ctrlModifier)) == Action::quickQuantize);
    CHECK (find (fl, Scope::pianoRoll, key ('q', alt)) == Action::quantizeMenu);
    CHECK (find (fl, Scope::pianoRoll, key (juce::KeyPress::upKey, cmd)) == Action::octaveUp);
    CHECK (find (fl, Scope::pianoRoll, key (juce::KeyPress::downKey, shift)) == Action::transposeDown);
    CHECK (find (fl, Scope::arrangement, key ('b', cmd)) == Action::duplicate);

    const std::pair<int, Action> tools[] { { 'p', Action::toolDraw }, { 'b', Action::toolPaint }, { 'd', Action::toolDelete },
                                           { 't', Action::toolMute }, { 'c', Action::toolSlice }, { 'e', Action::toolSelect },
                                           { 'z', Action::toolZoom } };
    for (const auto& [code, action] : tools)
    {
        CHECK (find (fl, Scope::pianoRoll, key (code)) == action);
        CHECK (find (fl, Scope::arrangement, key (code)) == action);
    }
}

TEST_CASE ("The actions moved off FL's keys still have a key", "[keys]")
{
    // Daniel's clashes (11 Dec): FL's meaning wins, Music Studio's action moves.
    CHECK (keyFor (Layout::fl, Scope::global, Action::addMarker).isNotEmpty());
    CHECK (keyFor (Layout::fl, Scope::global, Action::newSong).isNotEmpty());
    CHECK (keyFor (Layout::fl, Scope::global, Action::addAudioTrack).isNotEmpty());
    CHECK (keyFor (Layout::fl, Scope::global, Action::audioEditor).isNotEmpty());
    CHECK (keyFor (Layout::fl, Scope::global, Action::takes).isNotEmpty());
    CHECK (keyFor (Layout::fl, Scope::global, Action::looper).isNotEmpty());
    CHECK (keyFor (Layout::fl, Scope::global, Action::loop).isNotEmpty());
}

TEST_CASE ("Classic keys are the set from before ADR-0064", "[keys]")
{
    const auto c = Layout::classic;
    const auto g = Scope::global;
    CHECK (find (c, g, key ('m', cmd)) == Action::addMarker);
    CHECK (find (c, g, key ('t', cmd)) == Action::addAudioTrack);
    CHECK (find (c, g, key ('n', cmd)) == Action::newSong);
    CHECK (find (c, g, key ('l')) == Action::loop);
    CHECK (find (c, g, key (juce::KeyPress::F4Key)) == Action::looper);
    CHECK (find (c, g, key (juce::KeyPress::F5Key)) == Action::audioEditor);
    CHECK (find (c, g, key (juce::KeyPress::F8Key)) == Action::takes);
    CHECK (find (c, g, key ('b')) == Action::browser);
    CHECK (find (c, Scope::pianoRoll, key ('d', cmd)) == Action::duplicate);
    CHECK (find (c, Scope::pianoRoll, key ('q')) == Action::quickQuantize);
    CHECK_FALSE (find (c, Scope::pianoRoll, key ('p')).has_value());
}

TEST_CASE ("Layout ids round-trip and default to FL keys", "[keys]")
{
    CHECK (layoutFromId (layoutId (Layout::classic)) == Layout::classic);
    CHECK (layoutFromId (layoutId (Layout::fl)) == Layout::fl);
    CHECK (layoutFromId ("") == Layout::fl);
    CHECK (layoutFromId ("something else") == Layout::fl);
}

TEST_CASE ("The shortcut list names the keys of the layout", "[keys]")
{
    CHECK (describe (Layout::fl).contains ("save new version"));
    CHECK (describe (Layout::fl).contains ("switch Pattern and Song mode"));
    CHECK_FALSE (describe (Layout::classic).contains ("switch Pattern and Song mode"));
}

TEST_CASE ("Rack keys follow FL's Channel rack", "[keys]")
{
    const auto r = Scope::rack;
    CHECK (find (Layout::fl, r, key ('l', cmd)) == Action::routeToFreeMixerTracks);
    CHECK (find (Layout::fl, r, key ('c', alt)) == Action::cloneChannels);
    CHECK (find (Layout::fl, r, key (juce::KeyPress::upKey, alt)) == Action::moveChannelUp);
    CHECK (find (Layout::fl, r, key (juce::KeyPress::downKey, alt)) == Action::moveChannelDown);
    CHECK (find (Layout::fl, r, key (juce::KeyPress::leftKey, cmd | shift)) == Action::rotateLeft);
}

TEST_CASE ("Browser keys follow FL's browser", "[keys][browser]")
{
    for (const auto layout : { Layout::fl, Layout::classic })
    {
        CHECK (find (layout, Scope::global, key ('f', cmd)) == Action::browserSearch);
        CHECK (find (layout, Scope::browser, key (juce::KeyPress::downKey, shift)) == Action::nextSampleToChannel);
        CHECK (find (layout, Scope::browser, key (juce::KeyPress::upKey, shift)) == Action::previousSampleToChannel);
        CHECK (describe (layout).contains ("next sample to the selected instrument"));
    }
}

TEST_CASE ("Piano roll tool keys follow the FL manual's Tools menu (ADR-0068)", "[keys]")
{
    for (const auto layout : { Layout::fl, Layout::classic })
    {
        const auto pr = Scope::pianoRoll;
        CHECK (find (layout, pr, key ('u', cmd)) == Action::quickChop);
        CHECK (find (layout, pr, key ('u', alt)) == Action::chopTool);
        CHECK (find (layout, pr, key ('g', cmd)) == Action::glueNotes);
        CHECK (find (layout, pr, key ('a', alt)) == Action::arpeggiateTool);
        CHECK (find (layout, pr, key ('s', alt)) == Action::strumTool);
        CHECK (find (layout, pr, key ('f', alt)) == Action::flamTool);
        CHECK (find (layout, pr, key ('k', alt)) == Action::limitTool);
        CHECK (find (layout, pr, key ('y', alt)) == Action::flipTool);
        CHECK (find (layout, pr, key ('r', alt)) == Action::randomizeTool);
        CHECK (find (layout, pr, key ('x', alt)) == Action::scaleLevelsTool);
        CHECK (find (layout, pr, key ('o', alt)) == Action::lfoTool);
        CHECK (find (layout, pr, key ('m', cmd | shift)) == Action::exportMidi);
        CHECK (find (layout, pr, key ('l', cmd)) == Action::quickLegato);
        CHECK (find (layout, pr, key (juce::KeyPress::leftKey, cmd | shift)) == Action::rotateLeft);
        CHECK (find (layout, pr, key ('f', shift)) == Action::cycleLane);
    }
}

TEST_CASE ("Mixer keys follow the FL manual's Mixer page", "[keys][mixer]")
{
    const auto m = Scope::mixer;
    CHECK (find (Layout::fl, m, key (juce::KeyPress::F2Key)) == Action::renameMixerChannel);
    CHECK (find (Layout::fl, m, key (juce::KeyPress::leftKey, alt)) == Action::moveMixerChannelLeft);
    CHECK (find (Layout::fl, m, key (juce::KeyPress::rightKey, alt)) == Action::moveMixerChannelRight);
    CHECK (find (Layout::fl, m, key ('a', cmd)) == Action::selectAll);
    CHECK_FALSE (find (Layout::classic, m, key (juce::KeyPress::F2Key)).has_value());   // classic: F2 stays the routing view
    CHECK (describe (Layout::fl).contains ("Mixer"));
}

TEST_CASE ("Command palette default binding works in both layouts without clashes", "[bl-2][keys]")
{
    ScopedOverrideReset guard;

    for (const auto layout : { Layout::fl, Layout::classic })
    {
        CHECK (find (layout, Scope::global, key ('k', cmd)) == Action::commandPalette);
        CHECK (keyFor (layout, Scope::global, Action::commandPalette).isNotEmpty());
        CHECK (describe (layout).contains ("command palette"));
    }
    CHECK (overrideCount() == 0);
}

TEST_CASE ("Shortcut override takes precedence over default layouts and resets cleanly", "[bl-2][keys]")
{
    ScopedOverrideReset guard;

    // Default FL & Classic behavior intact before override
    CHECK (find (Layout::fl, Scope::global, key (juce::KeyPress::spaceKey)) == Action::play);
    CHECK (find (Layout::classic, Scope::global, key (juce::KeyPress::spaceKey)) == Action::play);

    // Override Action::play via Binding overload
    const Binding customPlay { Scope::global, Action::play, key (juce::KeyPress::F10Key), formatKey (key (juce::KeyPress::F10Key)) };
    setOverride (Action::play, customPlay);

    CHECK (hasOverride (Scope::global, Action::play));
    CHECK (overrideCount() == 1);
    for (const auto layout : { Layout::fl, Layout::classic })
    {
        CHECK (find (layout, Scope::global, key (juce::KeyPress::F10Key)) == Action::play);
        CHECK_FALSE (find (layout, Scope::global, key (juce::KeyPress::spaceKey)).has_value());
        CHECK (keyFor (layout, Scope::global, Action::play) == "F10");
        CHECK (defaultKeyFor (layout, Scope::global, Action::play) == "Space");
        CHECK (withKey ("Play", layout, Scope::global, Action::play) == "Play (F10)");
        CHECK (describe (layout).contains ("F10  play or stop"));
    }

    // Scope isolation: overriding duplicate in pianoRoll must not affect arrangement
    setOverride (Scope::pianoRoll, Action::duplicate, key ('j', cmd | shift));
    CHECK (find (Layout::fl, Scope::pianoRoll, key ('j', cmd | shift)) == Action::duplicate);
    CHECK (find (Layout::fl, Scope::arrangement, key ('b', cmd)) == Action::duplicate);
    CHECK_FALSE (hasOverride (Scope::arrangement, Action::duplicate));

    // Per-action clear restores default
    clearOverride (Scope::pianoRoll, Action::duplicate);
    CHECK_FALSE (hasOverride (Scope::pianoRoll, Action::duplicate));
    CHECK (find (Layout::fl, Scope::pianoRoll, key ('b', cmd)) == Action::duplicate);

    // Reset all restores every layout completely
    resetAllOverrides();
    CHECK (overrideCount() == 0);
    CHECK_FALSE (hasOverride (Scope::global, Action::play));
    CHECK (find (Layout::fl, Scope::global, key (juce::KeyPress::spaceKey)) == Action::play);
    CHECK (find (Layout::classic, Scope::global, key (juce::KeyPress::spaceKey)) == Action::play);
    CHECK_FALSE (find (Layout::fl, Scope::global, key (juce::KeyPress::F10Key)).has_value());
}

TEST_CASE ("Conflict detection reports clashes accurately across defaults and overrides", "[bl-2][keys]")
{
    ScopedOverrideReset guard;

    // Attempting to bind Record to Space in global scope conflicts with Play
    const Binding spaceForRecord { Scope::global, Action::record, key (juce::KeyPress::spaceKey), "Space" };
    const auto conflict = detectConflict (Layout::fl, Action::record, spaceForRecord);
    REQUIRE (conflict.has_value());
    CHECK (conflict->scope == Scope::global);
    CHECK (conflict->action == Action::play);
    CHECK (conflict->keyText == "Space");
    CHECK (conflict->actionTitle == "Play / Stop");

    // Rebinding an action to its own current key is NOT a conflict
    CHECK_FALSE (detectConflict (Layout::fl, Scope::global, Action::play, key (juce::KeyPress::spaceKey)).has_value());

    // Unused key has no conflict
    CHECK_FALSE (detectConflict (Layout::fl, Scope::global, Action::record, key (juce::KeyPress::F11Key, cmd | alt)).has_value());

    // Different scopes do not conflict with each other
    CHECK_FALSE (detectConflict (Layout::fl, Scope::mixer, Action::moveMixerChannelLeft, key (juce::KeyPress::spaceKey)).has_value());

    // Dynamic conflict detection against user overrides:
    // Move Play from Space -> F11; now Space is free and F11 conflicts with Play!
    setOverride (Scope::global, Action::play, key (juce::KeyPress::F11Key));
    CHECK_FALSE (detectConflict (Layout::fl, Scope::global, Action::record, key (juce::KeyPress::spaceKey)).has_value());
    const auto overrideConflict = detectConflict (Layout::fl, Scope::global, Action::record, key (juce::KeyPress::F11Key));
    REQUIRE (overrideConflict.has_value());
    CHECK (overrideConflict->action == Action::play);
}

TEST_CASE ("Shortcut overrides persist round-trip through JSON and disk file", "[bl-2][keys]")
{
    ScopedOverrideReset guard;

    setOverride (Scope::global, Action::play, key (juce::KeyPress::F10Key));
    setOverride (Scope::global, Action::commandPalette, key ('p', cmd | shift));
    setOverride (Scope::pianoRoll, Action::quickQuantize, key ('q', cmd | alt));
    setOverride (Scope::mixer, Action::renameMixerChannel, key ('r', alt | shift));

    const auto tempFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("ms_bl2_shortcuts_roundtrip_test.json");
    (void) tempFile.deleteFile();

    REQUIRE (saveOverrides (tempFile));
    REQUIRE (tempFile.existsAsFile());

    // Clear all overrides and verify defaults return
    resetAllOverrides();
    CHECK (overrideCount() == 0);
    CHECK (find (Layout::fl, Scope::global, key (juce::KeyPress::spaceKey)) == Action::play);

    // Reload from disk and verify every override matches
    REQUIRE (loadOverrides (tempFile));
    CHECK (overrideCount() == 4);
    CHECK (find (Layout::fl, Scope::global, key (juce::KeyPress::F10Key)) == Action::play);
    CHECK (find (Layout::fl, Scope::global, key ('p', cmd | shift)) == Action::commandPalette);
    CHECK (find (Layout::fl, Scope::pianoRoll, key ('q', cmd | alt)) == Action::quickQuantize);
    CHECK (find (Layout::fl, Scope::mixer, key ('r', alt | shift)) == Action::renameMixerChannel);

    // Malformed JSON fails safely without clobbering active overrides
    CHECK_FALSE (deserializeOverridesJson ("{ not valid json"));
    CHECK (overrideCount() == 4);

    (void) tempFile.deleteFile();
}

TEST_CASE ("Command palette fuzzy filtering and ranking prioritize best matches", "[bl-2][keys]")
{
    ScopedOverrideReset guard;

    std::vector<PaletteItem> items {
        { "cmd:controlRoom", "Control Room", "Control Room / Monitor Bus...", "monitor dim mono speaker", "", std::nullopt, std::nullopt, 1 },
        { "action:global.exportDialog", "Export", "Export Audio...", "render wav mp3", "Ctrl+E", Scope::global, Action::exportDialog, 0 },
        { "action:global.exportWav", "Export", "Export WAV...", "render lossless", "Ctrl+R", Scope::global, Action::exportWav, 0 },
        { "action:global.mixer", "Mixer", "Show Mixer", "channels faders", "F9", Scope::global, Action::mixer, 0 },
        { "action:global.play", "Transport", "Play / Stop", "playback transport", "Space", Scope::global, Action::play, 0 },
        { "cmd:setupShortcuts", "Setup", "Setup: Keyboard Shortcuts Editor...", "rebind keymap", "", std::nullopt, std::nullopt, 2 },
    };

    // Empty query returns every item in original order
    const auto allMatches = filterPaletteItems (items, "");
    REQUIRE (allMatches.size() == items.size());
    CHECK (allMatches[0].itemIndex == 0);

    // Multi-token query ranks exact target first
    const auto wavMatches = filterPaletteItems (items, "export wav");
    REQUIRE (! wavMatches.empty());
    CHECK (items[wavMatches[0].itemIndex].id == "action:global.exportWav");

    // Word-boundary acronym / fuzzy subsequence match ("crmb" -> Control Room / Monitor Bus)
    const auto crMatches = filterPaletteItems (items, "crmb");
    REQUIRE (! crMatches.empty());
    CHECK (items[crMatches[0].itemIndex].id == "cmd:controlRoom");
    CHECK_FALSE (crMatches[0].matchedTitleIndices.empty());

    // Prefix match beats mid-word/substring match
    const auto playMatches = filterPaletteItems (items, "play");
    REQUIRE (! playMatches.empty());
    CHECK (items[playMatches[0].itemIndex].id == "action:global.play");

    // Shortcut text search finds command by active key
    const auto f9Matches = filterPaletteItems (items, "F9");
    REQUIRE (! f9Matches.empty());
    CHECK (items[f9Matches[0].itemIndex].id == "action:global.mixer");

    // Non-matching query returns empty list
    CHECK (filterPaletteItems (items, "zzzyyyxxx_no_match").empty());

    // Action palette builder reflects live user shortcut overrides
    setOverride (Scope::global, Action::mixer, key (juce::KeyPress::F12Key));
    const auto actionItems = buildActionPaletteItems (Layout::fl);
    const auto it = std::find_if (actionItems.begin(), actionItems.end(), [] (const PaletteItem& p)
    {
        return p.scope == Scope::global && p.action == Action::mixer;
    });
    REQUIRE (it != actionItems.end());
    CHECK (it->shortcut == "F12");
}

TEST_CASE ("H02 MIDI import/export/merge actions preserve legacy bindings and support user overrides", "[keys][midi][h02]")
{
    ScopedOverrideReset guard;

    // Legacy shortcuts remain intact in both layouts
    for (const auto layout : { Layout::fl, Layout::classic })
    {
        CHECK (find (layout, Scope::global, key ('i', cmd)) == Action::importMidi);
        CHECK (find (layout, Scope::pianoRoll, key ('m', cmd | shift)) == Action::exportMidi);
    }
    CHECK (find (Layout::fl, Scope::global, key ('m', cmd)) == Action::metronome);
    CHECK (find (Layout::classic, Scope::global, key ('m', cmd)) == Action::addMarker);

    // New actions are registered in actionId + catalog without conflicting defaults
    CHECK (actionFromId ("importPatternMidi") == Action::importPatternMidi);
    CHECK (actionFromId ("exportPatternMidi") == Action::exportPatternMidi);
    CHECK (actionFromId ("mergeMidiClips") == Action::mergeMidiClips);
    CHECK (keyFor (Layout::fl, Scope::pianoRoll, Action::importPatternMidi).isEmpty());
    CHECK (keyFor (Layout::fl, Scope::pianoRoll, Action::exportPatternMidi).isEmpty());
    CHECK (keyFor (Layout::fl, Scope::arrangement, Action::mergeMidiClips).isEmpty());

    // User can bind all three without colliding across scopes and persist through JSON
    setOverride (Scope::pianoRoll, Action::importPatternMidi, key ('i', cmd | shift));
    setOverride (Scope::pianoRoll, Action::exportPatternMidi, key ('e', cmd | shift | alt));
    setOverride (Scope::arrangement, Action::mergeMidiClips, key ('m', cmd | alt));

    const auto json = serializeOverridesJson();
    resetAllOverrides();
    REQUIRE (deserializeOverridesJson (json));

    for (const auto layout : { Layout::fl, Layout::classic })
    {
        CHECK (find (layout, Scope::pianoRoll, key ('i', cmd | shift)) == Action::importPatternMidi);
        CHECK (find (layout, Scope::pianoRoll, key ('e', cmd | shift | alt)) == Action::exportPatternMidi);
        CHECK (find (layout, Scope::arrangement, key ('m', cmd | alt)) == Action::mergeMidiClips);
    }
}

TEST_CASE ("v5.1 Routing workspace actions are remappable and preserve F2, Ctrl+G, Ctrl+A, Delete, Esc", "[keys][routing]")
{
    ScopedOverrideReset guard;

    for (const auto layout : { Layout::fl, Layout::classic })
    {
        CHECK (find (layout, Scope::global, key (juce::KeyPress::F2Key)) == Action::routing);
        CHECK (find (layout, Scope::routing, key (juce::KeyPress::F2Key, shift)) == Action::routingMaximize);
        CHECK (find (layout, Scope::routing, key ('l', alt)) == Action::routingArrange);
        CHECK (find (layout, Scope::routing, key ('0', alt)) == Action::routingFitAll);
        CHECK (find (layout, Scope::routing, key ('g', cmd | shift)) == Action::routingCreateVisualGroup);
        // Ctrl+G is preserved in Graph for Route to a new group (never claimed by routing scope)
        CHECK_FALSE (find (layout, Scope::routing, key ('g', cmd)).has_value());
        CHECK_FALSE (find (layout, Scope::routing, key ('a', cmd)).has_value());
    }

    CHECK (scopeFromId ("routing") == Scope::routing);
    CHECK (actionFromId ("routingMaximize") == Action::routingMaximize);
    CHECK (actionFromId ("routingArrange") == Action::routingArrange);
    CHECK (actionFromId ("routingFitAll") == Action::routingFitAll);
    CHECK (actionFromId ("routingCreateVisualGroup") == Action::routingCreateVisualGroup);

    setOverride (Scope::routing, Action::routingMaximize, key ('m', cmd | alt));
    const auto json = serializeOverridesJson();
    resetAllOverrides();
    REQUIRE (deserializeOverridesJson (json));
    CHECK (find (Layout::fl, Scope::routing, key ('m', cmd | alt)) == Action::routingMaximize);
}
