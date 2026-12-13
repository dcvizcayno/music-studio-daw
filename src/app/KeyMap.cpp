#include "KeyMap.h"

namespace ms::app::keys
{
    namespace
    {
        constexpr int flOnly = 1, classicOnly = 2, both = 3;

        const auto cmd = juce::ModifierKeys::commandModifier;
        const auto shift = juce::ModifierKeys::shiftModifier;
        const auto alt = juce::ModifierKeys::altModifier;
        const auto ctrl = juce::ModifierKeys::ctrlModifier;   // the real Control key (differs from Cmd on macOS only)

        juce::String keyName (int code)
        {
            using K = juce::KeyPress;
            if (code >= K::F1Key && code <= K::F12Key)  // F-keys are consecutive in JUCE on every platform
                return "F" + juce::String (code - K::F1Key + 1);
            if (code == K::spaceKey)          return "Space";
            if (code == K::homeKey)           return "Home";
            if (code == K::upKey)             return "Up";
            if (code == K::leftKey)           return "Left";
            if (code == K::rightKey)          return "Right";
            if (code == K::downKey)           return "Down";
            if (code == K::tabKey)            return "Tab";
            if (code == K::returnKey)         return "Enter";
            if (code == K::numberPadAdd)      return "Numpad +";
            if (code == K::numberPadSubtract) return "Numpad -";
            return juce::String::charToString (static_cast<juce::juce_wchar> (code)).toUpperCase();
        }

        juce::String keyText (const juce::KeyPress& k)
        {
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
                { flOnly, pr, Action::octaveUp, k (K::upKey, cmd) },
                { flOnly, pr, Action::octaveDown, k (K::downKey, cmd) },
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
    }

    const char* layoutId (Layout l) noexcept { return l == Layout::classic ? "classic" : "fl"; }
    Layout layoutFromId (const juce::String& id) noexcept { return id == "classic" ? Layout::classic : Layout::fl; }
    const char* layoutName (Layout l) noexcept
    {
        return l == Layout::classic ? "Music Studio classic keys" : "FL Studio keys";
    }

    const std::vector<Binding>& bindings (Layout layout)
    {
        static const auto fl = build (Layout::fl);
        static const auto classic = build (Layout::classic);
        return layout == Layout::fl ? fl : classic;
    }

    std::optional<Action> find (Layout layout, Scope scope, const juce::KeyPress& key)
    {
        for (const auto& b : bindings (layout))
            if (b.scope == scope && b.key == key)
                return b.action;
        return std::nullopt;
    }

    juce::String keyFor (Layout layout, Scope scope, Action action)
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
            { Scope::mixer, Action::moveMixerChannelLeft, "move the selected channel left" },
            { Scope::mixer, Action::moveMixerChannelRight, "move the selected channel right" },
            { Scope::mixer, Action::selectAll, "select every channel" },
        };

        juce::String text;
        const char* headings[] { "Everywhere", "Piano roll", "Arrangement", "Instrument rack", "Browser", "Mixer" };
        for (const auto scope : { Scope::global, Scope::pianoRoll, Scope::arrangement, Scope::rack, Scope::browser, Scope::mixer })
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
}
