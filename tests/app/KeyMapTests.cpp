#include <KeyMap.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms::app::keys;

namespace
{
    juce::KeyPress key (int code, juce::ModifierKeys mods = {}) { return juce::KeyPress (code, mods, 0); }
    const auto cmd = juce::ModifierKeys::commandModifier;
    const auto shift = juce::ModifierKeys::shiftModifier;
    const auto alt = juce::ModifierKeys::altModifier;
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
