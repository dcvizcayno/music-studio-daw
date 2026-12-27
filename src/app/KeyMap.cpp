#include "KeyMap.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ms::app::keys
{
    namespace
    {
        constexpr int flOnly = 1, classicOnly = 2, both = 3;

        const auto cmd = juce::ModifierKeys::commandModifier;
        const auto shift = juce::ModifierKeys::shiftModifier;
        const auto alt = juce::ModifierKeys::altModifier;
        const auto ctrl = juce::ModifierKeys::ctrlModifier;   // the real Control key (differs from Cmd on macOS only)

        constexpr int keyModifierMask = juce::ModifierKeys::commandModifier
                                      | juce::ModifierKeys::ctrlModifier
                                      | juce::ModifierKeys::altModifier
                                      | juce::ModifierKeys::shiftModifier;

        juce::String keyName (int code)
        {
            using K = juce::KeyPress;
            if (code >= K::F1Key && code <= K::F12Key)  // F-keys are consecutive in JUCE on every platform
                return "F" + juce::String (code - K::F1Key + 1);
            if (code == K::spaceKey)          return "Space";
            if (code == K::homeKey)           return "Home";
            if (code == K::endKey)            return "End";
            if (code == K::pageUpKey)         return "PgUp";
            if (code == K::pageDownKey)       return "PgDn";
            if (code == K::insertKey)         return "Insert";
            if (code == K::deleteKey)         return "Delete";
            if (code == K::backspaceKey)      return "Backspace";
            if (code == K::escapeKey)         return "Esc";
            if (code == K::upKey)             return "Up";
            if (code == K::leftKey)           return "Left";
            if (code == K::rightKey)          return "Right";
            if (code == K::downKey)           return "Down";
            if (code == K::tabKey)            return "Tab";
            if (code == K::returnKey)         return "Enter";
            if (code == K::numberPadAdd)      return "Numpad +";
            if (code == K::numberPadSubtract) return "Numpad -";
            if (code == K::numberPadMultiply) return "Numpad *";
            if (code == K::numberPadDivide)   return "Numpad /";
            if (code >= K::numberPad0 && code <= K::numberPad9)
                return "Numpad " + juce::String (code - K::numberPad0);
            if (code > 0 && code < 0x10000)
                return juce::String::charToString (static_cast<juce::juce_wchar> (code)).toUpperCase();
            return "Key " + juce::String (code);
        }

        juce::String keyText (const juce::KeyPress& k)
        {
            if (! k.isValid())
                return {};
            juce::String s;
            const auto m = k.getModifiers();
           #if JUCE_MAC
            if (m.isCtrlDown())    s << "Ctrl+";
            if (m.isCommandDown()) s << "Cmd+";
            if (m.isAltDown())     s << "Opt+";
           #else
            if (m.isCommandDown()) s << "Ctrl+";
            if (m.isAltDown())     s << "Alt+";
           #endif
            if (m.isShiftDown())   s << "Shift+";
            return s + keyName (k.getKeyCode());
        }

        struct Row
        {
            int layouts;
            Scope scope;
            Action action;
            juce::KeyPress key;
        };

        juce::KeyPress k (int code, juce::ModifierKeys mods = {}) { return juce::KeyPress (code, mods, 0); }

        using OverrideKey = std::pair<Scope, Action>;

        std::map<OverrideKey, juce::KeyPress>& overrideStore()
        {
            static std::map<OverrideKey, juce::KeyPress> store;
            return store;
        }

        struct ActionIdPair { Action action; const char* id; };

        const std::vector<ActionIdPair>& actionIdTable()
        {
            static const std::vector<ActionIdPair> pairs {
                { Action::play, "play" },
                { Action::record, "record" },
                { Action::songPatternMode, "songPatternMode" },
                { Action::loop, "loop" },
                { Action::metronome, "metronome" },
                { Action::goToStart, "goToStart" },
                { Action::previousMarker, "previousMarker" },
                { Action::nextMarker, "nextMarker" },
                { Action::loopIn, "loopIn" },
                { Action::loopOut, "loopOut" },
                { Action::panic, "panic" },
                { Action::newSong, "newSong" },
                { Action::open, "open" },
                { Action::save, "save" },
                { Action::saveAs, "saveAs" },
                { Action::saveNewVersion, "saveNewVersion" },
                { Action::exportDialog, "exportDialog" },
                { Action::exportWav, "exportWav" },
                { Action::exportMp3, "exportMp3" },
                { Action::importMidi, "importMidi" },
                { Action::importAudio, "importAudio" },
                { Action::undo, "undo" },
                { Action::undoStep, "undoStep" },
                { Action::redo, "redo" },
                { Action::setup, "setup" },
                { Action::quit, "quit" },
                { Action::nextPattern, "nextPattern" },
                { Action::previousPattern, "previousPattern" },
                { Action::nextEmptyPattern, "nextEmptyPattern" },
                { Action::toggleArrangement, "toggleArrangement" },
                { Action::maximiseArrangement, "maximiseArrangement" },
                { Action::cycleDock, "cycleDock" },
                { Action::pluginPicker, "pluginPicker" },
                { Action::browser, "browser" },
                { Action::rack, "rack" },
                { Action::pianoRoll, "pianoRoll" },
                { Action::mixer, "mixer" },
                { Action::takes, "takes" },
                { Action::audioEditor, "audioEditor" },
                { Action::looper, "looper" },
                { Action::score, "score" },
                { Action::routing, "routing" },
                { Action::coProducer, "coProducer" },
                { Action::commandPalette, "commandPalette" },
                { Action::addMarker, "addMarker" },
                { Action::addAudioTrack, "addAudioTrack" },
                { Action::addMidiTrack, "addMidiTrack" },
                { Action::typingKeyboard, "typingKeyboard" },
                { Action::duplicate, "duplicate" },
                { Action::deselect, "deselect" },
                { Action::selectAll, "selectAll" },
                { Action::quickQuantize, "quickQuantize" },
                { Action::quantizeMenu, "quantizeMenu" },
                { Action::transposeUp, "transposeUp" },
                { Action::transposeDown, "transposeDown" },
                { Action::octaveUp, "octaveUp" },
                { Action::octaveDown, "octaveDown" },
                { Action::toolDraw, "toolDraw" },
                { Action::toolPaint, "toolPaint" },
                { Action::toolDelete, "toolDelete" },
                { Action::toolMute, "toolMute" },
                { Action::toolSlice, "toolSlice" },
                { Action::toolSelect, "toolSelect" },
                { Action::toolZoom, "toolZoom" },
                { Action::quickLegato, "quickLegato" },
                { Action::quickChop, "quickChop" },
                { Action::chopTool, "chopTool" },
                { Action::glueNotes, "glueNotes" },
                { Action::arpeggiateTool, "arpeggiateTool" },
                { Action::strumTool, "strumTool" },
                { Action::flamTool, "flamTool" },
                { Action::limitTool, "limitTool" },
                { Action::flipTool, "flipTool" },
                { Action::randomizeTool, "randomizeTool" },
                { Action::scaleLevelsTool, "scaleLevelsTool" },
                { Action::lfoTool, "lfoTool" },
                { Action::progressionTool, "progressionTool" },
                { Action::exportMidi, "exportMidi" },
                { Action::importPatternMidi, "importPatternMidi" },
                { Action::exportPatternMidi, "exportPatternMidi" },
                { Action::colourToSelection, "colourToSelection" },
                { Action::selectByColour, "selectByColour" },
                { Action::cycleLane, "cycleLane" },
                { Action::routeToFreeMixerTracks, "routeToFreeMixerTracks" },
                { Action::cloneChannels, "cloneChannels" },
                { Action::moveChannelUp, "moveChannelUp" },
                { Action::moveChannelDown, "moveChannelDown" },
                { Action::groupChannels, "groupChannels" },
                { Action::rotateLeft, "rotateLeft" },
                { Action::rotateRight, "rotateRight" },
                { Action::browserSearch, "browserSearch" },
                { Action::nextSampleToChannel, "nextSampleToChannel" },
                { Action::previousSampleToChannel, "previousSampleToChannel" },
                { Action::renameMixerChannel, "renameMixerChannel" },
                { Action::moveMixerChannelLeft, "moveMixerChannelLeft" },
                { Action::moveMixerChannelRight, "moveMixerChannelRight" },
                { Action::stepEdit, "stepEdit" },
                { Action::pickerPanel, "pickerPanel" },
                { Action::groupClips, "groupClips" },
                { Action::ungroupClips, "ungroupClips" },
                { Action::consolidate, "consolidate" },
                { Action::consolidateFromStart, "consolidateFromStart" },
                { Action::mergeMidiClips, "mergeMidiClips" },
                { Action::groupTracks, "groupTracks" },
                { Action::ungroupTracks, "ungroupTracks" },
                { Action::routingMaximize, "routingMaximize" },
                { Action::routingArrange, "routingArrange" },
                { Action::routingFitAll, "routingFitAll" },
                { Action::routingCreateVisualGroup, "routingCreateVisualGroup" },
            };
            return pairs;
        }

        std::vector<Row> table()
        {
            using K = juce::KeyPress;
            const auto g = Scope::global, pr = Scope::pianoRoll, ar = Scope::arrangement, rk = Scope::rack;
            std::vector<Row> rows {
                // Transport
                { both, g, Action::play, k (K::spaceKey) },
                { both, g, Action::record, k ('r') },
                { flOnly, g, Action::songPatternMode, k ('l') },
                { flOnly, g, Action::loop, k ('l', alt) },
                { classicOnly, g, Action::loop, k ('l') },
                { flOnly, g, Action::metronome, k ('m', cmd) },
                { both, g, Action::metronome, k ('m') },
                { both, g, Action::goToStart, k (K::homeKey) },
                { both, g, Action::previousMarker, k ('[') },
                { both, g, Action::nextMarker, k (']') },
                { both, g, Action::loopIn, k ('i') },
                { both, g, Action::loopOut, k ('o') },
                { flOnly, g, Action::panic, k ('h', cmd) },
                { both, g, Action::panic, k ('.', cmd) },
                { both, g, Action::panic, k ('p', cmd | shift) },

                // Song and files
                { flOnly, g, Action::newSong, k ('n', cmd | shift) },
                { classicOnly, g, Action::newSong, k ('n', cmd) },
                { flOnly, g, Action::saveNewVersion, k ('n', cmd) },
                { both, g, Action::open, k ('o', cmd) },
                { both, g, Action::save, k ('s', cmd) },
                { both, g, Action::saveAs, k ('s', cmd | shift) },
                { flOnly, g, Action::exportWav, k ('r', cmd) },
                { flOnly, g, Action::exportMp3, k ('r', cmd | shift) },
                { classicOnly, g, Action::exportDialog, k ('e', cmd) },   // FL keys: Ctrl+E is step edit (ADR-0072)
                { flOnly, g, Action::stepEdit, k ('e', cmd) },
                { both, g, Action::importMidi, k ('i', cmd) },
                { both, g, Action::importAudio, k ('i', cmd | shift) },
                { both, g, Action::undo, k ('z', cmd) },
                { flOnly, g, Action::undoStep, k ('z', cmd | alt) },
                { both, g, Action::redo, k ('z', cmd | shift) },
                { both, g, Action::redo, k ('y', cmd) },
                { both, g, Action::setup, k (',', cmd) },
               #if ! JUCE_MAC
                { classicOnly, g, Action::quit, k ('q', cmd) },   // FL keys: Ctrl+Q quantizes; quit with Alt+F4 or the File menu
               #endif

                // Patterns
                { both, g, Action::nextPattern, k (K::numberPadAdd) },
                { both, g, Action::previousPattern, k (K::numberPadSubtract) },
                { flOnly, g, Action::nextEmptyPattern, k (K::F4Key) },

                // Windows
                { flOnly, g, Action::toggleArrangement, k (K::F5Key) },
                { flOnly, g, Action::maximiseArrangement, k (K::returnKey) },
                { flOnly, g, Action::cycleDock, k (K::tabKey) },
                { flOnly, g, Action::pluginPicker, k (K::F8Key) },
                { flOnly, g, Action::browser, k (K::F8Key, alt) },
                { classicOnly, g, Action::browser, k ('b') },
                { both, g, Action::rack, k (K::F6Key) },
                { both, g, Action::pianoRoll, k (K::F7Key) },
                { both, g, Action::mixer, k (K::F9Key) },
                { flOnly, g, Action::takes, k (K::F8Key, shift) },
                { classicOnly, g, Action::takes, k (K::F8Key) },
                { flOnly, g, Action::audioEditor, k (K::F5Key, shift) },
                { classicOnly, g, Action::audioEditor, k (K::F5Key) },
                { flOnly, g, Action::looper, k (K::F4Key, shift) },
                { classicOnly, g, Action::looper, k (K::F4Key) },
                { both, g, Action::score, k (K::F3Key) },
                { both, g, Action::routing, k (K::F2Key) },
                { both, g, Action::coProducer, k (K::spaceKey, cmd | shift) },
                { both, g, Action::commandPalette, k ('k', cmd) },
                { both, g, Action::browserSearch, k ('f', cmd) },
                { both, g, Action::pickerPanel, k ('p', alt) },

                // Editing
                { flOnly, g, Action::addMarker, k ('t', alt) },
                { classicOnly, g, Action::addMarker, k ('m', cmd) },
                { flOnly, g, Action::addAudioTrack, k ('t', cmd | alt) },
                { classicOnly, g, Action::addAudioTrack, k ('t', cmd) },
                { both, g, Action::addMidiTrack, k ('t', cmd | shift) },
                { flOnly, g, Action::typingKeyboard, k ('t', cmd) },

                // Piano roll
                { flOnly, pr, Action::duplicate, k ('b', cmd) },
                { classicOnly, pr, Action::duplicate, k ('d', cmd) },
                { flOnly, pr, Action::deselect, k ('d', cmd) },
                { both, pr, Action::selectAll, k ('a', cmd) },
               #if JUCE_MAC
                { flOnly, pr, Action::quickQuantize, k ('q', ctrl) },
                { flOnly, pr, Action::quickQuantize, k ('q', cmd | alt) },
               #else
                { flOnly, pr, Action::quickQuantize, k ('q', ctrl) },
               #endif
                { classicOnly, pr, Action::quickQuantize, k ('q') },
                { flOnly, pr, Action::quantizeMenu, k ('q', alt) },
                { both, pr, Action::transposeUp, k (K::upKey) },
                { both, pr, Action::transposeDown, k (K::downKey) },
                { flOnly, pr, Action::transposeUp, k (K::upKey, shift) },
                { flOnly, pr, Action::transposeDown, k (K::downKey, shift) },
                { both, pr, Action::octaveUp, k (K::upKey, cmd) },
                { both, pr, Action::octaveDown, k (K::downKey, cmd) },
                { classicOnly, pr, Action::octaveUp, k (K::upKey, shift) },
                { classicOnly, pr, Action::octaveDown, k (K::downKey, shift) },

                // Piano roll tools (ADR-0068; the FL manual's Tools and Edit menu keys, the same in both layouts)
                { both, pr, Action::quickLegato, k ('l', cmd) },
                { both, pr, Action::quickChop, k ('u', cmd) },
                { both, pr, Action::chopTool, k ('u', alt) },
                { both, pr, Action::glueNotes, k ('g', cmd) },
                { both, pr, Action::arpeggiateTool, k ('a', alt) },
                { both, pr, Action::strumTool, k ('s', alt) },
                { both, pr, Action::flamTool, k ('f', alt) },
                { both, pr, Action::limitTool, k ('k', alt) },
                { both, pr, Action::flipTool, k ('y', alt) },
                { both, pr, Action::randomizeTool, k ('r', alt) },
                { both, pr, Action::scaleLevelsTool, k ('x', alt) },
                { both, pr, Action::lfoTool, k ('o', alt) },
                { both, pr, Action::progressionTool, k ('e', alt) },
                { both, pr, Action::exportMidi, k ('m', cmd | shift) },
                { both, pr, Action::colourToSelection, k ('c', alt) },
                { both, pr, Action::selectByColour, k ('c', shift) },
                { both, pr, Action::cycleLane, k ('f', shift) },
                { both, pr, Action::rotateLeft, k (K::leftKey, cmd | shift) },
                { both, pr, Action::rotateRight, k (K::rightKey, cmd | shift) },

                // Arrangement
                { flOnly, ar, Action::duplicate, k ('b', cmd) },
                { both, ar, Action::duplicate, k ('d', cmd) },
                { both, ar, Action::selectAll, k ('a', cmd) },
                // FL playlist (ADR-0072): Shift+G groups clips, Alt+G ungroups, Ctrl+Alt+C consolidates
                { both, ar, Action::groupClips, k ('g', shift) },
                { both, ar, Action::ungroupClips, k ('g', alt) },
                // Track groups (ADR-0090): Ctrl+G groups the picked tracks, Ctrl+Shift+G ungroups
                { both, ar, Action::groupTracks, k ('g', cmd) },
                { both, ar, Action::ungroupTracks, k ('g', cmd | shift) },
                { both, ar, Action::consolidate, k ('c', cmd | alt) },
                { both, ar, Action::consolidateFromStart, k ('c', cmd | alt | shift) },

                // Rack (FL: Alt+C clones, Alt+Up/Down moves, Ctrl+L routes to free mixer tracks,
                // Shift+Ctrl+Left/Right rotates)
                { flOnly, rk, Action::routeToFreeMixerTracks, k ('l', cmd) },
                { flOnly, rk, Action::cloneChannels, k ('c', alt) },
                { flOnly, rk, Action::moveChannelUp, k (K::upKey, alt) },
                { flOnly, rk, Action::moveChannelDown, k (K::downKey, alt) },
                { flOnly, rk, Action::rotateLeft, k (K::leftKey, cmd | shift) },
                { flOnly, rk, Action::rotateRight, k (K::rightKey, cmd | shift) },

                // Browser (FL: Shift+Up/Down sends the previous or next sample to the selected channel)
                { both, Scope::browser, Action::previousSampleToChannel, k (K::upKey, shift) },
                { both, Scope::browser, Action::nextSampleToChannel, k (K::downKey, shift) },

                // Mixer (FL: F2 renames the selected track, Alt+Left/Right moves it, Ctrl+A selects all)
                { flOnly, Scope::mixer, Action::renameMixerChannel, k (K::F2Key) },
                { both, Scope::mixer, Action::moveMixerChannelLeft, k (K::leftKey, alt) },
                { both, Scope::mixer, Action::moveMixerChannelRight, k (K::rightKey, alt) },
                { both, Scope::mixer, Action::selectAll, k ('a', cmd) },

                // Routing workspace (v5.1 — remappable, never collides with F2, Ctrl+G, Ctrl+A, Delete, Esc)
                { both, Scope::routing, Action::routingMaximize, k (K::F2Key, shift) },
                { both, Scope::routing, Action::routingArrange, k ('l', alt) },
                { both, Scope::routing, Action::routingFitAll, k ('0', alt) },
                { both, Scope::routing, Action::routingCreateVisualGroup, k ('g', cmd | shift) },
            };

            // Single-key tools, the same in the piano roll and the arrangement (FL: P B D T C E Z).
            const std::pair<int, Action> tools[] { { 'p', Action::toolDraw }, { 'b', Action::toolPaint }, { 'd', Action::toolDelete },
                                                   { 't', Action::toolMute }, { 'c', Action::toolSlice }, { 'e', Action::toolSelect },
                                                   { 'z', Action::toolZoom } };
            for (const auto scope : { pr, ar })
                for (const auto& [key, action] : tools)
                    rows.push_back ({ flOnly, scope, action, k (key) });
            return rows;
        }

        std::vector<Binding> build (Layout layout)
        {
            const auto bit = layout == Layout::fl ? flOnly : classicOnly;
            std::vector<Binding> out;
            for (const auto& r : table())
                if ((r.layouts & bit) != 0)
                    out.push_back ({ r.scope, r.action, r.key, keyText (r.key) });
            return out;
        }

        bool isWordBoundary (const juce::String& text, int index)
        {
            if (index <= 0)
                return true;
            const auto prev = text[index - 1];
            return prev == ' ' || prev == '/' || prev == '-' || prev == '_' || prev == ':' || prev == '(' || prev == '.';
        }

        int scoreFuzzySubsequence (const juce::String& targetLower, const juce::String& token,
                                   std::vector<int>* outIndices)
        {
            const int tLen = targetLower.length();
            const int qLen = token.length();
            if (qLen == 0 || qLen > tLen)
                return 0;

            std::vector<int> indices;
            indices.reserve (static_cast<std::size_t> (qLen));

            int pos = 0;
            for (int qi = 0; qi < qLen; ++qi)
            {
                const auto ch = token[qi];
                int found = -1;
                // Prefer a word-boundary hit over an earlier mid-word hit when available.
                int firstHit = -1;
                for (int ti = pos; ti < tLen; ++ti)
                {
                    if (targetLower[ti] == ch)
                    {
                        if (firstHit < 0)
                            firstHit = ti;
                        if (isWordBoundary (targetLower, ti) || (qi > 0 && ti == indices.back() + 1))
                        {
                            found = ti;
                            break;
                        }
                    }
                }
                if (found < 0)
                    found = firstHit;
                if (found < 0)
                    return 0;
                indices.push_back (found);
                pos = found + 1;
            }

            int score = 100;
            for (std::size_t i = 0; i < indices.size(); ++i)
            {
                if (isWordBoundary (targetLower, indices[i]))
                    score += 35;
                if (i > 0)
                {
                    const int gap = indices[i] - indices[i - 1] - 1;
                    if (gap == 0)
                        score += 25;
                    else
                        score -= std::min (20, gap * 2);
                }
            }
            score -= std::min (20, indices.front());
            score = std::max (20, score);

            if (outIndices != nullptr)
                for (const int idx : indices)
                    outIndices->push_back (idx);
            return score;
        }

        int scoreTokenAgainstTitle (const juce::String& titleLower, const juce::String& token,
                                    std::vector<int>* matchedIndices)
        {
            if (titleLower == token)
            {
                if (matchedIndices != nullptr)
                    for (int i = 0; i < titleLower.length(); ++i)
                        matchedIndices->push_back (i);
                return 1000;
            }
            if (titleLower.startsWith (token))
            {
                if (matchedIndices != nullptr)
                    for (int i = 0; i < token.length(); ++i)
                        matchedIndices->push_back (i);
                return 550 - std::min (60, titleLower.length() - token.length());
            }
            // Check contiguous substring at a word boundary first.
            int searchFrom = 0;
            int firstSubstr = -1;
            while (searchFrom <= titleLower.length() - token.length())
            {
                const int idx = titleLower.indexOf (searchFrom, token);
                if (idx < 0)
                    break;
                if (firstSubstr < 0)
                    firstSubstr = idx;
                if (isWordBoundary (titleLower, idx))
                {
                    if (matchedIndices != nullptr)
                        for (int i = 0; i < token.length(); ++i)
                            matchedIndices->push_back (idx + i);
                    return 380 - std::min (40, idx);
                }
                searchFrom = idx + 1;
            }
            if (firstSubstr >= 0)
            {
                if (matchedIndices != nullptr)
                    for (int i = 0; i < token.length(); ++i)
                        matchedIndices->push_back (firstSubstr + i);
                return 260 - std::min (40, firstSubstr);
            }
            return scoreFuzzySubsequence (titleLower, token, matchedIndices);
        }
    }

    const char* layoutId (Layout l) noexcept { return l == Layout::classic ? "classic" : "fl"; }
    Layout layoutFromId (const juce::String& id) noexcept { return id == "classic" ? Layout::classic : Layout::fl; }
    const char* layoutName (Layout l) noexcept
    {
        return l == Layout::classic ? "Music Studio classic keys" : "FL Studio keys";
    }

    const char* scopeId (Scope s) noexcept
    {
        switch (s)
        {
            case Scope::global:      return "global";
            case Scope::pianoRoll:   return "pianoRoll";
            case Scope::arrangement: return "arrangement";
            case Scope::rack:        return "rack";
            case Scope::browser:     return "browser";
            case Scope::mixer:       return "mixer";
            case Scope::routing:     return "routing";
        }
        return "global";
    }

    std::optional<Scope> scopeFromId (const juce::String& id) noexcept
    {
        if (id == "global")      return Scope::global;
        if (id == "pianoRoll")   return Scope::pianoRoll;
        if (id == "arrangement") return Scope::arrangement;
        if (id == "rack")        return Scope::rack;
        if (id == "browser")     return Scope::browser;
        if (id == "mixer")       return Scope::mixer;
        if (id == "routing")     return Scope::routing;
        return std::nullopt;
    }

    const char* scopeName (Scope s) noexcept
    {
        switch (s)
        {
            case Scope::global:      return "Everywhere";
            case Scope::pianoRoll:   return "Piano roll";
            case Scope::arrangement: return "Arrangement";
            case Scope::rack:        return "Instrument rack";
            case Scope::browser:     return "Browser";
            case Scope::mixer:       return "Mixer";
            case Scope::routing:     return "Routing";
        }
        return "Everywhere";
    }

    const char* actionId (Action a) noexcept
    {
        for (const auto& p : actionIdTable())
            if (p.action == a)
                return p.id;
        return "unknown";
    }

    std::optional<Action> actionFromId (const juce::String& id) noexcept
    {
        for (const auto& p : actionIdTable())
            if (id == p.id)
                return p.action;
        return std::nullopt;
    }

    juce::KeyPress normalizeKey (const juce::KeyPress& key)
    {
        if (! key.isValid())
            return {};
        const auto cleanMods = juce::ModifierKeys (key.getModifiers().getRawFlags() & keyModifierMask);
        return juce::KeyPress (key.getKeyCode(), cleanMods, 0);
    }

    juce::String formatKey (const juce::KeyPress& key)
    {
        return keyText (normalizeKey (key));
    }

    const std::vector<ActionInfo>& catalog()
    {
        static const std::vector<ActionInfo> items {
            // Transport
            { Scope::global, Action::play, "global.play", "Transport", "Play / Stop" },
            { Scope::global, Action::record, "global.record", "Transport", "Record" },
            { Scope::global, Action::songPatternMode, "global.songPatternMode", "Transport", "Switch Pattern / Song Mode" },
            { Scope::global, Action::loop, "global.loop", "Transport", "Toggle Loop" },
            { Scope::global, Action::metronome, "global.metronome", "Transport", "Toggle Metronome" },
            { Scope::global, Action::goToStart, "global.goToStart", "Transport", "Go to Start" },
            { Scope::global, Action::previousMarker, "global.previousMarker", "Transport", "Previous Marker" },
            { Scope::global, Action::nextMarker, "global.nextMarker", "Transport", "Next Marker" },
            { Scope::global, Action::loopIn, "global.loopIn", "Transport", "Set Loop In at Playhead" },
            { Scope::global, Action::loopOut, "global.loopOut", "Transport", "Set Loop Out at Playhead" },
            { Scope::global, Action::panic, "global.panic", "Transport", "MIDI Panic (All Notes Off)" },

            // File & Song
            { Scope::global, Action::newSong, "global.newSong", "File", "New Song..." },
            { Scope::global, Action::open, "global.open", "File", "Open Song..." },
            { Scope::global, Action::save, "global.save", "File", "Save Song" },
            { Scope::global, Action::saveAs, "global.saveAs", "File", "Save Song As..." },
            { Scope::global, Action::saveNewVersion, "global.saveNewVersion", "File", "Save New Version" },
            { Scope::global, Action::exportDialog, "global.exportDialog", "Export", "Export Audio..." },
            { Scope::global, Action::exportWav, "global.exportWav", "Export", "Export WAV..." },
            { Scope::global, Action::exportMp3, "global.exportMp3", "Export", "Export MP3..." },
            { Scope::global, Action::importMidi, "global.importMidi", "File", "Import MIDI..." },
            { Scope::global, Action::importAudio, "global.importAudio", "File", "Import Audio..." },
            { Scope::global, Action::setup, "global.setup", "Setup", "Open Setup" },
            { Scope::global, Action::quit, "global.quit", "File", "Quit" },

            // Edit (Global)
            { Scope::global, Action::undo, "global.undo", "Edit", "Undo" },
            { Scope::global, Action::undoStep, "global.undoStep", "Edit", "Undo Step by Step" },
            { Scope::global, Action::redo, "global.redo", "Edit", "Redo" },
            { Scope::global, Action::addMarker, "global.addMarker", "Edit", "Add Marker at Playhead" },
            { Scope::global, Action::addAudioTrack, "global.addAudioTrack", "Edit", "Add Audio Track" },
            { Scope::global, Action::addMidiTrack, "global.addMidiTrack", "Edit", "Add MIDI Track" },
            { Scope::global, Action::typingKeyboard, "global.typingKeyboard", "Edit", "Toggle Typing Keyboard to Piano" },
            { Scope::global, Action::stepEdit, "global.stepEdit", "Edit", "Toggle Step Edit" },

            // Patterns
            { Scope::global, Action::nextPattern, "global.nextPattern", "Patterns", "Next Pattern" },
            { Scope::global, Action::previousPattern, "global.previousPattern", "Patterns", "Previous Pattern" },
            { Scope::global, Action::nextEmptyPattern, "global.nextEmptyPattern", "Patterns", "Next Empty Pattern" },

            // Views
            { Scope::global, Action::commandPalette, "global.commandPalette", "Views", "Command Palette..." },
            { Scope::global, Action::toggleArrangement, "global.toggleArrangement", "Views", "Toggle Arrangement" },
            { Scope::global, Action::maximiseArrangement, "global.maximiseArrangement", "Views", "Maximise Arrangement" },
            { Scope::global, Action::cycleDock, "global.cycleDock", "Views", "Cycle Dock View" },
            { Scope::global, Action::pluginPicker, "global.pluginPicker", "Plugins", "Plugin Picker" },
            { Scope::global, Action::browser, "global.browser", "Views", "Toggle Browser" },
            { Scope::global, Action::browserSearch, "global.browserSearch", "Views", "Search Browser" },
            { Scope::global, Action::pickerPanel, "global.pickerPanel", "Views", "Toggle Picker Panel" },
            { Scope::global, Action::rack, "global.rack", "Views", "Instrument Rack" },
            { Scope::global, Action::pianoRoll, "global.pianoRoll", "Views", "Piano Roll" },
            { Scope::global, Action::mixer, "global.mixer", "Mixer", "Show Mixer" },
            { Scope::global, Action::takes, "global.takes", "Views", "Takes & Comping" },
            { Scope::global, Action::audioEditor, "global.audioEditor", "Views", "Audio Editor" },
            { Scope::global, Action::looper, "global.looper", "Views", "Looper" },
            { Scope::global, Action::score, "global.score", "Views", "Sheet Music (Score)" },
            { Scope::global, Action::routing, "global.routing", "Mixer", "Routing Graph & Matrix" },
            { Scope::global, Action::coProducer, "global.coProducer", "Views", "Co-Producer Quick Prompt" },

            // Piano roll
            { Scope::pianoRoll, Action::duplicate, "pianoRoll.duplicate", "Piano Roll", "Duplicate Selection" },
            { Scope::pianoRoll, Action::deselect, "pianoRoll.deselect", "Piano Roll", "Deselect Notes" },
            { Scope::pianoRoll, Action::selectAll, "pianoRoll.selectAll", "Piano Roll", "Select All Notes" },
            { Scope::pianoRoll, Action::quickQuantize, "pianoRoll.quickQuantize", "Piano Roll", "Quick Quantize" },
            { Scope::pianoRoll, Action::quantizeMenu, "pianoRoll.quantizeMenu", "Piano Roll", "Quantize Options..." },
            { Scope::pianoRoll, Action::transposeUp, "pianoRoll.transposeUp", "Piano Roll", "Transpose Up Semitone" },
            { Scope::pianoRoll, Action::transposeDown, "pianoRoll.transposeDown", "Piano Roll", "Transpose Down Semitone" },
            { Scope::pianoRoll, Action::octaveUp, "pianoRoll.octaveUp", "Piano Roll", "Transpose Up Octave" },
            { Scope::pianoRoll, Action::octaveDown, "pianoRoll.octaveDown", "Piano Roll", "Transpose Down Octave" },
            { Scope::pianoRoll, Action::toolDraw, "pianoRoll.toolDraw", "Piano Roll", "Draw Tool" },
            { Scope::pianoRoll, Action::toolPaint, "pianoRoll.toolPaint", "Piano Roll", "Paint Tool" },
            { Scope::pianoRoll, Action::toolDelete, "pianoRoll.toolDelete", "Piano Roll", "Delete Tool" },
            { Scope::pianoRoll, Action::toolMute, "pianoRoll.toolMute", "Piano Roll", "Mute Tool" },
            { Scope::pianoRoll, Action::toolSlice, "pianoRoll.toolSlice", "Piano Roll", "Slice Tool" },
            { Scope::pianoRoll, Action::toolSelect, "pianoRoll.toolSelect", "Piano Roll", "Select Tool" },
            { Scope::pianoRoll, Action::toolZoom, "pianoRoll.toolZoom", "Piano Roll", "Zoom Tool" },
            { Scope::pianoRoll, Action::quickLegato, "pianoRoll.quickLegato", "Piano Roll", "Quick Legato" },
            { Scope::pianoRoll, Action::quickChop, "pianoRoll.quickChop", "Piano Roll", "Quick Chop" },
            { Scope::pianoRoll, Action::chopTool, "pianoRoll.chopTool", "Piano Roll", "Chop Tool..." },
            { Scope::pianoRoll, Action::glueNotes, "pianoRoll.glueNotes", "Piano Roll", "Glue Notes" },
            { Scope::pianoRoll, Action::arpeggiateTool, "pianoRoll.arpeggiateTool", "Piano Roll", "Arpeggiate Tool..." },
            { Scope::pianoRoll, Action::strumTool, "pianoRoll.strumTool", "Piano Roll", "Strum Tool..." },
            { Scope::pianoRoll, Action::flamTool, "pianoRoll.flamTool", "Piano Roll", "Flam Tool..." },
            { Scope::pianoRoll, Action::limitTool, "pianoRoll.limitTool", "Piano Roll", "Limit Key Range..." },
            { Scope::pianoRoll, Action::flipTool, "pianoRoll.flipTool", "Piano Roll", "Flip Notes..." },
            { Scope::pianoRoll, Action::randomizeTool, "pianoRoll.randomizeTool", "Piano Roll", "Randomize Notes..." },
            { Scope::pianoRoll, Action::scaleLevelsTool, "pianoRoll.scaleLevelsTool", "Piano Roll", "Scale Levels..." },
            { Scope::pianoRoll, Action::lfoTool, "pianoRoll.lfoTool", "Piano Roll", "LFO Tool..." },
            { Scope::pianoRoll, Action::progressionTool, "pianoRoll.progressionTool", "Piano Roll", "Chord Progression Tool..." },
            { Scope::pianoRoll, Action::rotateLeft, "pianoRoll.rotateLeft", "Piano Roll", "Rotate Notes Left" },
            { Scope::pianoRoll, Action::rotateRight, "pianoRoll.rotateRight", "Piano Roll", "Rotate Notes Right" },
            { Scope::pianoRoll, Action::colourToSelection, "pianoRoll.colourToSelection", "Piano Roll", "Apply Colour to Selection" },
            { Scope::pianoRoll, Action::selectByColour, "pianoRoll.selectByColour", "Piano Roll", "Select Notes by Colour" },
            { Scope::pianoRoll, Action::cycleLane, "pianoRoll.cycleLane", "Piano Roll", "Cycle Controller Lane" },
            { Scope::pianoRoll, Action::exportMidi, "pianoRoll.exportMidi", "Export", "Export Piano Roll Instrument as MIDI..." },
            { Scope::pianoRoll, Action::importPatternMidi, "pianoRoll.importPatternMidi", "Piano Roll", "Import MIDI File into Pattern..." },
            { Scope::pianoRoll, Action::exportPatternMidi, "pianoRoll.exportPatternMidi", "Export", "Export Entire Pattern as MIDI..." },

            // Arrangement
            { Scope::arrangement, Action::duplicate, "arrangement.duplicate", "Arrangement", "Duplicate Clips" },
            { Scope::arrangement, Action::selectAll, "arrangement.selectAll", "Arrangement", "Select All Clips" },
            { Scope::arrangement, Action::groupClips, "arrangement.groupClips", "Arrangement", "Group Clips" },
            { Scope::arrangement, Action::ungroupClips, "arrangement.ungroupClips", "Arrangement", "Ungroup Clips" },
            { Scope::arrangement, Action::groupTracks, "arrangement.groupTracks", "Arrangement", "Group Tracks" },
            { Scope::arrangement, Action::ungroupTracks, "arrangement.ungroupTracks", "Arrangement", "Ungroup Tracks" },
            { Scope::arrangement, Action::consolidate, "arrangement.consolidate", "Arrangement", "Consolidate Selection to Audio" },
            { Scope::arrangement, Action::consolidateFromStart, "arrangement.consolidateFromStart", "Arrangement", "Consolidate from Song Start" },
            { Scope::arrangement, Action::mergeMidiClips, "arrangement.mergeMidiClips", "Arrangement", "Merge MIDI Clips..." },
            { Scope::arrangement, Action::toolDraw, "arrangement.toolDraw", "Arrangement", "Pen Tool" },
            { Scope::arrangement, Action::toolPaint, "arrangement.toolPaint", "Arrangement", "Paint Tool" },
            { Scope::arrangement, Action::toolDelete, "arrangement.toolDelete", "Arrangement", "Eraser Tool" },
            { Scope::arrangement, Action::toolMute, "arrangement.toolMute", "Arrangement", "Mute Tool" },
            { Scope::arrangement, Action::toolSlice, "arrangement.toolSlice", "Arrangement", "Razor Tool" },
            { Scope::arrangement, Action::toolSelect, "arrangement.toolSelect", "Arrangement", "Range Tool" },
            { Scope::arrangement, Action::toolZoom, "arrangement.toolZoom", "Arrangement", "Zoom Tool" },

            // Rack
            { Scope::rack, Action::routeToFreeMixerTracks, "rack.routeToFreeMixerTracks", "Rack", "Route Selected Instruments to Free Mixer Tracks" },
            { Scope::rack, Action::cloneChannels, "rack.cloneChannels", "Rack", "Clone Selected Instruments" },
            { Scope::rack, Action::moveChannelUp, "rack.moveChannelUp", "Rack", "Move Selected Instruments Up" },
            { Scope::rack, Action::moveChannelDown, "rack.moveChannelDown", "Rack", "Move Selected Instruments Down" },
            { Scope::rack, Action::rotateLeft, "rack.rotateLeft", "Rack", "Rotate Pattern Steps Left" },
            { Scope::rack, Action::rotateRight, "rack.rotateRight", "Rack", "Rotate Pattern Steps Right" },

            // Browser
            { Scope::browser, Action::previousSampleToChannel, "browser.previousSampleToChannel", "Browser", "Previous Sample to Selected Instrument" },
            { Scope::browser, Action::nextSampleToChannel, "browser.nextSampleToChannel", "Browser", "Next Sample to Selected Instrument" },

            // Mixer
            { Scope::mixer, Action::renameMixerChannel, "mixer.renameMixerChannel", "Mixer", "Rename Selected Mixer Channel" },
            { Scope::mixer, Action::moveMixerChannelLeft, "mixer.moveMixerChannelLeft", "Mixer", "Move Selected Mixer Channels Left" },
            { Scope::mixer, Action::moveMixerChannelRight, "mixer.moveMixerChannelRight", "Mixer", "Move Selected Mixer Channels Right" },
            { Scope::mixer, Action::selectAll, "mixer.selectAll", "Mixer", "Select All Mixer Channels" },

            // Routing workspace (v5.1)
            { Scope::routing, Action::routingMaximize, "routing.routingMaximize", "Routing", "Maximize / Restore Routing" },
            { Scope::routing, Action::routingArrange, "routing.routingArrange", "Routing", "Arrange Routing Layout" },
            { Scope::routing, Action::routingFitAll, "routing.routingFitAll", "Routing", "Fit All Routing Nodes" },
            { Scope::routing, Action::routingCreateVisualGroup, "routing.routingCreateVisualGroup", "Routing", "Create Routing Visual Group" },
        };
        return items;
    }

    juce::String actionTitle (Scope scope, Action action)
    {
        for (const auto& info : catalog())
            if (info.scope == scope && info.action == action)
                return info.title;
        for (const auto& info : catalog())
            if (info.action == action)
                return info.title;
        return actionId (action);
    }

    juce::String actionCategory (Scope scope, Action action)
    {
        for (const auto& info : catalog())
            if (info.scope == scope && info.action == action)
                return info.category;
        return scopeName (scope);
    }

    const std::vector<Binding>& bindings (Layout layout)
    {
        static const auto fl = build (Layout::fl);
        static const auto classic = build (Layout::classic);
        return layout == Layout::fl ? fl : classic;
    }

    std::vector<Binding> effectiveBindings (Layout layout)
    {
        const auto& overrides = overrideStore();
        std::vector<Binding> out;
        out.reserve (bindings (layout).size() + overrides.size());

        // User overrides come first so they take precedence in lookups and display.
        for (const auto& [keyPair, keyPress] : overrides)
        {
            if (keyPress.isValid())
                out.push_back ({ keyPair.first, keyPair.second, keyPress, formatKey (keyPress) });
        }

        // Default bindings for any (scope, action) that is NOT overridden.
        for (const auto& b : bindings (layout))
        {
            if (overrides.find ({ b.scope, b.action }) == overrides.end())
                out.push_back (b);
        }
        return out;
    }

    std::optional<Action> find (Layout layout, Scope scope, const juce::KeyPress& key)
    {
        if (! key.isValid())
            return std::nullopt;

        const auto& overrides = overrideStore();
        // 1. User overrides take precedence over default layout bindings.
        for (const auto& [keyPair, overrideKey] : overrides)
            if (keyPair.first == scope && overrideKey == key)
                return keyPair.second;

        // 2. Fall back to un-overridden default layout bindings.
        for (const auto& b : bindings (layout))
        {
            if (b.scope != scope)
                continue;
            if (overrides.find ({ b.scope, b.action }) != overrides.end())
                continue;
            if (b.key == key)
                return b.action;
        }
        return std::nullopt;
    }

    juce::String keyFor (Layout layout, Scope scope, Action action)
    {
        const auto& overrides = overrideStore();
        if (const auto it = overrides.find ({ scope, action }); it != overrides.end())
            return formatKey (it->second);
        return defaultKeyFor (layout, scope, action);
    }

    juce::String defaultKeyFor (Layout layout, Scope scope, Action action)
    {
        for (const auto& b : bindings (layout))
            if (b.scope == scope && b.action == action)
                return b.keyText;
        return {};
    }

    juce::String withKey (const juce::String& text, Layout layout, Scope scope, Action action)
    {
        const auto key = keyFor (layout, scope, action);
        return key.isEmpty() ? text : text + " (" + key + ")";
    }

    juce::String describe (Layout layout)
    {
        struct Line { Scope scope; Action action; const char* text; };
        static const Line lines[] {
            { Scope::global, Action::commandPalette, "command palette (search any command)" },
            { Scope::global, Action::play, "play or stop" },
            { Scope::global, Action::record, "record" },
            { Scope::global, Action::songPatternMode, "switch Pattern and Song mode" },
            { Scope::global, Action::loop, "loop" },
            { Scope::global, Action::metronome, "metronome" },
            { Scope::global, Action::goToStart, "go to start" },
            { Scope::global, Action::loopIn, "loop in at the playhead" },
            { Scope::global, Action::loopOut, "loop out at the playhead" },
            { Scope::global, Action::previousMarker, "previous marker" },
            { Scope::global, Action::nextMarker, "next marker" },
            { Scope::global, Action::panic, "stop all sound (MIDI panic)" },
            { Scope::global, Action::newSong, "new song" },
            { Scope::global, Action::open, "open" },
            { Scope::global, Action::save, "save" },
            { Scope::global, Action::saveAs, "save as" },
            { Scope::global, Action::saveNewVersion, "save new version" },
            { Scope::global, Action::exportWav, "export WAV" },
            { Scope::global, Action::exportMp3, "export MP3" },
            { Scope::global, Action::exportDialog, "export" },
            { Scope::global, Action::importMidi, "import MIDI" },
            { Scope::global, Action::importAudio, "import audio" },
            { Scope::global, Action::undo, "undo" },
            { Scope::global, Action::undoStep, "undo step by step" },
            { Scope::global, Action::redo, "redo" },
            { Scope::global, Action::setup, "setup" },
            { Scope::global, Action::quit, "quit" },
            { Scope::global, Action::nextPattern, "next pattern" },
            { Scope::global, Action::previousPattern, "previous pattern" },
            { Scope::global, Action::nextEmptyPattern, "next empty pattern" },
            { Scope::global, Action::toggleArrangement, "show or hide the arrangement" },
            { Scope::global, Action::maximiseArrangement, "arrangement full height" },
            { Scope::global, Action::cycleDock, "next dock view" },
            { Scope::global, Action::pluginPicker, "instrument and plugin picker" },
            { Scope::global, Action::browser, "browser" },
            { Scope::global, Action::rack, "instrument rack" },
            { Scope::global, Action::pianoRoll, "piano roll" },
            { Scope::global, Action::mixer, "mixer" },
            { Scope::global, Action::takes, "takes" },
            { Scope::global, Action::audioEditor, "audio editor" },
            { Scope::global, Action::looper, "looper" },
            { Scope::global, Action::score, "sheet music" },
            { Scope::global, Action::routing, "routing" },
            { Scope::global, Action::coProducer, "co-producer" },
            { Scope::global, Action::browserSearch, "search the browser" },
            { Scope::global, Action::addMarker, "add marker" },
            { Scope::global, Action::addAudioTrack, "add audio track" },
            { Scope::global, Action::addMidiTrack, "add MIDI track" },
            { Scope::global, Action::typingKeyboard, "typing keyboard plays notes (in every view)" },
            { Scope::global, Action::stepEdit, "step edit: notes you play go in at the cursor" },
            { Scope::global, Action::pickerPanel, "picker panel (patterns and audio)" },
            { Scope::arrangement, Action::groupClips, "group clips" },
            { Scope::arrangement, Action::ungroupClips, "ungroup clips" },
            { Scope::arrangement, Action::groupTracks, "group tracks (sum, link, fold)" },
            { Scope::arrangement, Action::ungroupTracks, "ungroup tracks" },
            { Scope::arrangement, Action::consolidate, "consolidate to audio from the selection start" },
            { Scope::arrangement, Action::consolidateFromStart, "consolidate to audio from the song start" },
            { Scope::pianoRoll, Action::duplicate, "duplicate the selection" },
            { Scope::pianoRoll, Action::deselect, "deselect" },
            { Scope::pianoRoll, Action::quickQuantize, "quick quantize" },
            { Scope::pianoRoll, Action::quantizeMenu, "quantize options" },
            { Scope::pianoRoll, Action::transposeUp, "up a semitone (or a scale step)" },
            { Scope::pianoRoll, Action::octaveUp, "up an octave" },
            { Scope::pianoRoll, Action::toolDraw, "draw tool" },
            { Scope::pianoRoll, Action::toolPaint, "paint tool" },
            { Scope::pianoRoll, Action::toolDelete, "delete tool" },
            { Scope::pianoRoll, Action::toolMute, "mute tool" },
            { Scope::pianoRoll, Action::toolSlice, "slice tool" },
            { Scope::pianoRoll, Action::toolSelect, "select tool" },
            { Scope::pianoRoll, Action::toolZoom, "zoom tool" },
            { Scope::pianoRoll, Action::quickLegato, "quick legato" },
            { Scope::pianoRoll, Action::quickChop, "quick chop (by the snap)" },
            { Scope::pianoRoll, Action::chopTool, "chop with a rhythm" },
            { Scope::pianoRoll, Action::glueNotes, "glue touching notes" },
            { Scope::pianoRoll, Action::arpeggiateTool, "arpeggiate" },
            { Scope::pianoRoll, Action::strumTool, "strum" },
            { Scope::pianoRoll, Action::flamTool, "flam" },
            { Scope::pianoRoll, Action::limitTool, "limit to a key range" },
            { Scope::pianoRoll, Action::flipTool, "flip" },
            { Scope::pianoRoll, Action::randomizeTool, "randomize" },
            { Scope::pianoRoll, Action::scaleLevelsTool, "scale levels" },
            { Scope::pianoRoll, Action::lfoTool, "LFO" },
            { Scope::pianoRoll, Action::progressionTool, "chord progression and riff" },
            { Scope::pianoRoll, Action::rotateLeft, "rotate notes left" },
            { Scope::pianoRoll, Action::rotateRight, "rotate notes right" },
            { Scope::pianoRoll, Action::colourToSelection, "give the selection the note colour" },
            { Scope::pianoRoll, Action::selectByColour, "select notes of the note colour" },
            { Scope::pianoRoll, Action::cycleLane, "next lane target (velocity, pan, release ...)" },
            { Scope::pianoRoll, Action::exportMidi, "export the piano roll as a MIDI file" },
            { Scope::arrangement, Action::duplicate, "duplicate the selection" },
            { Scope::arrangement, Action::toolDraw, "pen tool" },
            { Scope::arrangement, Action::toolPaint, "paint tool" },
            { Scope::arrangement, Action::toolDelete, "eraser tool" },
            { Scope::arrangement, Action::toolMute, "mute tool" },
            { Scope::arrangement, Action::toolSlice, "razor tool" },
            { Scope::arrangement, Action::toolSelect, "range tool" },
            { Scope::arrangement, Action::toolZoom, "zoom tool" },
            { Scope::rack, Action::routeToFreeMixerTracks, "route selected instruments to free mixer channels" },
            { Scope::rack, Action::cloneChannels, "clone selected instruments" },
            { Scope::rack, Action::moveChannelUp, "move selected instruments up" },
            { Scope::rack, Action::moveChannelDown, "move selected instruments down" },
            { Scope::rack, Action::rotateLeft, "rotate steps left" },
            { Scope::rack, Action::rotateRight, "rotate steps right" },
            { Scope::browser, Action::previousSampleToChannel, "previous sample to the selected instrument" },
            { Scope::browser, Action::nextSampleToChannel, "next sample to the selected instrument" },
            { Scope::mixer, Action::renameMixerChannel, "rename the selected channel" },
            { Scope::mixer, Action::moveMixerChannelLeft, "move the selected channels left" },
            { Scope::mixer, Action::moveMixerChannelRight, "move the selected channels right" },
            { Scope::mixer, Action::selectAll, "select every channel" },
            { Scope::routing, Action::routingMaximize, "maximize or restore the routing workspace" },
            { Scope::routing, Action::routingArrange, "arrange unlocked routing nodes" },
            { Scope::routing, Action::routingFitAll, "zoom to fit all routing nodes" },
            { Scope::routing, Action::routingCreateVisualGroup, "create a visual group from selected channels" },
        };

        juce::String text;
        const char* headings[] { "Everywhere", "Piano roll", "Arrangement", "Instrument rack", "Browser", "Mixer", "Routing" };
        for (const auto scope : { Scope::global, Scope::pianoRoll, Scope::arrangement, Scope::rack, Scope::browser, Scope::mixer, Scope::routing })
        {
            juce::StringArray items;
            for (const auto& line : lines)
                if (line.scope == scope)
                    if (const auto key = keyFor (layout, scope, line.action); key.isNotEmpty())
                        items.add ("  " + key + "  " + line.text);
            if (items.isEmpty())
                continue;
            text << headings[static_cast<int> (scope)] << "\n" << items.joinIntoString ("\n") << "\n\n";
        }
        text << "In the browser: Up and Down move and preview, Enter uses the item, Alt-click plays a whole file.\n";
        text << "Always: 1 to 5 pick the arrangement's smart, range, razor, pen and eraser tools, S splits, "
                "Ctrl+C, X and V copy, cut and paste, Delete deletes, Ctrl+1 to 9 go to a marker.\n";
       #if JUCE_MAC
        text << "On macOS, Cmd is the Command key, Ctrl the Control key and Opt the Option key.";
       #endif
        return text.trimEnd();
    }

    // ------------------------------------------------------------------ Customizable Override Layer

    std::optional<Conflict> detectConflict (Layout layout, Action action, const Binding& candidate)
    {
        return detectConflict (layout, candidate.scope, action, candidate.key);
    }

    std::optional<Conflict> detectConflict (Layout layout, Scope scope, Action action, const juce::KeyPress& key)
    {
        const auto norm = normalizeKey (key);
        if (! norm.isValid())
            return std::nullopt;

        for (const auto& b : effectiveBindings (layout))
        {
            if (b.scope == scope && b.action != action && b.key == norm)
            {
                Conflict c;
                c.scope = b.scope;
                c.action = b.action;
                c.key = b.key;
                c.keyText = formatKey (b.key);
                c.actionTitle = actionTitle (b.scope, b.action);
                return c;
            }
        }
        return std::nullopt;
    }

    void setOverride (Action action, const Binding& binding)
    {
        setOverride (binding.scope, action, binding.key);
    }

    void setOverride (Scope scope, Action action, const juce::KeyPress& key)
    {
        const auto norm = normalizeKey (key);
        if (! norm.isValid())
            return;
        overrideStore()[{ scope, action }] = norm;
    }

    void clearOverride (Action action)
    {
        auto& store = overrideStore();
        for (auto it = store.begin(); it != store.end();)
        {
            if (it->first.second == action)
                it = store.erase (it);
            else
                ++it;
        }
    }

    void clearOverride (Scope scope, Action action)
    {
        overrideStore().erase ({ scope, action });
    }

    void resetAllOverrides()
    {
        overrideStore().clear();
    }

    bool hasOverride (Scope scope, Action action)
    {
        return overrideStore().find ({ scope, action }) != overrideStore().end();
    }

    std::optional<juce::KeyPress> overrideFor (Scope scope, Action action)
    {
        const auto& store = overrideStore();
        if (const auto it = store.find ({ scope, action }); it != store.end())
            return it->second;
        return std::nullopt;
    }

    std::vector<Override> allOverrides()
    {
        std::vector<Override> out;
        out.reserve (overrideStore().size());
        for (const auto& [keyPair, kp] : overrideStore())
            out.push_back ({ keyPair.first, keyPair.second, kp });
        return out;
    }

    std::size_t overrideCount()
    {
        return overrideStore().size();
    }

    juce::String serializeOverridesJson()
    {
        auto root = std::make_unique<juce::DynamicObject>();
        root->setProperty ("version", 1);

        juce::Array<juce::var> list;
        for (const auto& [keyPair, kp] : overrideStore())
        {
            if (! kp.isValid())
                continue;
            auto entry = std::make_unique<juce::DynamicObject>();
            const auto mods = kp.getModifiers();
            entry->setProperty ("scope", juce::String (scopeId (keyPair.first)));
            entry->setProperty ("action", juce::String (actionId (keyPair.second)));
            entry->setProperty ("keyCode", kp.getKeyCode());
            entry->setProperty ("command", mods.isCommandDown());
            entry->setProperty ("ctrl", mods.isCtrlDown());
            entry->setProperty ("alt", mods.isAltDown());
            entry->setProperty ("shift", mods.isShiftDown());
            entry->setProperty ("keyText", formatKey (kp));
            list.add (juce::var (entry.release()));
        }
        root->setProperty ("overrides", list);
        return juce::JSON::toString (juce::var (root.release()), false);
    }

    bool deserializeOverridesJson (const juce::String& jsonText)
    {
        const auto parsed = juce::JSON::parse (jsonText);
        auto* root = parsed.getDynamicObject();
        if (root == nullptr)
            return false;

        const auto arrVar = root->getProperty ("overrides");
        if (! arrVar.isArray())
            return false;

        std::map<OverrideKey, juce::KeyPress> loaded;
        if (const auto* arr = arrVar.getArray())
        {
            for (const auto& itemVar : *arr)
            {
                auto* obj = itemVar.getDynamicObject();
                if (obj == nullptr)
                    continue;
                const auto sc = scopeFromId (obj->getProperty ("scope").toString());
                const auto act = actionFromId (obj->getProperty ("action").toString());
                const auto codeVar = obj->getProperty ("keyCode");
                if (! sc || ! act || ! (codeVar.isInt() || codeVar.isInt64() || codeVar.isDouble()))
                    continue;
                const int code = static_cast<int> (codeVar);
                int flags = 0;
                if (static_cast<bool> (obj->getProperty ("command"))) flags |= juce::ModifierKeys::commandModifier;
                if (static_cast<bool> (obj->getProperty ("ctrl")))    flags |= juce::ModifierKeys::ctrlModifier;
                if (static_cast<bool> (obj->getProperty ("alt")))     flags |= juce::ModifierKeys::altModifier;
                if (static_cast<bool> (obj->getProperty ("shift")))   flags |= juce::ModifierKeys::shiftModifier;

                const auto kp = normalizeKey (juce::KeyPress (code, juce::ModifierKeys (flags), 0));
                if (kp.isValid())
                    loaded[{ *sc, *act }] = kp;
            }
        }
        overrideStore() = std::move (loaded);
        return true;
    }

    bool saveOverrides (const juce::File& file)
    {
        if (file == juce::File())
            return false;
        const auto parent = file.getParentDirectory();
        if (! parent.exists() && ! parent.createDirectory())
            return false;
        return file.replaceWithText (serializeOverridesJson());
    }

    bool loadOverrides (const juce::File& file)
    {
        if (! file.existsAsFile())
            return false;
        return deserializeOverridesJson (file.loadFileAsString());
    }

    // ------------------------------------------------------------------ Command Palette Search & Ranking

    int scorePaletteItem (const PaletteItem& item, const juce::String& query, std::vector<int>* matchedTitleIndices)
    {
        if (matchedTitleIndices != nullptr)
            matchedTitleIndices->clear();

        const auto trimmed = query.trim();
        if (trimmed.isEmpty())
            return 1;

        juce::StringArray tokens;
        tokens.addTokens (trimmed.toLowerCase(), " \t\r\n", {});
        tokens.removeEmptyStrings();
        if (tokens.isEmpty())
            return 1;

        const auto titleLower = item.title.toLowerCase();
        const auto catLower = item.category.toLowerCase();
        const auto kwLower = item.keywords.toLowerCase();
        const auto keyLower = item.shortcut.toLowerCase();
        const auto combinedLower = catLower + " " + titleLower;

        int totalScore = 0;
        std::vector<int> allIndices;

        for (const auto& token : tokens)
        {
            std::vector<int> tokenIndices;
            const int titleScore = scoreTokenAgainstTitle (titleLower, token, &tokenIndices);
            if (titleScore > 0)
            {
                totalScore += titleScore;
                allIndices.insert (allIndices.end(), tokenIndices.begin(), tokenIndices.end());
                continue;
            }

            if (catLower.startsWith (token))
            {
                totalScore += 180;
                continue;
            }
            if (catLower.contains (token))
            {
                totalScore += 120;
                continue;
            }
            if (kwLower.contains (token))
            {
                totalScore += 100;
                continue;
            }
            if (keyLower.isNotEmpty() && keyLower.contains (token))
            {
                totalScore += 90;
                continue;
            }
            if (const int combinedScore = scoreFuzzySubsequence (combinedLower, token, nullptr); combinedScore > 0)
            {
                totalScore += std::max (20, combinedScore / 2);
                continue;
            }

            // Every whitespace-separated token must match somewhere in the item.
            return 0;
        }

        // Small bonus if the full trimmed query is a contiguous substring of the title.
        if (tokens.size() > 1 && titleLower.contains (trimmed.toLowerCase()))
            totalScore += 150;

        if (matchedTitleIndices != nullptr)
        {
            std::sort (allIndices.begin(), allIndices.end());
            allIndices.erase (std::unique (allIndices.begin(), allIndices.end()), allIndices.end());
            *matchedTitleIndices = std::move (allIndices);
        }
        return totalScore;
    }

    std::vector<PaletteMatch> filterPaletteItems (const std::vector<PaletteItem>& items, const juce::String& query)
    {
        std::vector<PaletteMatch> matches;
        matches.reserve (items.size());
        const bool emptyQuery = query.trim().isEmpty();

        for (std::size_t i = 0; i < items.size(); ++i)
        {
            std::vector<int> indices;
            const int score = scorePaletteItem (items[i], query, emptyQuery ? nullptr : &indices);
            if (score > 0)
                matches.push_back ({ i, score, std::move (indices) });
        }

        if (! emptyQuery)
        {
            std::stable_sort (matches.begin(), matches.end(), [&items] (const PaletteMatch& a, const PaletteMatch& b)
            {
                if (a.score != b.score)
                    return a.score > b.score;
                const auto lenA = items[a.itemIndex].title.length();
                const auto lenB = items[b.itemIndex].title.length();
                if (lenA != lenB)
                    return lenA < lenB;
                return a.itemIndex < b.itemIndex;
            });
        }
        return matches;
    }

    std::vector<PaletteItem> buildActionPaletteItems (Layout layout)
    {
        std::vector<PaletteItem> out;
        const auto& cat = catalog();
        out.reserve (cat.size());
        for (const auto& info : cat)
        {
            PaletteItem item;
            item.id = juce::String ("action:") + info.id;
            item.category = info.category;
            item.title = info.title;
            item.keywords = scopeName (info.scope);
            item.shortcut = keyFor (layout, info.scope, info.action);
            item.scope = info.scope;
            item.action = info.action;
            out.push_back (std::move (item));
        }
        return out;
    }
}
