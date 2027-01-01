#include "PianoRollView.h"
#include "KeyPanel.h"
#include "PianoRollNoteControls.h"

#include <ms/model/GeneralMidi.h>
#include <ms/model/Groove.h>
#include <ms/model/Controls.h>
#include <ms/model/Harmony.h>
#include <ms/model/NoteTools.h>
#include <ms/model/Recording.h>
#include <ms/model/Scales.h>

#include <random>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int keyboardWidth = 64;
        constexpr int velocityHeight = 96;
        constexpr int velocityLaneId = 1;
        constexpr int narrowestGrid = 420;       // below this the Note controls fold by themselves
        constexpr int controllerIdBase = 1000;   // laneBox id = base + CC number (or pitch bend lane)
        constexpr int resizeHandle = 6;

        /** An articulation's colour from its map ("#5EB1F6"), adjusted for the look; `fallback` when it has none. */
        juce::Colour articulationColour (const model::articulation::Articulation& a, juce::Colour fallback)
        {
            const auto text = juce::String::fromUTF8 (a.colour.c_str()).trim().trimCharactersAtStart ("#");
            if (text.length() != 6 || ! text.containsOnly ("0123456789abcdefABCDEF"))
                return fallback.brighter (0.6f);
            return contentColour (0xff000000u | static_cast<std::uint32_t> (text.getHexValue32()));
        }

        bool isBlackKey (int key)
        {
            const auto n = key % 12;
            return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
        }

        juce::String noteName (int key)
        {
            static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return juce::String (names[key % 12]) + juce::String (key / 12 - 1);
        }

        bool isDrumKit (const model::Instrument* inst) noexcept
        {
            return inst != nullptr && model::isKit (*inst);
        }

        /** The drum a kit plays on a key: Mr Drummer's pad name or the General MIDI drum; empty for none. */
        juce::String drumLabel (const model::Instrument* inst, int key)
        {
            if (inst == nullptr || ! model::isKit (*inst))
                return {};
            if (inst->drummer)
            {
                const auto pad = model::drummer::padForNote (*inst->drummer, key);
                return pad >= 0 ? juce::String::fromUTF8 (inst->drummer->pads[static_cast<size_t> (pad)].name.c_str()) : juce::String();
            }
            return juce::String (std::string (model::gm::drumName (key)));
        }

        /** The drum's name on a kit ("Acoustic Snare"), otherwise the note name. */
        juce::String keyLabel (const model::Instrument* inst, int key)
        {
            if (const auto drum = drumLabel (inst, key); drum.isNotEmpty())
                return drum;
            return noteName (key);
        }
    }

    // =================================================================================
    class PianoRollView::Keyboard final : public juce::Component
    {
    public:
        explicit Keyboard (PianoRollView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::raised);
            const auto songKey = owner.scaleRows ? owner.activeKey() : std::nullopt;
            // The keys are drawn as ivory and ebony in every look, so their names use a fixed dark
            // ink (the canvas token is light in the light looks and vanished on the white keys).
            const auto keyLabelInk = colour::pianoBlack.withAlpha (0.8f);
            for (int key = 0; key < 128; ++key)
            {
                const auto y = owner.keyToY (key);
                if (y > getHeight() || y + owner.rowHeight < 0)
                    continue;
                const auto row = juce::Rectangle<int> (0, y, getWidth(), owner.rowHeight);
                const bool black = isBlackKey (key);
                const bool pressed = key == heldKey;

                if (black)
                {
                    // The white key continues underneath the black one.
                    g.setColour (colour::pianoWhite);
                    g.fillRect (row);
                    g.setColour (pressed ? colour::accent : colour::pianoBlack);
                    g.fillRoundedRectangle (row.withWidth (getWidth() * 60 / 100).toFloat(), 2.0f);
                }
                else
                {
                    g.setColour (pressed ? colour::accent.withAlpha (0.7f) : colour::pianoWhite);
                    g.fillRect (row);
                    // Separator only where two white keys meet (E-F and B-C).
                    if (key % 12 == 4 || key % 12 == 11)
                    {
                        g.setColour (juce::Colour (0xff9aa0aa));
                        g.fillRect (row.withHeight (1));
                    }
                }

                // The song key's scale: an accent mark on each key of it, the tonic named (ADR-0060).
                if (songKey && model::scale::inKey (key, *songKey))
                {
                    const bool tonic = model::scale::isTonic (key, *songKey);
                    g.setColour (colour::accent.withAlpha (tonic ? 1.0f : 0.7f));
                    g.fillRect (getWidth() - (tonic ? 6 : 4), row.getY() + 1, tonic ? 5 : 3, std::max (1, row.getHeight() - 2));
                    if (tonic && key % 12 != 0 && owner.rowHeight >= 10)
                    {
                        g.setColour (keyLabelInk);
                        g.setFont (font (type::caption, Weight::semibold));
                        g.drawText (juce::String (model::scale::pitchClassName (key, *songKey)), row.withTrimmedRight (9),
                                    juce::Justification::centredRight);
                    }
                }

                if (key % 12 == 0)
                {
                    g.setColour (pressed ? colour::text : keyLabelInk);
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (noteName (key), row.withTrimmedRight (songKey && model::scale::isTonic (key, *songKey) ? 9 : 6),
                                juce::Justification::centredRight);
                    g.setColour (colour::lineStrong);
                    g.fillRect (row.withTop (row.getBottom() - 1));
                }
            }
            g.setColour (colour::hairline);
            g.fillRect (getWidth() - 1, 0, 1, getHeight());
        }

        void mouseDown (const juce::MouseEvent& e) override { play (owner.yToKey (e.y)); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            const auto key = owner.yToKey (e.y);
            if (key != heldKey)
                play (key);
        }
        void mouseUp (const juce::MouseEvent&) override { play (-1); }
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            owner.vScroll.setCurrentRangeStart (owner.vScroll.getCurrentRangeStart() - w.deltaY * 160.0);
            (void) e;
        }

    private:
        void play (int key)
        {
            const auto inst = owner.studio.selectedInstrument();
            if (heldKey >= 0)
                owner.studio.player().previewNote (inst, heldKey, 0.0f, false);
            heldKey = key;
            if (key >= 0)
                owner.studio.player().previewNote (inst, key, 0.8f, true);
            repaint();
        }

        PianoRollView& owner;
        int heldKey = -1;
    };

    // =================================================================================
    class PianoRollView::Grid final : public juce::Component,
                                      public juce::DragAndDropTarget,
                                      public juce::FileDragAndDropTarget
    {
    public:
        explicit Grid (PianoRollView& o) : owner (o) { setWantsKeyboardFocus (true); }

        void paint (juce::Graphics& g) override
        {
            auto& song = owner.studio.project();
            const auto* pattern = owner.pattern();
            const auto bpb = owner.barBeats();

            // Rows (a drum kit names its drums at the left of each row)
            const auto* kit = song.findInstrument (owner.studio.selectedInstrument());
            const bool drumNames = isDrumKit (kit) && owner.rowHeight >= 10;
            // With a song key the rows follow its scale instead of the piano's black keys (ADR-0060).
            const auto songKey = owner.activeKey();
            const auto rowKey = owner.scaleRows ? songKey : std::nullopt;
            for (int key = 0; key < 128; ++key)
            {
                const auto y = owner.keyToY (key);
                if (y > getHeight() || y + owner.rowHeight < 0)
                    continue;
                const bool lit = rowKey ? model::scale::inKey (key, *rowKey) : ! isBlackKey (key);
                g.setColour (lit ? colour::whiteKeyRow : colour::blackKeyRow);
                g.fillRect (0, y, getWidth(), owner.rowHeight);
                if (rowKey && model::scale::isTonic (key, *rowKey))
                {
                    g.setColour (colour::accent.withAlpha (0.10f));
                    g.fillRect (0, y, getWidth(), owner.rowHeight);
                }
                g.setColour (key % 12 == 0 ? colour::gridBar : colour::gridStep);
                g.fillRect (0, y + owner.rowHeight - 1, getWidth(), 1);
            }

            // Vertical grid: the snap's own lines (triplets too) when they are far enough apart
            const auto snapStep = snapBeats (owner.snap, bpb);
            const auto step = snapStep > 0.0 && snapStep * owner.pxPerBeat >= 6.0 ? snapStep
                            : owner.pxPerBeat >= 40.0 ? 0.25 : 1.0;
            const auto first = std::floor (owner.viewStart / step);
            for (double i = first; owner.beatToX (i * step) < getWidth(); i += 1.0)
            {
                const auto b = i * step;
                const auto x = static_cast<float> (owner.beatToX (b));
                const bool bar = std::abs (b / bpb - std::round (b / bpb)) < 1.0e-6;
                const bool beat = std::abs (b - std::round (b)) < 1.0e-6;
                g.setColour (bar ? colour::lineStrong : beat ? colour::gridBar : colour::gridBeat);
                g.fillRect (x, 0.0f, 1.0f, static_cast<float> (getHeight()));
            }

            // Chord lane (ADR-0074): rows of the sounding chord's tones are tinted in its colour.
            const auto visibleChords = owner.visibleChords (getWidth());
            if (songKey)
                for (const auto& vc : visibleChords)
                {
                    const auto tones = model::harmony::pitchClasses (vc.chord, vc.key);
                    g.setColour (contentColour (model::harmony::chordColour (vc.chord)).withAlpha (0.10f));
                    for (int key = 0; key < 128; ++key)
                    {
                        if (std::find (tones.begin(), tones.end(), key % 12) == tones.end())
                            continue;
                        const auto y = owner.keyToY (key);
                        if (y > getHeight() || y + owner.rowHeight < 0)
                            continue;
                        g.fillRect (vc.x0, static_cast<float> (y), vc.x1 - vc.x0, static_cast<float> (owner.rowHeight - 1));
                    }
                }

            if (drumNames)
            {
                g.setFont (font (type::caption - 1.0f));
                for (int key = 0; key < 128; ++key)
                {
                    const auto y = owner.keyToY (key);
                    if (y > getHeight() || y + owner.rowHeight < 0)
                        continue;
                    const auto label = drumLabel (kit, key);
                    if (label.isEmpty())
                        continue;
                    const auto area = juce::Rectangle<int> (4, y, 150, owner.rowHeight);
                    g.setColour ((isBlackKey (key) ? colour::blackKeyRow : colour::whiteKeyRow).withAlpha (0.85f));
                    g.fillRect (area.withWidth (juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), label) + 6));
                    g.setColour (colour::textFaint);
                    g.drawText (label, area.withTrimmedLeft (2), juce::Justification::centredLeft, true);
                }
            }

            if (pattern == nullptr)
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::body));
                g.drawText ("Select a pattern to edit its notes", getLocalBounds(), juce::Justification::centred);
                return;
            }

            // Beyond the pattern end
            const auto endX = static_cast<float> (owner.beatToX (pattern->lengthBeats()));
            if (endX < static_cast<float> (getWidth()) && ! owner.studio.isPatternRunningOn())
            {
                g.setColour (colour::canvas.withAlpha (0.6f));
                g.fillRect (endX, 0.0f, static_cast<float> (getWidth()) - endX, static_cast<float> (getHeight()));
                g.setColour (colour::accent.withAlpha (0.6f));
                g.fillRect (endX, 0.0f, 2.0f, static_cast<float> (getHeight()));
            }

            // Ghost notes from other instruments (double-right-click one to edit its instrument)
            for (const auto& [instId, list] : pattern->notes)
            {
                if (instId == owner.studio.selectedInstrument() || owner.hiddenGhosts.count (instId) > 0)
                    continue;
                g.setColour (colour::textFaint.withAlpha (0.28f));
                for (const auto& n : list)
                    if (! n.slide)
                        g.fillRoundedRectangle (noteBounds (n), 2.0f);
            }

            // Notes
            const auto* inst = song.findInstrument (owner.studio.selectedInstrument());
            const auto c = inst != nullptr ? contentColour (inst->colour) : colour::accent;
            const auto* map = inst != nullptr && inst->articulationMap ? &*inst->articulationMap : nullptr;
            if (const auto* list = owner.notes())
                for (const auto& n : *list)
                {
                    const auto r = noteBounds (n);
                    if (r.getRight() < 0.0f || r.getX() > static_cast<float> (getWidth()))
                        continue;
                    const bool sel = owner.selection.count (n.id) > 0;
                    // Note colours (ADR-0068): group 0 keeps the instrument's colour.
                    const auto nc = n.group == 0 ? c : contentColour (model::noteGroupColour (n.group));
                    if (n.slide)
                    {
                        // A slide note: an outline with a ramp, as it makes no sound of its own.
                        g.setColour (nc.withAlpha (n.muted ? 0.12f : 0.25f));
                        g.fillRoundedRectangle (r, 2.5f);
                        juce::Path ramp;
                        ramp.startNewSubPath (r.getX() + 2.0f, r.getBottom() - 2.0f);
                        ramp.lineTo (std::min (r.getRight() - 2.0f, r.getX() + r.getHeight() * 1.6f), r.getY() + 2.0f);
                        g.setColour (nc);
                        g.strokePath (ramp, juce::PathStrokeType (1.5f));
                        g.setColour (sel ? colour::text : nc);
                        g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, sel ? 1.5f : 1.0f);
                        continue;
                    }
                    g.setColour (n.muted ? nc.withAlpha (0.22f) : nc.withMultipliedBrightness (0.55f + 0.45f * n.velocity));
                    g.fillRoundedRectangle (r, 2.5f);
                    g.setColour (sel ? colour::text : nc.brighter (0.4f).withAlpha (0.8f));
                    g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, sel ? 1.5f : 1.0f);
                    if (n.porta)
                    {
                        // Portamento: a small rising curve at the note's start.
                        juce::Path curve;
                        const auto x = r.getX() + 1.5f, h = r.getHeight();
                        curve.startNewSubPath (x, r.getBottom() - 1.5f);
                        curve.quadraticTo (x, r.getY() + 1.5f, x + std::min (h, r.getWidth() * 0.5f), r.getY() + 1.5f);
                        g.setColour (colour::canvas.withAlpha (0.85f));
                        g.strokePath (curve, juce::PathStrokeType (1.5f));
                    }
                    if (songKey && ! model::scale::inKey (n.key, *songKey))
                    {
                        // Outside the song key: a warning edge, so a key change never moves notes silently.
                        g.setColour (colour::warning);
                        g.fillRoundedRectangle (r.withWidth (std::min (4.0f, r.getWidth())), 1.5f);
                    }
                    const auto* technique = map != nullptr && ! n.articulation.empty() ? map->find (n.articulation) : nullptr;
                    if (r.getWidth() > 28.0f && owner.rowHeight >= 12)
                    {
                        g.setColour (colour::canvas.withAlpha (0.85f));
                        g.setFont (font (type::caption - 1.0f, Weight::semibold));
                        auto text = keyLabel (inst, n.key);
                        if (technique != nullptr)
                            text << "  " << juce::String::fromUTF8 (technique->label.c_str());
                        g.drawText (text, r.reduced (4.0f, 0.0f), juce::Justification::centredLeft, true);
                    }
                    if (map != nullptr)
                    {
                        // Articulations (ADR-0106): a bar in the technique's colour along the top, and a dot
                        // per colour (add-on) at the end. A technique the map lacks shows as a warning bar.
                        if (! n.articulation.empty())
                        {
                            const auto bar = technique != nullptr ? articulationColour (*technique, c) : colour::warning;
                            const auto h = std::min (3.0f, r.getHeight() * 0.3f);
                            g.setColour (colour::canvas.withAlpha (0.7f));   // keeps the bar apart from a note of a like colour
                            g.fillRect (r.getX() + 1.0f, r.getY() + h, r.getWidth() - 2.0f, 1.0f);
                            g.setColour (bar);
                            g.fillRoundedRectangle (r.withHeight (h), 1.5f);
                        }
                        if (n.articulationAddOns)
                        {
                            auto x = r.getRight() - 5.0f;
                            for (const auto& id : *n.articulationAddOns)
                            {
                                if (x < r.getX() + 4.0f)
                                    break;
                                const auto* a = map->find (id);
                                g.setColour (a != nullptr ? articulationColour (*a, c) : colour::warning);
                                g.fillEllipse (x - 2.0f, r.getBottom() - 6.0f, 4.0f, 4.0f);
                                x -= 6.0f;
                            }
                        }
                    }
                }

            // Chord strip: the chord lane's chords across the top of the grid (ADR-0074).
            if (owner.chordStrip && ! visibleChords.empty())
            {
                g.setColour (colour::panel.withAlpha (0.92f));
                g.fillRect (0, 0, getWidth(), chordStripHeight);
                for (const auto& vc : visibleChords)
                {
                    const auto r = juce::Rectangle<float> (vc.x0 + 1.0f, 2.0f, std::max (2.0f, vc.x1 - vc.x0 - 2.0f), static_cast<float> (chordStripHeight - 4));
                    g.setColour (contentColour (model::harmony::chordColour (vc.chord)));
                    g.fillRoundedRectangle (r, size::radiusSmall);
                    if (r.getWidth() > 18.0f)
                    {
                        g.setColour (colour::onContent);
                        g.setFont (font (type::caption, Weight::semibold));
                        g.drawText (juce::String::fromUTF8 (model::harmony::chordName (vc.chord, vc.key).c_str()), r.reduced (4.0f, 0.0f),
                                    juce::Justification::centredLeft, true);
                    }
                }
                g.setColour (colour::hairline);
                g.fillRect (0, chordStripHeight, getWidth(), 1);
            }

            drawRecording (g, *pattern);

            // Step record cursor
            if (owner.stepRecord)
            {
                const auto x = static_cast<float> (owner.beatToX (owner.stepCursor));
                const auto w = static_cast<float> (owner.stepBeats() * owner.pxPerBeat);
                g.setColour (colour::record.withAlpha (0.12f));
                g.fillRect (x, 0.0f, std::max (2.0f, w), static_cast<float> (getHeight()));
                g.setColour (colour::record);
                g.fillRect (x - 1.0f, 0.0f, 2.0f, static_cast<float> (getHeight()));
            }

            // Slice tool line
            if (mode == Mode::slice)
            {
                const auto x = static_cast<float> (sliceStart.x);
                g.setColour (colour::accent);
                g.drawLine (x, static_cast<float> (std::min (sliceStart.y, sliceEnd.y) - owner.rowHeight),
                            x, static_cast<float> (std::max (sliceStart.y, sliceEnd.y) + owner.rowHeight), 2.0f);
            }

            // Marquee
            if (! marquee.isEmpty())
            {
                g.setColour (colour::accent.withAlpha (0.12f));
                g.fillRect (marquee);
                g.setColour (colour::accent);
                g.drawRect (marquee, 1);
            }

            // Playhead (inside the pattern while a clip of it plays)
            if (playheadBeat >= 0.0)
            {
                const auto x = static_cast<float> (owner.beatToX (playheadBeat));
                g.setColour (colour::playhead);
                g.fillRect (x - 0.5f, 0.0f, 1.0f, static_cast<float> (getHeight()));
            }

            // MIDI drop anchor indicator (external file or Browser midi: drag)
            if (midiDropBeat >= 0.0)
            {
                const auto x = static_cast<float> (owner.beatToX (midiDropBeat));
                g.setColour (colour::accent);
                g.fillRect (x - 1.0f, 0.0f, 2.0f, static_cast<float> (getHeight()));
                const int barNum = static_cast<int> (std::floor (midiDropBeat / std::max (0.25, bpb) + 1.0e-9)) + 1;
                const juce::String badge = "Drop MIDI · Bar " + juce::String (barNum);
                const auto bw = std::max (110, juce::GlyphArrangement::getStringWidthInt (font (type::label, Weight::medium), badge) + 16);
                const auto bx = std::clamp (static_cast<int> (x) + 6, 4, std::max (4, getWidth() - bw - 4));
                const juce::Rectangle<int> pill (bx, 6, bw, 22);
                g.setColour (colour::panel);
                g.fillRoundedRectangle (pill.toFloat(), 4.0f);
                g.setColour (colour::accent);
                g.drawRoundedRectangle (pill.toFloat(), 4.0f, 1.0f);
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::medium));
                g.drawText (badge, pill, juce::Justification::centred);
            }
        }

        juce::Rectangle<float> noteBounds (const model::Note& n) const
        {
            const auto x0 = owner.beatToX (n.startBeat);
            const auto x1 = owner.beatToX (n.startBeat + n.lengthBeats);
            return { static_cast<float> (x0) + 0.5f, static_cast<float> (owner.keyToY (n.key)) + 0.5f,
                     std::max (3.0f, static_cast<float> (x1 - x0) - 1.0f), static_cast<float> (owner.rowHeight) - 1.0f };
        }

        model::Note* noteAt (juce::Point<int> p, bool* rightEdge = nullptr)
        {
            auto* list = owner.notes();
            if (list == nullptr)
                return nullptr;
            for (auto it = list->rbegin(); it != list->rend(); ++it)
            {
                const auto r = noteBounds (*it);
                if (r.contains (p.toFloat()))
                {
                    if (rightEdge != nullptr)
                        *rightEdge = static_cast<float> (p.x) > r.getRight() - static_cast<float> (resizeHandle) && r.getWidth() > 10.0f;
                    return &*it;
                }
            }
            return nullptr;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            if (owner.tool != Tool::draw && owner.tool != Tool::select && owner.tool != Tool::paint)
                return;   // the tool's own cursor stays
            bool edge = false;
            const auto* n = noteAt (e.getPosition(), &edge);
            setMouseCursor (n == nullptr ? juce::MouseCursor::NormalCursor
                                         : edge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            auto& song = owner.studio.project();
            auto* pattern = owner.pattern();
            const auto inst = owner.studio.selectedInstrument();
            if (pattern == nullptr || inst == model::invalidId)
                return;

            checkpointTaken = false;
            mode = Mode::none;
            owner.pasteBeat = std::max (0.0, snapDown (owner.xToBeat (e.x), owner.snap, owner.barBeats()));
            if (owner.stepRecord)
                owner.stepCursor = owner.pasteBeat;

            const auto tool = owner.tool;
            if (tool == Tool::zoom)
            {
                owner.zoomBy (e.mods.isPopupMenu() ? 1.0 / 1.5 : 1.5, owner.xToBeat (e.x));
                return;
            }

            if (e.mods.isPopupMenu())
            {
                // FL: double-right-click a ghost note to switch to its instrument.
                const auto now = juce::Time::getMillisecondCounter();
                const auto ghost = ghostAt (e.getPosition());
                if (ghost != model::invalidId && ghost == lastRightGhost && now - lastRightClick < 450
                    && e.getPosition().getDistanceFrom (lastRightPosition) < 8)
                {
                    ++menuToken;   // the first click's menu never opens
                    lastRightGhost = model::invalidId;
                    mode = Mode::none;
                    owner.studio.selectInstrument (ghost);
                    owner.studio.setMessage ("Editing " + instrumentName (ghost) + " (double-right-clicked its ghost note)");
                    return;
                }
                lastRightClick = now;
                lastRightPosition = e.getPosition();
                lastRightGhost = ghost;
                mode = Mode::erasePending;   // a click opens the menu, a drag erases
                return;
            }

            if (tool == Tool::erase)
            {
                mode = Mode::erase;
                eraseAt (e.getPosition());
                return;
            }
            if (tool == Tool::mute)
            {
                if (auto* n = noteAt (e.getPosition()))
                {
                    owner.studio.checkpoint();
                    checkpointTaken = true;
                    muteValue = ! n->muted;
                    mode = Mode::mute;
                    muteAt (e.getPosition());
                }
                return;
            }
            if (tool == Tool::slice)
            {
                mode = Mode::slice;
                sliceStart = sliceEnd = e.getPosition();
                repaint();
                return;
            }

            if (e.mods.isCommandDown() || e.mods.isCtrlDown() || (tool == Tool::select && noteAt (e.getPosition()) == nullptr))
            {
                mode = Mode::marquee;
                marqueeStart = e.getPosition();
                if (! e.mods.isShiftDown())
                    owner.selection.clear();
                return;
            }

            bool edge = false;
            auto* hit = noteAt (e.getPosition(), &edge);
            const bool free = e.mods.isAltDown();   // FL: Alt places freely (no time snap, no scale snap)
            if (hit == nullptr && tool == Tool::stamp)
            {
                const auto beat = free ? std::max (0.0, owner.xToBeat (e.x)) : std::max (0.0, snapDown (owner.xToBeat (e.x), owner.snap, owner.barBeats()));
                owner.stampAt (beat, owner.yToKey (e.y));
                return;
            }
            if (hit == nullptr)
            {
                // Add a note, then keep dragging it.
                owner.studio.checkpoint();
                checkpointTaken = true;
                const auto start = free ? std::max (0.0, owner.xToBeat (e.x)) : std::max (0.0, snapDown (owner.xToBeat (e.x), owner.snap, owner.barBeats()));
                const auto key = owner.keyInScale (owner.yToKey (e.y), false, free, start);
                const auto id = song.addNote (pattern->id, inst, owner.newNote (start, owner.lastLength, key));
                extendPatternToFit (start + owner.lastLength);
                owner.selection = { id };
                preview (key);
                if (tool == Tool::paint)
                {
                    // Paint: every snap step the drag passes gets a note at the key under the mouse.
                    mode = Mode::paint;
                    lastPaintBeat = start;
                    owner.repaint();
                    return;
                }
                hit = findNote (id);
            }
            else if (e.mods.isShiftDown())
            {
                if (owner.selection.count (hit->id) > 0) owner.selection.erase (hit->id);
                else owner.selection.insert (hit->id);
            }
            else if (owner.selection.count (hit->id) == 0)
            {
                owner.selection = { hit->id };
            }

            if (hit != nullptr)
            {
                mode = edge ? Mode::resize : Mode::move;
                anchorId = hit->id;
                anchorStart = hit->startBeat;
                anchorKey = hit->key;
                grabOffset = owner.xToBeat (e.x) - hit->startBeat;
                originals.clear();
                for (const auto& n : *owner.notes())
                    if (owner.selection.count (n.id) > 0)
                        originals[n.id] = n;
                if (mode == Mode::move)
                    preview (hit->key);
            }
            owner.repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (mode == Mode::erasePending && e.getDistanceFromDragStart() >= 3)
            {
                mode = Mode::erase;
                eraseAt (e.getMouseDownPosition());
            }
            if (mode == Mode::erase)
            {
                eraseAt (e.getPosition());
                return;
            }
            if (mode == Mode::mute)
            {
                muteAt (e.getPosition());
                return;
            }
            if (mode == Mode::slice)
            {
                sliceEnd = { e.getMouseDownX(), e.y };   // a vertical cut at the click's time
                repaint();
                return;
            }
            if (mode == Mode::paint)
            {
                const auto step = std::max (1.0 / 32.0, snapBeats (owner.snap, owner.barBeats()) > 0.0
                                                            ? snapBeats (owner.snap, owner.barBeats()) : owner.lastLength);
                const auto at = std::max (0.0, snapDown (owner.xToBeat (e.x), e.mods.isAltDown() ? Snap::off : owner.snap, owner.barBeats()));
                if (std::abs (at - lastPaintBeat) >= step - 1.0e-6)
                {
                    lastPaintBeat = at;
                    paintAt (at, owner.keyInScale (owner.yToKey (e.y), false, e.mods.isAltDown(), at));
                    owner.studio.changed();
                }
                return;
            }
            if (mode == Mode::marquee)
            {
                marquee = juce::Rectangle<int> (marqueeStart, e.getPosition());
                if (auto* list = owner.notes())
                    for (const auto& n : *list)
                        if (noteBounds (n).intersects (marquee.toFloat()))
                            owner.selection.insert (n.id);
                repaint();
                return;
            }
            if (mode == Mode::none || e.getDistanceFromDragStart() < 2)
                return;
            if (! checkpointTaken)
            {
                owner.studio.checkpoint();
                checkpointTaken = true;
            }

            auto* list = owner.notes();
            if (list == nullptr)
                return;
            const auto snapMode = e.mods.isShiftDown() || e.mods.isAltDown() ? Snap::off : owner.snap;
            const auto bpb = owner.barBeats();

            if (mode == Mode::move)
            {
                const auto newStart = std::max (0.0, snapBeat (owner.xToBeat (e.x) - grabOffset, snapMode, bpb));
                const auto deltaBeats = newStart - anchorStart;
                const auto deltaKeys = owner.yToKey (e.y) - anchorKey;
                // Scale snap: notes that change pitch land on the key's nearest note in the drag's
                // direction; a drag in time only never changes a pitch (ADR-0060).
                const bool bypass = e.mods.isAltDown();
                auto pitchFor = [&] (int original, double at)
                {
                    const auto raw = juce::jlimit (0, 127, original + deltaKeys);
                    return deltaKeys == 0 ? original : owner.keyInScale (raw, deltaKeys > 0, bypass, at);
                };
                double furthest = 0.0;
                for (auto& n : *list)
                    if (const auto it = originals.find (n.id); it != originals.end())
                    {
                        n.startBeat = std::max (0.0, it->second.startBeat + deltaBeats);
                        n.key = pitchFor (it->second.key, n.startBeat);
                        furthest = std::max (furthest, n.startBeat + n.lengthBeats);
                    }
                if (deltaKeys != lastPreviewDelta)
                {
                    lastPreviewDelta = deltaKeys;
                    preview (pitchFor (anchorKey, anchorStart + deltaBeats));
                }
                extendPatternToFit (furthest);
            }
            else if (mode == Mode::resize)
            {
                const auto minLen = std::max (1.0 / 32.0, snapBeats (snapMode, bpb));
                const auto anchorIt = originals.find (anchorId);
                if (anchorIt == originals.end())
                    return;
                const auto end = snapBeat (owner.xToBeat (e.x), snapMode, bpb);
                const auto delta = std::max (minLen, end - anchorIt->second.startBeat) - anchorIt->second.lengthBeats;
                for (auto& n : *list)
                    if (const auto it = originals.find (n.id); it != originals.end())
                    {
                        n.lengthBeats = std::max (minLen, it->second.lengthBeats + delta);
                        if (n.id == anchorId)
                            owner.lastLength = n.lengthBeats;
                    }
            }
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (mode == Mode::erasePending)
            {
                mode = Mode::none;
                const auto* n = noteAt (e.getMouseDownPosition());
                const auto pos = e.getMouseDownPosition();
                const auto beat = owner.xToBeat (e.getMouseDownX());
                const auto key = owner.yToKey (e.getMouseDownY());
                const auto id = n != nullptr ? n->id : model::invalidId;
                if (n == nullptr && lastRightGhost != model::invalidId)
                {
                    // Over a ghost note: wait a moment, a second right-click switches instruments instead.
                    const auto token = ++menuToken;
                    juce::Component::SafePointer<Grid> safe (this);
                    juce::Timer::callAfterDelay (330, [safe, token, pos, beat, key, id]
                    {
                        if (safe != nullptr && safe->menuToken == token)
                            safe->owner.showNoteMenu (pos, beat, key, id);
                    });
                    return;
                }
                owner.showNoteMenu (pos, beat, key, id);
                return;
            }
            if (mode == Mode::slice)
            {
                const auto beat = snapBeat (owner.xToBeat (sliceStart.x), e.mods.isShiftDown() ? Snap::off : owner.snap, owner.barBeats());
                sliceAt (beat, owner.yToKey (sliceStart.y), owner.yToKey (sliceEnd.y));
                mode = Mode::none;
                repaint();
                return;
            }
            stopPreview();
            marquee = {};
            lastPreviewDelta = 0;
            if (mode == Mode::move && ! checkpointTaken)
                if (const auto* n = findNote (anchorId))
                    owner.lastLength = n->lengthBeats;
            mode = Mode::none;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            // FL: double-click a note for its properties (right-drag or the delete tool removes notes).
            if (e.mods.isPopupMenu())
                return;
            if (auto* n = noteAt (e.getPosition()))
                owner.showNoteProperties (n->id);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (e.mods.isAltDown())
            {
                // FL: Alt+wheel changes the lane's property of the note under the mouse (Ctrl+Alt finely).
                if (auto* n = noteAt (e.getPosition()))
                {
                    const auto prop = owner.laneProperty().value_or (model::notes::Property::velocity);
                    const auto step = (e.mods.isCommandDown() || e.mods.isCtrlDown() ? 0.25f : 2.0f) / 127.0f;
                    const auto delta = (w.deltaY > 0.0f ? 1.0f : w.deltaY < 0.0f ? -1.0f : 0.0f) * step;
                    if (delta == 0.0f)
                        return;
                    const auto id = n->id;
                    const bool inSelection = owner.selection.count (id) > 0;
                    if (wheelNote != id)
                    {
                        owner.studio.checkpoint();   // one undo step per note turned
                        wheelNote = id;
                    }
                    float shown = 0.0f;
                    if (auto* list = owner.notes())
                        for (auto& note : *list)
                            if (note.id == id || (inSelection && owner.selection.count (note.id) > 0))
                            {
                                model::notes::set (note, prop, model::notes::get (note, prop) + delta);
                                if (note.id == id)
                                    shown = model::notes::get (note, prop);
                            }
                    owner.studio.changed();
                    owner.studio.setMessage (juce::String (model::notes::propertyName (prop)) + " "
                                             + juce::String (model::notes::propertyText (prop, shown)));
                }
                return;
            }
            wheelNote = model::invalidId;
            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
                owner.zoomBy (w.deltaY > 0 ? 1.15 : 1.0 / 1.15, owner.xToBeat (e.x));
            else if (e.mods.isShiftDown())
                owner.hScroll.setCurrentRangeStart (owner.hScroll.getCurrentRangeStart() - w.deltaY * 4.0);
            else
                owner.vScroll.setCurrentRangeStart (owner.vScroll.getCurrentRangeStart() - w.deltaY * 160.0);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            // The typing keyboard takes plain letter keys (Z and X shift the octave), in every view (ADR-0072).
            if (owner.studio.typingKey (key))
                return true;

            if (owner.stepRecord && ! key.getModifiers().isAnyModifierKeyDown()
                && (key.isKeyCode (juce::KeyPress::rightKey) || key.isKeyCode (juce::KeyPress::leftKey)))
            {
                const auto dir = key.isKeyCode (juce::KeyPress::rightKey) ? 1.0 : -1.0;
                owner.stepCursor = std::max (0.0, owner.stepCursor + dir * owner.stepBeats());
                repaint();
                return true;
            }

            if (key == juce::KeyPress ('v', juce::ModifierKeys::commandModifier, 0))
            {
                owner.paste (owner.pasteBeat);
                return true;
            }

            auto* list = owner.notes();
            if (list == nullptr)
                return false;

            if (key == juce::KeyPress ('c', juce::ModifierKeys::commandModifier, 0) || key == juce::KeyPress ('x', juce::ModifierKeys::commandModifier, 0))
            {
                if (owner.selection.empty())
                    return false;
                owner.copySelection (key.getKeyCode() == 'x' || key.getKeyCode() == 'X');
                return true;
            }

            if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            {
                if (owner.selection.empty())
                    return false;
                owner.studio.checkpoint();
                deleteIds (owner.selection);
                return true;
            }
            // Arrows: Alt held moves a semitone even with scale snap, so look the key up without it.
            const auto mods = key.getModifiers();
            const bool arrow = key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::downKey);
            const auto lookup = arrow && mods.isAltDown() ? juce::KeyPress (key.getKeyCode(), mods.withoutFlags (juce::ModifierKeys::altModifier), 0) : key;
            const auto action = owner.studio.keyAction (keys::Scope::pianoRoll, lookup);
            if (! action)
                return false;

            using A = keys::Action;
            switch (*action)
            {
                case A::selectAll:
                    owner.selection.clear();
                    for (const auto& n : *list)
                        owner.selection.insert (n.id);
                    repaint();
                    return true;
                case A::deselect:
                    owner.selection.clear();
                    repaint();
                    return true;
                case A::quickQuantize:
                    owner.quantize (1.0f, false);
                    return true;
                case A::quantizeMenu:
                    owner.showQuantizeMenu();
                    return true;
                case A::duplicate:
                    if (owner.selection.empty())
                        return false;
                    duplicateSelection();
                    return true;
                case A::toolDraw:   owner.setTool (Tool::draw); return true;
                case A::toolPaint:  owner.setTool (Tool::paint); return true;
                case A::toolDelete: owner.setTool (Tool::erase); return true;
                case A::toolMute:   owner.setTool (Tool::mute); return true;
                case A::toolSlice:  owner.setTool (Tool::slice); return true;
                case A::toolSelect: owner.setTool (Tool::select); return true;
                case A::toolZoom:   owner.setTool (Tool::zoom); return true;
                case A::transposeUp: case A::transposeDown: case A::octaveUp: case A::octaveDown:
                {
                    if (owner.selection.empty())
                        return false;
                    const bool up = *action == A::transposeUp || *action == A::octaveUp;
                    const bool octave = *action == A::octaveUp || *action == A::octaveDown;
                    const auto amount = (octave ? 12 : 1) * (up ? 1 : -1);
                    // With scale snap, a semitone key walks the key's scale; Alt moves a semitone (ADR-0060).
                    const auto songKey = owner.scaleSnap && ! mods.isAltDown() ? owner.activeKey() : std::nullopt;
                    owner.studio.checkpoint();
                    for (auto& n : *list)
                        if (owner.selection.count (n.id) > 0)
                            n.key = songKey && ! octave ? model::scale::stepInKey (n.key, *songKey, up ? 1 : -1)
                                                        : juce::jlimit (0, 127, n.key + amount);
                    owner.studio.changed();
                    return true;
                }
                default:
                    return owner.runTool (*action);
            }
        }

        bool keyStateChanged (bool) override
        {
            // The typing keyboard: a released letter stops its note at once.
            return owner.studio.liftTypedKeys();
        }

        void focusLost (FocusChangeType) override {}

        // External file drag-and-drop (.mid / .midi) onto the visible note grid
        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            for (const auto& f : files)
                if (isMidiFileExtension (juce::File (f)))
                    return true;
            return false;
        }

        void fileDragMove (const juce::StringArray&, int x, int) override
        {
            updateMidiDropBeat (x);
        }

        void fileDragExit (const juce::StringArray&) override
        {
            clearMidiDropBeat();
        }

        void filesDropped (const juce::StringArray& files, int x, int) override
        {
            const double beat = snappedDropBeat (x);
            clearMidiDropBeat();
            if (files.size() > 1)
            {
                owner.studio.setMessage ("Drop one MIDI file at a time onto the Piano Roll grid.");
                return;
            }
            if (files.size() == 1)
            {
                const juce::File f (files[0]);
                if (! isMidiFileExtension (f))
                {
                    owner.studio.setMessage ("Only .mid and .midi files can be dropped onto the Piano Roll.");
                    return;
                }
                owner.openMidiImportDialog (f, beat);
            }
        }

        // Browser midi: drag-and-drop onto the visible note grid
        bool isInterestedInDragSource (const SourceDetails& d) override
        {
            return drag::kindOf (d.description) == "midi";
        }

        void itemDragMove (const SourceDetails& d) override
        {
            updateMidiDropBeat (d.localPosition.x);
        }

        void itemDragExit (const SourceDetails&) override
        {
            clearMidiDropBeat();
        }

        void itemDropped (const SourceDetails& d) override
        {
            const double beat = snappedDropBeat (d.localPosition.x);
            clearMidiDropBeat();
            if (drag::kindOf (d.description) == "midi")
            {
                const juce::File f (drag::payloadOf (d.description));
                if (f.existsAsFile())
                    owner.openMidiImportDialog (f, beat);
            }
        }

        /** The notes of a running recording as they are played, and what to do in an empty pattern (ADR-0219). */
        void drawRecording (juce::Graphics& g, const model::Pattern& pattern)
        {
            auto& studio = owner.studio;
            if (! studio.isRecording())
            {
                const auto notes = pattern.notes.find (studio.selectedInstrument());
                if (! owner.stepRecord && studio.selectedInstrument() != model::invalidId && (notes == pattern.notes.end() || notes->second.empty()))
                {
                    const auto warning = studio.midiInputWarning();
                    g.setColour (warning.isEmpty() ? colour::textFaint : colour::warning);
                    g.setFont (font (type::body));
                    if (warning.isNotEmpty())
                        g.drawFittedText (warning, getLocalBounds().removeFromTop (getHeight() / 3).reduced (space::md, 0), juce::Justification::centred, 2);
                    else
                    g.drawText ("Press the red Record button and play your MIDI keyboard, or click here to draw notes",
                                getLocalBounds().removeFromTop (getHeight() / 3), juce::Justification::centred);
                }
                return;
            }
            const auto& live = studio.livePreview();
            if (live.midi.empty())
                return;
            const auto origin = owner.recordingOrigin();
            const auto length = pattern.lengthBeats();
            const auto place = [&] (double beat) { return studio.patternMode() && ! studio.isPatternRunningOn() && length > 0.0 ? std::fmod (std::max (0.0, beat), length) : beat - origin; };
            const auto lastPass = live.midi.back().pass;
            const auto bar = [&] (int key, double from, double to)
            {
                const auto x0 = static_cast<float> (owner.beatToX (place (from)));
                const auto w = std::max (3.0f, static_cast<float> (std::max (0.0, to - from) * owner.pxPerBeat));
                g.setColour (colour::record.withAlpha (0.85f));
                g.fillRoundedRectangle (x0, static_cast<float> (owner.keyToY (key)) + 1.0f, w, static_cast<float> (owner.rowHeight - 2), 2.0f);
            };
            std::map<int, double> held;
            for (const auto& e : live.midi)
            {
                if (e.pass != lastPass)
                    continue;
                if ((e.status & 0xf0) == 0x90 && e.data2 > 0)
                    held[e.data1] = e.beat;
                else if (const auto it = held.find (e.data1); it != held.end())
                {
                    bar (e.data1, it->second, e.beat);
                    held.erase (it);
                }
            }
            for (const auto& [key, from] : held)
                bar (key, from, std::max (from, studio.playhead()));
        }

        double playheadBeat = -1.0;
        double midiDropBeat = -1.0;

    private:
        [[nodiscard]] double snappedDropBeat (int localX) const noexcept
        {
            const double raw = std::max (0.0, owner.xToBeat (static_cast<double> (localX)));
            return std::max (0.0, snapBeat (raw, owner.snap, owner.barBeats()));
        }

        void updateMidiDropBeat (int localX)
        {
            const double b = snappedDropBeat (localX);
            if (std::abs (b - midiDropBeat) > 1.0e-6)
            {
                midiDropBeat = b;
                repaint();
            }
        }

        void clearMidiDropBeat()
        {
            if (midiDropBeat >= 0.0)
            {
                midiDropBeat = -1.0;
                repaint();
            }
        }
        enum class Mode { none, move, resize, erase, erasePending, marquee, paint, mute, slice };

        /** The instrument of the ghost note under p, if any (other instruments' visible notes). */
        model::Id ghostAt (juce::Point<int> p) const
        {
            const auto* pattern = owner.pattern();
            if (pattern == nullptr)
                return model::invalidId;
            for (const auto& [instId, list] : pattern->notes)
            {
                if (instId == owner.studio.selectedInstrument() || owner.hiddenGhosts.count (instId) > 0)
                    continue;
                for (const auto& n : list)
                    if (! n.slide && noteBounds (n).contains (p.toFloat()))
                        return instId;
            }
            return model::invalidId;
        }

        juce::String instrumentName (model::Id id) const
        {
            const auto* inst = owner.studio.project().findInstrument (id);
            return inst != nullptr ? juce::String::fromUTF8 (inst->name.c_str()) : juce::String ("instrument");
        }

        model::Note* findNote (model::Id id)
        {
            if (auto* list = owner.notes())
                for (auto& n : *list)
                    if (n.id == id)
                        return &n;
            return nullptr;
        }

        void eraseAt (juce::Point<int> p)
        {
            if (auto* n = noteAt (p))
            {
                if (! checkpointTaken)
                {
                    owner.studio.checkpoint();
                    checkpointTaken = true;
                }
                deleteIds ({ n->id });
            }
        }

        void deleteIds (const std::set<model::Id>& ids)
        {
            if (auto* list = owner.notes())
            {
                list->erase (std::remove_if (list->begin(), list->end(), [&ids] (const auto& n) { return ids.count (n.id) > 0; }), list->end());
                for (auto id : ids)
                    owner.selection.erase (id);
                owner.studio.changed();
            }
        }

        void duplicateSelection()
        {
            auto* list = owner.notes();
            auto& song = owner.studio.project();
            double first = 1.0e9, last = 0.0;
            for (const auto& n : *list)
                if (owner.selection.count (n.id) > 0)
                {
                    first = std::min (first, n.startBeat);
                    last = std::max (last, n.startBeat + n.lengthBeats);
                }
            // Place the copy right after the selection, rounded up to whole beats.
            const auto offset = std::max (1.0, std::ceil ((last - first) - 1.0e-9));
            owner.studio.checkpoint();
            std::vector<model::Note> copies;
            for (const auto& n : *list)
                if (owner.selection.count (n.id) > 0)
                {
                    auto c = n;
                    c.id = song.newId();
                    c.startBeat += offset;
                    copies.push_back (c);
                }
            owner.selection.clear();
            for (const auto& c : copies)
            {
                list->push_back (c);
                owner.selection.insert (c.id);
            }
            extendPatternToFit (last + offset);
            owner.studio.changed();
        }

        void extendPatternToFit (double endBeat) { owner.extendPatternToFit (endBeat); }

        void preview (int key)
        {
            stopPreview();
            previewKey = key;
            owner.studio.player().previewNote (owner.studio.selectedInstrument(), key, 0.8f, true);
        }

        void stopPreview()
        {
            if (previewKey >= 0)
                owner.studio.player().previewNote (owner.studio.selectedInstrument(), previewKey, 0.0f, false);
            previewKey = -1;
        }

        PianoRollView& owner;
        Mode mode = Mode::none;
        bool checkpointTaken = false;
        model::Id anchorId = model::invalidId;
        double anchorStart = 0.0, grabOffset = 0.0;
        int anchorKey = 60, lastPreviewDelta = 0, previewKey = -1;
        std::map<model::Id, model::Note> originals;
        juce::Point<int> marqueeStart;
        juce::Rectangle<int> marquee;
        bool muteValue = false;                 // what the mute tool sets on the notes it crosses
        double lastPaintBeat = -1.0;            // the paint tool's last snap step
        juce::Point<int> sliceStart, sliceEnd;  // the slice tool's line
        juce::uint32 lastRightClick = 0;        // double-right-click on a ghost note (ADR-0068)
        juce::Point<int> lastRightPosition;
        model::Id lastRightGhost = model::invalidId;
        int menuToken = 0;
        model::Id wheelNote = model::invalidId; // Alt+wheel: the note being turned (one undo step each)

        void muteAt (juce::Point<int> p)
        {
            if (auto* n = noteAt (p); n != nullptr && n->muted != muteValue)
            {
                n->muted = muteValue;
                owner.studio.changed();
            }
        }

        /** Cuts every note of the shown instrument that the vertical line at `beat` crosses
            between the two keys into two notes (the slice tool). One undo step. */
        void sliceAt (double beat, int keyA, int keyB)
        {
            auto* list = owner.notes();
            if (list == nullptr)
                return;
            const auto lo = std::min (keyA, keyB), hi = std::max (keyA, keyB);
            std::vector<model::Note> added;
            for (auto& n : *list)
                if (n.key >= lo && n.key <= hi && beat > n.startBeat + 1.0e-6 && beat < n.startBeat + n.lengthBeats - 1.0e-6)
                {
                    if (added.empty())
                        owner.studio.checkpoint();
                    auto right = n;
                    right.id = owner.studio.project().newId();
                    right.startBeat = beat;
                    right.lengthBeats = n.startBeat + n.lengthBeats - beat;
                    n.lengthBeats = beat - n.startBeat;
                    added.push_back (right);
                }
            for (const auto& n : added)
                list->push_back (n);
            if (! added.empty())
            {
                owner.studio.setMessage ("Sliced " + juce::String (static_cast<int> (added.size())) + (added.size() == 1 ? " note" : " notes"));
                owner.studio.changed();
            }
        }

        /** Adds a note at a beat and key unless one of the instrument's notes starts there. */
        void paintAt (double start, int key)
        {
            auto* list = owner.notes();
            auto* pattern = owner.pattern();
            if (list == nullptr || pattern == nullptr)
                return;
            for (const auto& n : *list)
                if (n.key == key && std::abs (n.startBeat - start) < 1.0e-6)
                    return;
            const auto id = owner.studio.project().addNote (pattern->id, owner.studio.selectedInstrument(),
                                                            owner.newNote (start, owner.lastLength, key));
            owner.selection.insert (id);
            extendPatternToFit (start + owner.lastLength);
        }
    };

    // =================================================================================
    /** The lane under the notes: a note property (velocity, pan, release, fine pitch, mod X
        or Y, ADR-0068) drawn as a stalk per note, or one MIDI controller (CC or pitch bend)
        drawn as held steps. Note properties: drag over the stalks to set them (Shift-drag
        sets a run to one value, Alt-click resets). Controllers: drag to draw (on the snap
        grid), Shift-drag for a straight line, right-drag to erase. */
    class PianoRollView::VelocityLane final : public juce::Component
    {
    public:
        explicit VelocityLane (PianoRollView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas);

            const auto* inst = owner.studio.project().findInstrument (owner.studio.selectedInstrument());
            const auto c = inst != nullptr ? contentColour (inst->colour) : colour::accent;
            const auto area = valueArea();

            if (owner.lane < 0)
                paintProperty (g, c, area);
            else
                paintController (g, c, area);

            g.setColour (colour::hairline);
            g.fillRect (0, 0, getWidth(), 1);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            owner.studio.checkpoint();
            if (owner.lane < 0)
            {
                pressValue = propertyValueAt (e.y);
                applyProperty (e);
                return;
            }
            auto* points = lanePoints (true);
            if (points == nullptr)
                return;
            pressPoints = *points;
            pressBeat = gridBeat (e.x);
            pressValue = valueAt (e.y);
            lastBeat = pressBeat;
            lastValue = pressValue;
            erasing = e.mods.isPopupMenu();
            drawController (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (owner.lane < 0)
                applyProperty (e);
            else
                drawController (e);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (owner.lane >= 0)
                if (auto* points = lanePoints (false))
                {
                    model::simplifyControls (*points);
                    owner.studio.changed();
                }
            readout.clear();
            repaint();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            if (owner.lane < 0)
                return;
            hoverBeat = owner.xToBeat (e.x);
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hoverBeat = -1.0;
            repaint();
        }

    private:
        [[nodiscard]] juce::Rectangle<float> valueArea() const { return getLocalBounds().reduced (0, 8).toFloat(); }

        [[nodiscard]] float valueAt (int y) const
        {
            const auto area = valueArea();
            auto v = juce::jlimit (0.0f, 1.0f, (area.getBottom() - static_cast<float> (y)) / area.getHeight());
            if (model::isSwitchController (owner.lane))
                v = v >= 0.5f ? 1.0f : 0.0f;
            return v;
        }

        [[nodiscard]] double stepBeats() const
        {
            return owner.snap == Snap::off ? 1.0 / 32.0 : snapBeats (owner.snap, owner.barBeats());
        }

        /** The grid position under x, kept inside the pattern (points past its end never play). */
        [[nodiscard]] double gridBeat (int x) const
        {
            const auto step = stepBeats();
            auto beat = std::max (0.0, std::floor (owner.xToBeat (x) / step + 1.0e-9) * step);
            if (const auto* p = owner.pattern())
                beat = std::min (beat, std::max (0.0, p->lengthBeats() - step));
            return beat;
        }

        [[nodiscard]] std::vector<model::ControlPoint>* lanePoints (bool create) const
        {
            auto* p = owner.pattern();
            if (p == nullptr || owner.studio.selectedInstrument() == model::invalidId)
                return nullptr;
            if (! create)
            {
                const auto inst = p->controls.find (owner.studio.selectedInstrument());
                if (inst == p->controls.end())
                    return nullptr;
                const auto it = inst->second.find (owner.lane);
                return it != inst->second.end() ? &it->second : nullptr;
            }
            return &p->controls[owner.studio.selectedInstrument()][owner.lane];
        }

        [[nodiscard]] juce::String valueText (float v) const
        {
            if (owner.lane == model::pitchBendLane)
            {
                const auto semis = (v - 0.5f) * 4.0f;   // the built-in synth bends 2 semitones each way
                return std::abs (semis) < 0.005f ? juce::String ("centre") : (semis > 0 ? "+" : "") + juce::String (semis, 2) + " st";
            }
            if (model::isSwitchController (owner.lane))
                return v >= 0.5f ? "on" : "off";
            if (owner.lane == model::programLane)
            {
                const auto program = juce::roundToInt (v * 127.0f);
                return juce::String (program + 1) + " " + juce::String (std::string (model::gm::soundName (0, program)));
            }
            return juce::String (juce::roundToInt (v * 127.0f));
        }

        void paintProperty (juce::Graphics& g, juce::Colour c, juce::Rectangle<float> area)
        {
            const auto prop = owner.laneProperty().value_or (model::notes::Property::velocity);
            // Velocity and release grow from the bottom; pan, fine pitch and mod X/Y from the centre line.
            const bool centred = prop != model::notes::Property::velocity && prop != model::notes::Property::release;
            const auto base = centred ? area.getCentreY() : area.getBottom();
            if (centred)
            {
                g.setColour (colour::gridBar);
                g.fillRect (0.0f, std::round (base), static_cast<float> (getWidth()), 1.0f);
            }
            if (const auto* list = owner.notes())
                for (const auto& n : *list)
                {
                    const auto x = static_cast<float> (owner.beatToX (n.startBeat)) + 1.0f;
                    if (x < -4.0f || x > static_cast<float> (getWidth()))
                        continue;
                    const auto y = area.getBottom() - area.getHeight() * model::notes::get (n, prop);
                    const bool sel = owner.selection.count (n.id) > 0;
                    const auto nc = n.group == 0 ? c : contentColour (model::noteGroupColour (n.group));
                    g.setColour (sel ? colour::text : nc.withAlpha (n.slide ? 0.5f : 1.0f));
                    g.fillRect (x, std::min (y, base), 2.0f, std::abs (base - y));
                    g.fillEllipse (x - 3.0f, y - 4.0f, 8.0f, 8.0f);
                }
            if (readout.isNotEmpty())
            {
                g.setFont (font (type::caption, Weight::semibold));
                const auto box = juce::Rectangle<int> (getWidth() - 96, 4, 88, 16);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (box.toFloat(), 3.0f);
                g.setColour (colour::text);
                g.drawText (readout, box, juce::Justification::centred);
            }
        }

        [[nodiscard]] float propertyValueAt (int y) const
        {
            const auto area = valueArea();
            return juce::jlimit (0.0f, 1.0f, (area.getBottom() - static_cast<float> (y)) / area.getHeight());
        }

        void paintController (juce::Graphics& g, juce::Colour c, juce::Rectangle<float> area)
        {
            const auto* p = owner.pattern();
            const auto width = static_cast<float> (getWidth());
            auto yOf = [area] (float v) { return area.getBottom() - area.getHeight() * v; };

            // Beat lines and the centre line (where pitch bend and pan rest).
            const auto bpb = owner.barBeats();
            for (double b = std::floor (std::max (0.0, owner.viewStart)); owner.beatToX (b) < width; b += 1.0)
            {
                g.setColour (std::fmod (b, bpb) < 1.0e-6 ? colour::gridBar : colour::gridBeat);
                g.fillRect (static_cast<float> (owner.beatToX (b)), 1.0f, 1.0f, static_cast<float> (getHeight() - 1));
            }
            const auto rest = model::controllerDefault (owner.lane);
            g.setColour (colour::gridBar);
            g.fillRect (0.0f, std::round (yOf (rest)), width, 1.0f);

            // Past the pattern's end nothing plays.
            if (p != nullptr)
            {
                const auto endX = static_cast<float> (owner.beatToX (p->lengthBeats()));
                if (endX < width)
                {
                    g.setColour (colour::raised.withAlpha (0.6f));
                    g.fillRect (juce::jmax (0.0f, endX), 1.0f, width - juce::jmax (0.0f, endX), static_cast<float> (getHeight() - 1));
                }
            }

            const auto* points = lanePoints (false);
            if (points != nullptr && ! points->empty())
            {
                // Held steps: each value runs flat until the next point.
                juce::Path line, fill;
                const auto base = yOf (rest);
                float x = static_cast<float> (owner.beatToX (points->front().beat));
                float y = yOf (points->front().value);
                line.startNewSubPath (x, y);
                fill.startNewSubPath (x, base);
                fill.lineTo (x, y);
                for (size_t i = 1; i < points->size(); ++i)
                {
                    const auto nx = static_cast<float> (owner.beatToX ((*points)[i].beat));
                    const auto ny = yOf ((*points)[i].value);
                    line.lineTo (nx, y);
                    line.lineTo (nx, ny);
                    fill.lineTo (nx, y);
                    fill.lineTo (nx, ny);
                    x = nx;
                    y = ny;
                }
                const auto endX = p != nullptr ? static_cast<float> (owner.beatToX (p->lengthBeats())) : width;
                line.lineTo (juce::jmax (x, endX), y);
                fill.lineTo (juce::jmax (x, endX), y);
                fill.lineTo (juce::jmax (x, endX), base);
                fill.closeSubPath();

                g.setColour (c.withAlpha (0.22f));
                g.fillPath (fill);
                g.setColour (c);
                g.strokePath (line, juce::PathStrokeType (1.5f));

                // Dots where the points are far enough apart to read.
                const auto spacing = owner.pxPerBeat * stepBeats();
                if (spacing >= 8.0 || points->size() < 64)
                    for (const auto& pt : *points)
                    {
                        const auto px = static_cast<float> (owner.beatToX (pt.beat));
                        if (px >= -4.0f && px <= width + 4.0f)
                            g.fillEllipse (px - 2.5f, yOf (pt.value) - 2.5f, 5.0f, 5.0f);
                    }
            }
            else if (p != nullptr)
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("Drag to draw " + juce::String (model::controllerName (owner.lane)) + ". Shift-drag draws a line, right-drag erases.",
                            getLocalBounds().reduced (space::sm, 0), juce::Justification::centredLeft);
            }

            // Value readout: while drawing, the drawn value; otherwise the value under the mouse.
            juce::String text = readout;
            if (text.isEmpty() && hoverBeat >= 0.0)
                text = valueText (points != nullptr ? model::controlValueAt (*points, hoverBeat, rest) : rest);
            if (text.isNotEmpty())
            {
                g.setFont (font (type::caption, Weight::semibold));
                const auto box = juce::Rectangle<int> (getWidth() - 96, 4, 88, 16);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (box.toFloat(), 3.0f);
                g.setColour (colour::text);
                g.drawText (text, box, juce::Justification::centred);
            }
        }

        void applyProperty (const juce::MouseEvent& e)
        {
            auto* list = owner.notes();
            if (list == nullptr)
                return;
            const auto prop = owner.laneProperty().value_or (model::notes::Property::velocity);
            auto value = propertyValueAt (e.y);
            if (prop == model::notes::Property::velocity)
                value = std::max (0.02f, value);
            if (e.mods.isAltDown())
                value = model::notes::propertyDefault (prop);   // FL: Alt-click resets
            else if (e.mods.isShiftDown())
                value = pressValue;                             // a run of notes to one value
            const auto beat = owner.xToBeat (e.x);
            const auto tolerance = 6.0 / owner.pxPerBeat;
            // Shift-drag covers every note between the press and the mouse.
            const auto from = e.mods.isShiftDown() ? std::min (owner.xToBeat (e.getMouseDownX()), beat) - tolerance : beat - tolerance;
            const auto to = e.mods.isShiftDown() ? std::max (owner.xToBeat (e.getMouseDownX()), beat) + tolerance : beat + tolerance;
            bool any = false;
            for (auto& n : *list)
            {
                const bool inSelection = owner.selection.empty() || owner.selection.count (n.id) > 0;
                if (inSelection && n.startBeat >= from && n.startBeat <= to)
                {
                    model::notes::set (n, prop, value);
                    any = true;
                }
            }
            readout = juce::String (model::notes::propertyText (prop, value));
            if (any)
                owner.studio.changed();
            repaint();
        }

        void drawController (const juce::MouseEvent& e)
        {
            auto* points = lanePoints (true);
            if (points == nullptr)
                return;
            const auto step = stepBeats();
            const auto beat = gridBeat (e.x);
            const auto value = valueAt (e.y);

            if (erasing)
            {
                const auto from = std::min (pressBeat, beat), to = std::max (pressBeat, beat) + step;
                *points = pressPoints;
                model::replaceControlRange (*points, from, to, {});
                readout = "erase";
            }
            else if (e.mods.isShiftDown())
            {
                // A straight line from where the drag began, redrawn as the mouse moves.
                *points = pressPoints;
                const auto line = model::controlLine (pressBeat, pressValue, beat, value, step);
                model::replaceControlRange (*points, std::min (pressBeat, beat), std::max (pressBeat, beat) + step * 0.5, line);
                readout = valueText (value);
            }
            else
            {
                // Freehand: fill every grid step between the last position and this one.
                const auto line = model::controlLine (lastBeat, lastValue, beat, value, step);
                model::replaceControlRange (*points, std::min (lastBeat, beat), std::max (lastBeat, beat) + step * 0.5, line);
                lastBeat = beat;
                lastValue = value;
                readout = valueText (value);
            }
            owner.studio.changed();
        }

        PianoRollView& owner;
        std::vector<model::ControlPoint> pressPoints;
        double pressBeat = 0.0, lastBeat = 0.0, hoverBeat = -1.0;
        float pressValue = 0.0f, lastValue = 0.0f;
        bool erasing = false;
        juce::String readout;
    };

    // =================================================================================
    PianoRollView::PianoRollView (Studio& s) : studio (s)
    {
        keyboard = std::make_unique<Keyboard> (*this);
        grid = std::make_unique<Grid> (*this);
        velocity = std::make_unique<VelocityLane> (*this);
        addAndMakeVisible (*keyboard);
        addAndMakeVisible (*grid);
        addAndMakeVisible (*velocity);

        fillSnapMenu (snapBox);
        snapBox.setSelectedId (menuFromSnap (snap), juce::dontSendNotification);
        snapBox.onChange = [this] { snap = snapFromMenu (snapBox.getSelectedId()); };
        addAndMakeVisible (snapBox);

        laneBox.setTooltip ("Note property lane: what the lane under the notes edits: a note property (velocity, pan, release, fine pitch, mod X or Y) "
                            "or a MIDI controller such as the mod wheel, sustain pedal or pitch bend. Shift+F or the mouse wheel steps through them");
        laneBox.setScrollWheelEnabled (true);
        laneBox.onChange = [this]
        {
            if (updatingHeader)
                return;
            const auto id = laneBox.getSelectedId();
            // Note properties are ids 1..6 (lane -1..-6); controllers start at controllerIdBase.
            showLane (id >= controllerIdBase ? id - controllerIdBase : id >= velocityLaneId ? -id : -1);
        };
        addAndMakeVisible (laneBox);

        quantizeButton.setLabel ("Quantize");
        quantizeButton.setTooltip ("Quantize (Q), swing, transpose, reverse, legato and humanize. Works on the selected notes, or all of them");
        quantizeButton.onClick = [this] { showQuantizeMenu(); };
        addAndMakeVisible (quantizeButton);

        scaleButton.setClickingTogglesState (false);
        scaleButton.onClick = [this] { showScaleMenu(); };
        addAndMakeVisible (scaleButton);

        typingButton.setClickingTogglesState (false);
        typingButton.setTooltip ("Musical typing: play the selected instrument from the computer keyboard "
                                 "(A S D F ... white keys, W E T Y U black keys, Z and X octave)");
        typingButton.onClick = [this] { setTyping (! studio.typingKeyboard()); };
        addAndMakeVisible (typingButton);

        recordButton.setClickingTogglesState (false);
        recordButton.setTooltip ("Record what you play on any connected MIDI keyboard onto this instrument's track (R). Click again to stop");
        recordButton.onClick = [this] { studio.toggleRecord(); };
        addAndMakeVisible (recordButton);

        stepButton.setClickingTogglesState (false);
        stepButton.setTooltip ("Step record: each note or chord you play is written at the red cursor, which then moves on "
                               "by the snap. Click to place the cursor, Left and Right move it");
        stepButton.onClick = [this] { setStepRecord (! stepRecord); };
        addAndMakeVisible (stepButton);

        toolsButton.setLabel ("Tools");
        toolsButton.setTooltip ("Piano roll tools: chop, glue, arpeggiate, strum, flam, limit, flip, rotate, randomize, "
                                "scale levels, LFO, chord stamp, chord progression and riff, MIDI export");
        toolsButton.onClick = [this] { showToolsMenu(); };
        addAndMakeVisible (toolsButton);

        midiButton.setLabel ("MIDI");
        midiButton.setTitle ("Piano Roll MIDI menu");
        midiButton.setTooltip ("Import MIDI into this pattern, export the active instrument as MIDI, or export the entire pattern as a Type 1 MIDI file");
        midiButton.onClick = [this] { showMidiMenu(); };
        addAndMakeVisible (midiButton);

        colourButton.onClick = [this] { showColourMenu(); };
        addAndMakeVisible (colourButton);
        refreshColourButton();

        {
            const char* names[] { "Draw", "Paint", "Delete", "Mute", "Slice", "Select", "Zoom", "Stamp" };
            for (int i = 0; i < 8; ++i)
                toolBox.addItem (names[i], i + 1);
            toolBox.setSelectedId (1, juce::dontSendNotification);
            toolBox.onChange = [this] { setTool (static_cast<Tool> (toolBox.getSelectedId() - 1)); };
            addAndMakeVisible (toolBox);
        }

        instrumentBox.setTooltip ("Instrument: instrument whose notes you are editing");
        instrumentBox.onChange = [this]
        {
            if (updatingHeader)
                return;
            const auto index = instrumentBox.getSelectedItemIndex();
            if (index >= 0 && index < static_cast<int> (studio.project().instruments.size()))
                studio.selectInstrument (studio.project().instruments[static_cast<size_t> (index)].id);
        };
        addAndMakeVisible (instrumentBox);

        patternLabel.setFont (font (type::label, Weight::medium));
        lookAndFeelChanged();
        addAndMakeVisible (patternLabel);

        for (auto* sb : { &hScroll, &vScroll })
        {
            sb->setAutoHide (false);
            sb->addListener (this);
            addAndMakeVisible (*sb);
        }

        noteControls = std::make_unique<NoteControls> (*this);
        noteControls->onFold = [this]
        {
            if (noteControlsWanted && noteControls->isFolded())
            {
                studio.setMessage ("The Note controls need a wider window to open");
                return;
            }
            showNoteControls (! noteControlsWanted);
            if (onNoteControlsShown)
                onNoteControlsShown (noteControlsWanted);
        };
        addAndMakeVisible (*noteControls);

        studio.addListener (this);
        refreshHeader();
        startTimerHz (40);
    }

    PianoRollView::~PianoRollView()
    {
        studio.removeListener (this);
    }

    model::Pattern* PianoRollView::pattern() const
    {
        return studio.project().findPattern (studio.selectedPattern());
    }

    double PianoRollView::barBeats() const
    {
        const auto* p = pattern();
        return p != nullptr ? model::groove::beatsPerBar (model::groove::meterOf (studio.project(), *p)) : studio.project().beatsPerBar();
    }

    std::vector<model::Note>* PianoRollView::notes() const
    {
        auto* p = pattern();
        if (p == nullptr || studio.selectedInstrument() == model::invalidId)
            return nullptr;
        return &p->notes[studio.selectedInstrument()];
    }

    void PianoRollView::showInstrument (model::Id id)
    {
        studio.selectInstrument (id);
        centreOnNotes();
    }

    void PianoRollView::centreOnNotes()
    {
        // The selected instrument's notes, or every note in the pattern when it has none.
        int lo = 127, hi = 0;
        if (const auto* p = pattern())
            for (const bool ownOnly : { true, false })
            {
                for (const auto& [inst, list] : p->notes)
                    if (! ownOnly || inst == studio.selectedInstrument())
                        for (const auto& n : list)
                        {
                            lo = std::min (lo, n.key);
                            hi = std::max (hi, n.key);
                        }
                if (hi >= lo)
                    break;
            }
        const auto centreKey = hi >= lo ? (lo + hi) / 2 : 60;
        scrollY = std::max (0, (127 - centreKey) * rowHeight - grid->getHeight() / 2);
        viewStart = 0.0;
        updateScrollBars();
        repaint();
    }

    void PianoRollView::zoomBy (double factor, double anchorBeat)
    {
        const auto anchorX = beatToX (anchorBeat);
        pxPerBeat = juce::jlimit (16.0, 480.0, pxPerBeat * factor);
        viewStart = std::max (0.0, anchorBeat - anchorX / pxPerBeat);
        updateScrollBars();
        repaint();
    }

    void PianoRollView::refreshHeader()
    {
        const juce::ScopedValueSetter<bool> guard (updatingHeader, true);
        instrumentBox.clear (juce::dontSendNotification);
        int i = 0, selected = -1;
        for (const auto& inst : studio.project().instruments)
        {
            instrumentBox.addItem (juce::String::fromUTF8 (inst.name.c_str()), ++i);
            if (inst.id == studio.selectedInstrument())
                selected = i - 1;
        }
        instrumentBox.setSelectedItemIndex (selected, juce::dontSendNotification);
        refreshLaneBox();
        {
            // The Scale button shows the song key and lights up while notes snap to it (ADR-0060).
            const auto pitched = activeKey().has_value();
            const auto songKey = pitched ? activeKey() : studio.songKey();
            scaleButton.setLabel (! songKey ? juce::String ("Scale: none")
                                  : chordSnap && scaleSnap ? juce::String ("Snap: chord tones")
                                  : "Scale: " + juce::String (model::scale::songKeyText (*songKey)));
            scaleButton.setToggleState (pitched && scaleSnap, juce::dontSendNotification);
            scaleButton.setTooltip (! songKey ? juce::String ("No song key yet. Click to set one: the piano roll then lights its scale and keeps notes in it")
                                  : ! pitched ? "Key " + juce::String (model::scale::songKeyName (*songKey)) + ". Drums ignore the key"
                                  : "Key " + juce::String (model::scale::songKeyName (*songKey)) + ". Scale snap "
                                        + (scaleSnap ? "on: new and moved notes stay in the key (hold Alt for any note)" : "off: any note")
                                        + ". Click for snap, chords and key options");
        }
        const auto* p = pattern();
        patternLabel.setText (p != nullptr ? "in  " + juce::String::fromUTF8 (p->name.c_str()) : juce::String ("No pattern"),
                              juce::dontSendNotification);

        if (studio.selectedPattern() != shownPattern || studio.selectedInstrument() != shownInstrument)
        {
            selection.clear();
            const bool patternChanged = studio.selectedPattern() != shownPattern;
            shownPattern = studio.selectedPattern();
            shownInstrument = studio.selectedInstrument();
            if (patternChanged && grid->getHeight() > 0)
                centreOnNotes();
        }
    }

    void PianoRollView::refreshLaneBox()
    {
        // Lanes with data in this pattern (for the selected instrument) are marked.
        std::set<int> used;
        if (const auto* p = pattern())
            if (const auto it = p->controls.find (studio.selectedInstrument()); it != p->controls.end())
                for (const auto& [number, points] : it->second)
                    if (! points.empty())
                        used.insert (number);
        auto label = [&used] (int number, const juce::String& name)
        {
            return used.count (number) != 0 ? name + "  (in use)" : name;
        };

        const juce::ScopedValueSetter<bool> guard (updatingHeader, true);
        laneBox.clear (juce::dontSendNotification);
        // Per-note properties first (ADR-0068), then the instrument's controllers.
        for (int p = 0; p < model::notes::propertyCount; ++p)
            laneBox.addItem (model::notes::propertyName (static_cast<model::notes::Property> (p)), velocityLaneId + p);
        laneBox.addSeparator();
        std::set<int> listed;
        for (const auto& c : model::commonControllers())
        {
            // Short names fit the box; the corner under the keys shows the CC number.
            laneBox.addItem (label (c.lane, c.name), controllerIdBase + c.lane);
            listed.insert (c.lane);
        }
        laneBox.addItem (label (model::programLane, "Program change"), controllerIdBase + model::programLane);
        listed.insert (model::programLane);
        juce::PopupMenu other;
        for (int group = 0; group < 120; group += 20)
        {
            juce::PopupMenu sub;
            for (int cc = group; cc < std::min (group + 20, 120); ++cc)
                sub.addItem (controllerIdBase + cc, label (cc, juce::String (juce::CharPointer_UTF8 (model::controllerName (cc).c_str()))));
            other.addSubMenu ("CC " + juce::String (group) + " to " + juce::String (std::min (group + 19, 119)), sub);
        }
        laneBox.getRootMenu()->addSubMenu ("Other controller", other);
        laneBox.setSelectedId (lane < 0 ? -lane : controllerIdBase + lane, juce::dontSendNotification);
        if (lane >= 0 && listed.count (lane) == 0)
            laneBox.setText (juce::String (juce::CharPointer_UTF8 (model::controllerName (lane).c_str())), juce::dontSendNotification);
    }

    void PianoRollView::showLane (int laneNumber)
    {
        lane = laneNumber < -model::notes::propertyCount || laneNumber > model::lastControlLane ? -1 : laneNumber;
        refreshLaneBox();
        velocity->repaint();
        repaint();
    }

    void PianoRollView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        if (secondRow)
            drawPanelHeader (g, getLocalBounds().withTrimmedTop (headerBarHeight).removeFromTop (headerBarHeight), {});
        auto corner = getLocalBounds().withTrimmedTop (headerBarHeight).removeFromBottom (velocityHeight + 10)
                          .withTrimmedLeft (noteControlsWidth()).removeFromLeft (keyboardWidth);
        g.setColour (colour::raised);
        g.fillRect (corner);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::semibold));
        const juce::String name = lane < 0 ? juce::String (model::notes::propertyName (static_cast<model::notes::Property> (-lane - 1))).toUpperCase()
                                : lane == model::pitchBendLane ? "BEND" : lane == model::programLane ? "PROGRAM" : "CC " + juce::String (lane);
        g.drawText (name, corner.withTrimmedBottom (10), juce::Justification::centred);
    }

    void PianoRollView::quantize (float strength, bool lengths)
    {
        auto* p = pattern();
        if (p == nullptr || notes() == nullptr)
            return;
        const auto gridBeats = snap == Snap::off ? 0.25 : snapBeats (snap, barBeats());
        const std::vector<model::Id> only (selection.begin(), selection.end());
        const auto before = studio.project();
        const auto moved = model::quantizeNotes (studio.project(), p->id, shownInstrument, gridBeats, strength, only, lengths);
        if (moved > 0)
            studio.checkpointFrom (before);
        studio.setMessage (moved > 0 ? "Quantized " + juce::String (moved) + (moved == 1 ? " note" : " notes")
                                     : juce::String ("Every note is already on the grid"));
    }

    namespace
    {
        enum EditItem
        {
            quantizeFull = 1, quantizeHalf, quantizeEnds,
            swingBase = 10,            // + percent index
            transposeUp = 30, transposeDown, octaveUp, octaveDown, reverseNotes, legatoNotes,
            humanizeLight = 40, humanizeMore, fitToKey,
            addNoteHere = 50, pasteHere, selectAll, deleteNote, duplicateNotes, copyNotes, cutNotes,
            showAllGhosts = 70, hideAllGhosts, ghostBase = 100,  // + instrument index
            triadBase = 5000, seventhBase = 5010,                // + scale degree
            articulationKeep = 6000, articulationBase = 6001,    // + technique index (ADR-0106)
            colourKeep = 6400, colourNone = 6401, colourBase = 6500   // + add-on index
        };
        constexpr int swingPercents[] { 55, 60, 67, 75 };
    }

    void PianoRollView::addEditItems (juce::PopupMenu& m)
    {
        const juce::String scope = selection.empty() ? "all notes" : "selected notes";
        m.addSectionHeader ("Quantize " + scope + " to " + (snap == Snap::off ? juce::String ("1/16") : snapBox.getText().fromFirstOccurrenceOf (": ", false, false)));
        m.addItem (quantizeFull, "Starts, fully (Q)");
        m.addItem (quantizeHalf, "Starts, 50% (keeps some feel)");
        m.addItem (quantizeEnds, "Starts and ends, fully");
        juce::PopupMenu swingMenu;
        for (size_t i = 0; i < std::size (swingPercents); ++i)
            swingMenu.addItem (swingBase + static_cast<int> (i), juce::String (swingPercents[i]) + "%" + (swingPercents[i] == 67 ? " (triplet feel)" : ""));
        m.addSubMenu ("Swing (offbeats of the snap; 50% is straight)", swingMenu);
        m.addSeparator();
        m.addSectionHeader ("Transform " + scope);
        m.addItem (transposeUp, "Transpose up a semitone (Up)");
        m.addItem (transposeDown, "Transpose down a semitone (Down)");
        m.addItem (octaveUp, "Transpose up an octave (Shift+Up)");
        m.addItem (octaveDown, "Transpose down an octave (Shift+Down)");
        m.addItem (reverseNotes, "Reverse");
        m.addItem (legatoNotes, "Legato (each note lasts until the next)");
        m.addItem (humanizeLight, "Humanize lightly (timing 1/64, velocity 5%)");
        m.addItem (humanizeMore, "Humanize more (timing 1/32, velocity 12%)");
        if (const auto k = activeKey())
            m.addItem (fitToKey, "Move notes outside " + juce::String (model::scale::songKeyName (*k)) + " into the key");
    }

    void PianoRollView::performEdit (int r)
    {
        const auto bpb = barBeats();
        const auto grid = snap == Snap::off ? 0.25 : snapBeats (snap, bpb);
        if (r == quantizeFull) quantize (1.0f, false);
        else if (r == quantizeHalf) quantize (0.5f, false);
        else if (r == quantizeEnds) quantize (1.0f, true);
        else if (r >= swingBase && r < swingBase + static_cast<int> (std::size (swingPercents)))
        {
            const auto pct = swingPercents[r - swingBase];
            transform ("Swing " + juce::String (pct) + "%", [grid, pct] (auto& l, const auto& ids)
                       { return model::notes::swing (l, ids, grid, pct / 100.0); });
        }
        else if (r >= transposeUp && r <= octaveDown)
        {
            const int amount = r == transposeUp ? 1 : r == transposeDown ? -1 : r == octaveUp ? 12 : -12;
            transform ("Transposed", [amount] (auto& l, const auto& ids) { return model::notes::transpose (l, ids, amount); });
        }
        else if (r == fitToKey)
        {
            if (const auto k = activeKey())
            {
                const auto songKey = *k;
                transform ("Moved into the key:", [songKey] (auto& l, const auto& ids)
                {
                    int moved = 0;
                    for (auto& n : l)
                        if ((ids.empty() || ids.count (n.id) > 0) && ! model::scale::inKey (n.key, songKey))
                        {
                            n.key = model::scale::snapToKey (n.key, songKey);
                            ++moved;
                        }
                    return moved;
                });
            }
        }
        else if (r == reverseNotes)
            transform ("Reversed", [] (auto& l, const auto& ids) { return model::notes::reverse (l, ids); });
        else if (r == legatoNotes)
            transform ("Legato on", [] (auto& l, const auto& ids) { return model::notes::legato (l, ids); });
        else if (r == humanizeLight || r == humanizeMore)
        {
            const auto timing = r == humanizeLight ? 1.0 / 16.0 : 1.0 / 8.0;   // 1/64 and 1/32 note, in beats
            const auto vel = r == humanizeLight ? 0.05f : 0.12f;
            const auto seed = static_cast<std::uint32_t> (juce::Random::getSystemRandom().nextInt());
            transform ("Humanized", [timing, vel, seed] (auto& l, const auto& ids) { return model::notes::humanize (l, ids, timing, vel, seed); });
        }
    }

    void PianoRollView::transform (const juce::String& what, const std::function<int (std::vector<model::Note>&, const std::set<model::Id>&)>& fn)
    {
        auto* list = notes();
        if (list == nullptr || list->empty())
        {
            studio.setMessage ("No notes to change.");
            return;
        }
        const auto before = studio.project();
        auto copy = *list;
        const auto changedCount = fn (copy, selection);
        if (changedCount < 0)
        {
            studio.setMessage (what + ": not done, some notes would leave the MIDI range (0 to 127).");
            return;
        }
        if (changedCount == 0)
        {
            studio.setMessage (what + ": no notes needed to change.");
            return;
        }
        *list = std::move (copy);
        double end = 0.0;
        for (const auto& n : *list)
            end = std::max (end, n.startBeat + n.lengthBeats);
        extendPatternToFit (end);
        studio.checkpointFrom (before);
        studio.changed();
        studio.setMessage (what + " " + juce::String (changedCount) + (changedCount == 1 ? " note" : " notes"));
    }

    void PianoRollView::showQuantizeMenu()
    {
        juce::PopupMenu m;
        addEditItems (m);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&quantizeButton), [this] (int r) { performEdit (r); });
    }

    void PianoRollView::showNoteMenu (juce::Point<int> gridPosition, double beat, int key, model::Id noteUnderMouse)
    {
        auto* p = pattern();
        if (p == nullptr)
            return;
        auto& song = studio.project();
        const auto start = std::max (0.0, snapDown (beat, snap, barBeats()));
        if (noteUnderMouse != model::invalidId && selection.count (noteUnderMouse) == 0)
        {
            selection = { noteUnderMouse };
            grid->repaint();
        }

        key = keyInScale (key, false, false);
        juce::PopupMenu m;
        m.addItem (addNoteHere, "Add note here (" + noteName (key) + ")");
        // The song key's chords, built on the row clicked (ADR-0060).
        if (const auto k = activeKey())
        {
            juce::PopupMenu triads, sevenths;
            for (int d = 0; d < 7; ++d)
            {
                const auto numeral = juce::String::fromUTF8 (model::scale::romanNumeral (d, *k).c_str());
                triads.addItem (triadBase + d, numeral + "   " + juce::String (model::scale::chordNameOnDegree (d, *k)));
                sevenths.addItem (seventhBase + d, juce::String::fromUTF8 (model::scale::romanNumeral (d, *k, 4).c_str()) + "   "
                                                       + juce::String (model::scale::chordNameOnDegree (d, *k, 4)));
            }
            m.addSubMenu ("Add chord in " + juce::String (model::scale::songKeyName (*k)), triads);
            m.addSubMenu ("Add seventh chord in " + juce::String (model::scale::songKeyName (*k)), sevenths);
        }
        else
        {
            m.addItem (-1, "Add chord (set the song key first: Scale button or Key in the top bar)", false);
        }
        m.addItem (pasteHere, "Paste here", ! noteClipboard.empty());
        if (noteUnderMouse != model::invalidId || ! selection.empty())
        {
            m.addItem (copyNotes, "Copy");
            m.addItem (cutNotes, "Cut");
            m.addItem (duplicateNotes, "Duplicate (repeat after the selection)");
            m.addItem (deleteNote, selection.size() > 1 ? "Delete selected notes" : "Delete note");
        }
        m.addItem (selectAll, "Select all");
        if (const auto* inst = song.findInstrument (studio.selectedInstrument());
            inst != nullptr && inst->articulationMap && ! selection.empty())
            m.addSubMenu ("Articulation", articulationMenu (*inst->articulationMap));
        m.addSeparator();
        addEditItems (m);

        // Other instruments of the pattern: whether their notes show behind these.
        juce::PopupMenu ghosts;
        int index = 0;
        bool any = false;
        for (const auto& inst : song.instruments)
        {
            ++index;
            if (inst.id == studio.selectedInstrument() || p->notes.count (inst.id) == 0 || p->notes.at (inst.id).empty())
                continue;
            any = true;
            ghosts.addItem (ghostBase + index - 1, juce::String::fromUTF8 (inst.name.c_str()), true, hiddenGhosts.count (inst.id) == 0);
        }
        if (any)
        {
            ghosts.addSeparator();
            ghosts.addItem (showAllGhosts, "Show all");
            ghosts.addItem (hideAllGhosts, "Hide all");
            m.addSeparator();
            m.addSubMenu ("Other instruments' notes", ghosts);
        }

        juce::Component::SafePointer<PianoRollView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (juce::Rectangle<int> (1, 1).withPosition (grid->localPointToGlobal (gridPosition))),
                         [safe, start, key] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& v = *safe;
            auto& songNow = v.studio.project();
            auto* pat = v.pattern();
            if (pat == nullptr)
                return;
            if (r >= triadBase && r < seventhBase + 7)
            {
                v.addChord (start, key, (r - triadBase) % 10, r >= seventhBase ? 4 : 3);
                return;
            }
            if (r == addNoteHere)
            {
                v.studio.checkpoint();
                const auto id = songNow.addNote (pat->id, v.studio.selectedInstrument(), v.newNote (start, v.lastLength, key));
                v.extendPatternToFit (start + v.lastLength);
                v.selection = { id };
                v.studio.changed();
            }
            else if (r == pasteHere) v.paste (start);
            else if (r == copyNotes || r == cutNotes) v.copySelection (r == cutNotes);
            else if (r == duplicateNotes)
            {
                v.copySelection (false);
                double end = 0.0;
                if (auto* list = v.notes())
                    for (const auto& n : *list)
                        if (v.selection.count (n.id) > 0)
                            end = std::max (end, n.startBeat + n.lengthBeats);
                v.paste (std::ceil (end - 1.0e-9));
            }
            else if (r == deleteNote)
            {
                if (auto* list = v.notes())
                {
                    v.studio.checkpoint();
                    list->erase (std::remove_if (list->begin(), list->end(), [&v] (const auto& n) { return v.selection.count (n.id) > 0; }), list->end());
                    v.selection.clear();
                    v.studio.changed();
                }
            }
            else if (r == selectAll)
            {
                v.selection.clear();
                if (auto* list = v.notes())
                    for (const auto& n : *list)
                        v.selection.insert (n.id);
                v.grid->repaint();
            }
            else if (r == showAllGhosts) { v.hiddenGhosts.clear(); v.grid->repaint(); }
            else if (r == hideAllGhosts)
            {
                for (const auto& [instId, list] : pat->notes)
                    if (instId != v.studio.selectedInstrument())
                        v.hiddenGhosts.insert (instId);
                v.grid->repaint();
            }
            else if (r >= ghostBase)
            {
                const auto i = static_cast<size_t> (r - ghostBase);
                if (i < songNow.instruments.size())
                {
                    const auto id = songNow.instruments[i].id;
                    if (v.hiddenGhosts.count (id) > 0) v.hiddenGhosts.erase (id); else v.hiddenGhosts.insert (id);
                    v.grid->repaint();
                }
            }
            else if (r >= articulationKeep && r < colourBase + 256)
                v.applyArticulation (r);
            else
                v.performEdit (r);
        });
    }

    juce::PopupMenu PianoRollView::articulationMenu (const model::articulation::Map& map)
    {
        // Ticks show what every selected note asks for.
        std::optional<std::string> technique;
        std::optional<std::optional<std::vector<std::string>>> addOns;
        bool sameTechnique = true, sameAddOns = true;
        if (const auto* list = notes())
            for (const auto& n : *list)
                if (selection.count (n.id) > 0)
                {
                    if (! technique) technique = n.articulation;
                    else sameTechnique = sameTechnique && *technique == n.articulation;
                    if (! addOns) addOns = n.articulationAddOns;
                    else sameAddOns = sameAddOns && *addOns == n.articulationAddOns;
                }
        juce::PopupMenu m;
        m.addSectionHeader ("Technique (one at a time)");
        m.addItem (articulationKeep, "Keep the one before", true, sameTechnique && technique && technique->empty());
        struct ColourItem { int id; juce::String label; bool on; };
        std::vector<ColourItem> colours;
        for (size_t i = 0; i < map.articulations.size(); ++i)
        {
            const auto& a = map.articulations[i];
            const auto label = juce::String::fromUTF8 (a.label.c_str())
                               + (a.remoteTrigger.empty() ? juce::String() : "   (" + juce::String::fromUTF8 (a.remoteTrigger.c_str()) + ")");
            if (map.isAddOn (a.id))
            {
                const bool on = sameAddOns && addOns && *addOns && std::find ((*addOns)->begin(), (*addOns)->end(), a.id) != (*addOns)->end();
                colours.push_back ({ colourBase + static_cast<int> (i), label, on });
            }
            else
            {
                m.addItem (articulationBase + static_cast<int> (i), label, true, sameTechnique && technique && *technique == a.id);
            }
        }
        if (! colours.empty())
        {
            m.addSeparator();
            m.addSectionHeader ("Colours (they stack)");
            m.addItem (colourKeep, "Keep the ones before", true, sameAddOns && addOns && ! *addOns);
            m.addItem (colourNone, "None", true, sameAddOns && addOns && *addOns && (*addOns)->empty());
            for (const auto& item : colours)
                m.addItem (item.id, item.label, true, item.on);
        }
        return m;
    }

    void PianoRollView::applyArticulation (int r)
    {
        const auto* inst = studio.project().findInstrument (studio.selectedInstrument());
        if (inst == nullptr || ! inst->articulationMap || selection.empty())
            return;
        const auto& map = *inst->articulationMap;
        auto index = [&map] (int base, int item) -> const model::articulation::Articulation*
        {
            const auto i = static_cast<size_t> (item - base);
            return i < map.articulations.size() ? &map.articulations[i] : nullptr;
        };
        std::function<void (model::Note&)> change;
        juce::String what;
        if (r == articulationKeep)
        {
            change = [] (model::Note& n) { n.articulation.clear(); };
            what = "Technique: keep the one before on";
        }
        else if (r >= articulationBase && r < colourKeep)
        {
            const auto* a = index (articulationBase, r);
            if (a == nullptr)
                return;
            change = [id = a->id] (model::Note& n) { n.articulation = id; };
            what = juce::String::fromUTF8 (a->label.c_str()) + " on";
        }
        else if (r == colourKeep)
        {
            change = [] (model::Note& n) { n.articulationAddOns.reset(); };
            what = "Colours: keep the ones before on";
        }
        else if (r == colourNone)
        {
            change = [] (model::Note& n) { n.articulationAddOns = std::vector<std::string> {}; };
            what = "No colours on";
        }
        else
        {
            const auto* a = index (colourBase, r);
            if (a == nullptr)
                return;
            // Toggles the colour on every selected note: on unless all of them already have it.
            bool allHave = true;
            if (const auto* list = notes())
                for (const auto& n : *list)
                    if (selection.count (n.id) > 0)
                        allHave = allHave && n.articulationAddOns
                                  && std::find (n.articulationAddOns->begin(), n.articulationAddOns->end(), a->id) != n.articulationAddOns->end();
            change = [id = a->id, allHave] (model::Note& n)
            {
                auto list = n.articulationAddOns.value_or (std::vector<std::string> {});
                list.erase (std::remove (list.begin(), list.end(), id), list.end());
                if (! allHave)
                    list.push_back (id);
                n.articulationAddOns = std::move (list);
            };
            what = juce::String::fromUTF8 (a->label.c_str()) + (allHave ? " off on" : " on");
        }
        transform (what, [&change] (auto& l, const auto& ids)
        {
            int changed = 0;
            for (auto& n : l)
                if (ids.count (n.id) > 0)
                {
                    const auto before = n;
                    change (n);
                    changed += n == before ? 0 : 1;
                }
            return changed;
        });
    }

    void PianoRollView::copySelection (bool cut)
    {
        auto* list = notes();
        if (list == nullptr || selection.empty())
            return;
        noteClipboard.clear();
        double first = 1.0e18;
        for (const auto& n : *list)
            if (selection.count (n.id) > 0)
            {
                noteClipboard.push_back (n);
                first = std::min (first, n.startBeat);
            }
        for (auto& n : noteClipboard)
            n.startBeat -= first;
        if (cut)
        {
            studio.checkpoint();
            list->erase (std::remove_if (list->begin(), list->end(), [this] (const auto& n) { return selection.count (n.id) > 0; }), list->end());
            selection.clear();
            studio.changed();
        }
        studio.setMessage ((cut ? "Cut " : "Copied ") + juce::String (noteClipboard.size()) + (noteClipboard.size() == 1 ? " note" : " notes"));
    }

    void PianoRollView::paste (double atBeat)
    {
        auto* p = pattern();
        if (p == nullptr || noteClipboard.empty() || studio.selectedInstrument() == model::invalidId)
            return;
        studio.checkpoint();
        selection.clear();
        double end = 0.0;
        for (auto n : noteClipboard)
        {
            n.id = model::invalidId;
            n.startBeat += std::max (0.0, atBeat);
            end = std::max (end, n.startBeat + n.lengthBeats);
            selection.insert (studio.project().addNote (p->id, studio.selectedInstrument(), n));
        }
        extendPatternToFit (end);
        studio.changed();
        studio.setMessage ("Pasted " + juce::String (noteClipboard.size()) + (noteClipboard.size() == 1 ? " note" : " notes"));
    }

    void PianoRollView::extendPatternToFit (double endBeat)
    {
        auto* p = pattern();
        if (p == nullptr || endBeat <= p->lengthBeats())
            return;
        const auto steps = static_cast<int> (std::ceil (endBeat / model::beatsPerStep / 16.0)) * 16;
        p->lengthSteps = juce::jlimit (16, model::maxPatternSteps, steps);
        for (auto& [inst, lane] : p->steps)
            lane.resize (static_cast<size_t> (p->lengthSteps), 0);
    }

    double PianoRollView::stepBeats() const
    {
        return snap == Snap::off ? 0.25 : snapBeats (snap, barBeats());
    }

    void PianoRollView::setTool (Tool t)
    {
        tool = t;
        toolBox.setSelectedId (static_cast<int> (t) + 1, juce::dontSendNotification);
        const char* hints[] { "Draw: click adds a note, drag moves or resizes it",
                              "Paint: drag to add a note on every snap step",
                              "Delete: click or drag over notes to remove them",
                              "Mute: click or drag over notes to silence them (again to unmute)",
                              "Slice: drag down across notes to cut them at that time",
                              "Select: drag a box to select notes",
                              "Zoom: click zooms in, right-click zooms out",
                              "Stamp: click to place the chord chosen in Tools > Chord stamp" };
        studio.setMessage (hints[static_cast<int> (t)]);
        grid->setMouseCursor (t == Tool::draw || t == Tool::select || t == Tool::stamp ? juce::MouseCursor::NormalCursor
                              : t == Tool::zoom ? juce::MouseCursor::UpDownLeftRightResizeCursor : juce::MouseCursor::CrosshairCursor);
        grid->repaint();
    }

    void PianoRollView::setTyping (bool on)
    {
        studio.setTypingKeyboard (on);   // the typing keyboard is app-wide now (ADR-0072)
        typingButton.setToggleState (on, juce::dontSendNotification);
        if (on)
            grid->grabKeyboardFocus();
    }

    void PianoRollView::setStepRecord (bool on)
    {
        stepRecord = on;
        studio.player().setNoteTap (on);
        stepButton.setToggleState (on, juce::dontSendNotification);
        if (on)
        {
            // Start after the selected notes, or at the last click.
            double end = -1.0;
            if (auto* list = notes())
                for (const auto& n : *list)
                    if (selection.count (n.id) > 0)
                        end = std::max (end, n.startBeat + n.lengthBeats);
            stepCursor = end >= 0.0 ? end : pasteBeat;
            grid->grabKeyboardFocus();
        }
        studio.setMessage (on ? juce::String ("Step record on: play a note or chord to write it at the red cursor")
                              : juce::String ("Step record off"));
        grid->repaint();
    }

    void PianoRollView::pollStepRecord()
    {
        std::vector<engine::ProjectPlayer::TappedNote> played;
        studio.player().takeTappedNotes (played);
        auto* p = pattern();
        if (played.empty() || p == nullptr || studio.selectedInstrument() == model::invalidId)
            return;
        // Notes that arrive together (one poll, 25 ms) form a chord on one step.
        studio.checkpoint();
        const auto length = stepBeats();
        selection.clear();
        for (const auto& t : played)
            selection.insert (studio.project().addNote (p->id, studio.selectedInstrument(),
                                                        model::Note { model::invalidId, stepCursor, length, t.key, t.velocity / 127.0f }));
        stepCursor += length;
        extendPatternToFit (stepCursor);
        studio.changed();
    }

    double PianoRollView::recordingOrigin() const
    {
        if (studio.patternMode())
            return 0.0;
        const auto& live = studio.livePreview();
        // The clip being recorded over, else the bar the new clip will start at.
        if (const auto* t = studio.project().findTrack (live.noteTrackId))
            for (const auto& c : t->clips)
                if (c.kind == model::ClipKind::pattern && c.patternId == studio.selectedPattern()
                    && live.fromBeat >= c.startBeat && live.fromBeat < c.endBeat())
                    return c.startBeat;
        const auto bar = std::max (0.25, studio.project().beatsPerBar());
        return std::floor (live.fromBeat / bar + 1.0e-9) * bar;
    }

    void PianoRollView::followRecording()
    {
        const bool on = studio.isRecording();
        if (recordButton.getToggleState() != on)
        {
            recordButton.setToggleState (on, juce::dontSendNotification);
            grid->repaint();
        }
        if (! on)
            return;
        if ((! studio.patternMode() || studio.isPatternRunningOn()) && studio.isPlaying())   // keep the playhead in view, a page at a time
        {
            const auto beat = studio.playhead() - recordingOrigin();
            const auto page = grid->getWidth() / pxPerBeat;
            if (page > 0.0 && (beat > viewStart + page * 0.95 || (beat >= 0.0 && beat < viewStart)))
            {
                viewStart = std::max (0.0, beat - page * 0.05);
                updateScrollBars();
                velocity->repaint();
            }
        }
        const auto& played = studio.livePreview().midi;
        if (played.empty())
            return;
        if (const auto key = static_cast<int> (played.back().data1); (played.back().status & 0xf0) == 0x90
            && (keyToY (key) < 0 || keyToY (key) + rowHeight > grid->getHeight()))   // a key out of view: bring it in
        {
            scrollY = std::max (0, (127 - key) * rowHeight - grid->getHeight() / 2);
            updateScrollBars();
            keyboard->repaint();
        }
        grid->repaint();
    }

    int PianoRollView::noteControlsWidth() const noexcept
    {
        const bool room = getWidth() - NoteControls::openWidth - keyboardWidth >= narrowestGrid;
        return noteControlsWanted && room ? NoteControls::openWidth : NoteControls::foldedWidth;
    }

    void PianoRollView::showNoteControls (bool open)
    {
        noteControlsWanted = open;
        resized();
        repaint();
    }

    void PianoRollView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        recordButton.setBounds (bar.removeFromLeft (bar.getHeight()));   // first, so a narrow dock never hides it
        bar.removeFromLeft (space::xs);
        instrumentBox.setBounds (bar.removeFromLeft (170 - bar.getHeight() - space::xs));
        bar.removeFromLeft (space::sm);
        toolBox.setBounds (bar.removeFromLeft (96));
        bar.removeFromLeft (space::sm);
        toolsButton.setBounds (bar.removeFromLeft (84));
        bar.removeFromLeft (space::xs);
        // Show dedicated MIDI button beside Tools when toolbar width has room; in narrow docks,
        // the same MIDI submenu remains reachable inside Tools without clipping Snap/Quantize/Scale.
        const int rightReserve = 150 + space::sm + 104 + space::sm + 112 + space::sm + bar.getHeight() * 2 + space::xs + space::sm + 176 + space::sm;
        const bool showMidiBtn = bar.getWidth() - rightReserve >= 74 + bar.getHeight() + 20 + space::sm;
        midiButton.setVisible (showMidiBtn);
        if (showMidiBtn)
        {
            midiButton.setBounds (bar.removeFromLeft (72));
            bar.removeFromLeft (space::xs);
        }
        colourButton.setBounds (bar.removeFromLeft (bar.getHeight() + 20));
        bar.removeFromLeft (space::sm);
        // What the header has no room for goes to the open Note controls, so no control is squeezed away
        // (ADR-0230): first the lane box, typing and step record, then Scale and Quantize, then Snap.
        const bool controlsOpen = noteControlsWidth() == NoteControls::openWidth;
        const int snapRoom = 150 + space::sm, actionRoom = 104 + 112 + 2 * space::sm, tightActionRoom = 104 + 76 + 2 * space::sm;
        const int laneRoom = bar.getHeight() * 2 + space::xs + space::sm + 176 + space::sm;
        NoteControls::Hosted hosted;
        hosted.snap = bar.getWidth() < 120;
        hosted.actions = bar.getWidth() < snapRoom + tightActionRoom;
        hosted.lane = bar.getWidth() < snapRoom + actionRoom + laneRoom;
        // Folded, they go to a second row under the header instead.
        secondRow = ! controlsOpen && hosted.lane;
        noteControls->setFolded (! controlsOpen);
        noteControls->hostHeaderControls (controlsOpen ? hosted : NoteControls::Hosted {});
        if (secondRow)
        {
            auto row = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
            const auto put = [&row] (juce::Component& c, int width, int gap)
            {
                c.setBounds (row.removeFromLeft (width));
                row.removeFromLeft (gap);
            };
            put (laneBox, 176, space::sm);
            put (typingButton, row.getHeight(), space::xs);
            put (stepButton, row.getHeight(), space::sm);
            if (hosted.actions)
            {
                put (scaleButton, 112, space::sm);
                put (quantizeButton, 104, space::sm);
            }
            if (hosted.snap)
                put (snapBox, 150, 0);
        }
        if (! hosted.snap)
        {
            snapBox.setBounds (bar.removeFromRight (150));
            bar.removeFromRight (space::sm);
        }
        if (! hosted.actions)
        {
            quantizeButton.setBounds (bar.removeFromRight (104));
            bar.removeFromRight (space::sm);
            scaleButton.setBounds (bar.removeFromRight (112));
            bar.removeFromRight (space::sm);
        }
        if (! hosted.lane)
        {
            stepButton.setBounds (bar.removeFromRight (bar.getHeight()));
            bar.removeFromRight (space::xs);
            typingButton.setBounds (bar.removeFromRight (bar.getHeight()));
            bar.removeFromRight (space::sm);
            laneBox.setBounds (bar.removeFromRight (176));
            bar.removeFromRight (space::sm);
        }
        patternLabel.setBounds (bar.removeFromLeft (std::min (200, bar.getWidth())));   // the pattern name gives way first
        patternLabel.setVisible (patternLabel.getWidth() >= 64);   // a sliver of a name says nothing

        noteControls->setBounds (r.removeFromLeft (noteControlsWidth()));
        hScroll.setBounds (r.removeFromBottom (10).withTrimmedLeft (keyboardWidth).withTrimmedRight (10));
        auto velocityRow = r.removeFromBottom (velocityHeight);
        vScroll.setBounds (r.removeFromRight (10));
        velocityRow.removeFromRight (10);
        keyboard->setBounds (r.removeFromLeft (keyboardWidth));
        grid->setBounds (r);
        velocity->setBounds (velocityRow.withTrimmedLeft (keyboardWidth));

        if (scrollY == 0)
            centreOnNotes();
        updateScrollBars();
    }

    void PianoRollView::updateScrollBars()
    {
        const auto* p = pattern();
        const auto lengthBeats = std::max (16.0, (p != nullptr ? p->lengthBeats() : 4.0) + 8.0);
        hScroll.setRangeLimits (0.0, std::max (lengthBeats, viewStart + grid->getWidth() / pxPerBeat), juce::dontSendNotification);
        hScroll.setCurrentRange (viewStart, grid->getWidth() / pxPerBeat, juce::dontSendNotification);
        vScroll.setRangeLimits (0.0, 128.0 * rowHeight, juce::dontSendNotification);
        vScroll.setCurrentRange (scrollY, grid->getHeight(), juce::dontSendNotification);
        scrollY = static_cast<int> (vScroll.getCurrentRangeStart());
    }

    void PianoRollView::scrollBarMoved (juce::ScrollBar* bar, double start)
    {
        if (bar == &hScroll)
            viewStart = std::max (0.0, start);
        else
            scrollY = static_cast<int> (start);
        keyboard->repaint();
        grid->repaint();
        velocity->repaint();
    }

    void PianoRollView::projectChanged()
    {
        // Forget selected notes that no longer exist.
        if (auto* list = notes())
        {
            std::set<model::Id> alive;
            for (const auto& n : *list)
                if (selection.count (n.id) > 0)
                    alive.insert (n.id);
            selection = std::move (alive);
        }
        refreshHeader();
        noteControls->sync();
        updateScrollBars();
        grid->repaint();
        velocity->repaint();
    }

    void PianoRollView::selectionChanged()
    {
        refreshHeader();
        noteControls->sync();
        updateScrollBars();
        repaint();
    }

    void PianoRollView::timerCallback()
    {
        if (stepRecord)
            pollStepRecord();
        followRecording();
        noteControls->syncSelection();   // the selection changes in many places, without an event
        if (typingButton.getToggleState() != studio.typingKeyboard())   // Ctrl+T works in every view
            typingButton.setToggleState (studio.typingKeyboard(), juce::dontSendNotification);
        double beat = -1.0;
        if (studio.isPlaying())
            if (const auto* p = pattern())
            {
                const auto playhead = studio.playhead();
                if (studio.patternMode())   // Pattern mode plays this pattern from beat 0, looped (ADR-0064)
                    beat = studio.isPatternRunningOn() ? playhead : std::fmod (std::max (0.0, playhead), p->lengthBeats());
                else if (studio.isRecording())
                    beat = playhead - recordingOrigin();
                else
                for (const auto& t : studio.project().tracks)
                    for (const auto& c : t.clips)
                        if (c.kind == model::ClipKind::pattern && c.patternId == p->id && playhead >= c.startBeat
                            && playhead < c.startBeat + c.lengthBeats)
                            beat = std::fmod (playhead - c.startBeat, p->lengthBeats());
            }

        const auto x = beat >= 0.0 ? beatToX (beat) : -1.0;
        if (std::abs (x - lastPlayheadX) < 0.5)
            return;
        grid->playheadBeat = beat;
        for (auto px : { lastPlayheadX, x })
            if (px >= 0.0)
                grid->repaint (static_cast<int> (px) - 2, 0, 5, grid->getHeight());
        lastPlayheadX = x;
    }

    // Song key (ADR-0060) -----------------------------------------------------------------
    std::optional<model::scale::SongKey> PianoRollView::activeKey() const
    {
        const auto inst = studio.selectedInstrument();
        if (inst == model::invalidId || ! model::scale::isPitched (studio.project(), inst))
            return std::nullopt;
        if (! studio.songKey() && studio.project().keyChanges.empty())
            return std::nullopt;
        // After a key change the pattern follows the key where it first plays (ADR-0074).
        return model::harmony::keyAt (studio.project(), patternSongStart().value_or (0.0));
    }

    std::vector<PianoRollView::VisibleChord> PianoRollView::visibleChords (int width) const
    {
        std::vector<VisibleChord> out;
        const auto& song = studio.project();
        if (song.chords.empty() || ! activeKey())
            return out;
        const auto start = patternSongStart();
        if (! start)
            return out;
        for (const auto& c : song.chords)
        {
            const auto x0 = static_cast<float> (beatToX (c.beat - *start));
            const auto x1 = static_cast<float> (beatToX (c.beat + c.lengthBeats - *start));
            if (x1 < 0.0f || x0 > static_cast<float> (width))
                continue;
            out.push_back ({ c, model::harmony::keyAt (song, c.beat), x0, x1 });
        }
        return out;
    }

    std::optional<double> PianoRollView::patternSongStart() const
    {
        const auto* p = pattern();
        if (p == nullptr)
            return std::nullopt;
        std::optional<double> best;
        for (const auto& t : studio.project().tracks)
            for (const auto& c : t.clips)
                if (c.kind == model::ClipKind::pattern && c.patternId == p->id)
                {
                    const auto zero = c.startBeat - c.patternOffsetBeats;
                    if (! best || zero < *best)
                        best = zero;
                }
        return best;
    }

    const model::ChordSymbol* PianoRollView::chordAtPatternBeat (double beat, model::scale::SongKey* keyOut) const
    {
        const auto& song = studio.project();
        if (song.chords.empty())
            return nullptr;
        const auto start = patternSongStart();
        if (! start)
            return nullptr;
        const auto at = *start + beat;
        const auto* c = model::harmony::chordAt (song, at);
        if (c != nullptr && keyOut != nullptr)
            *keyOut = model::harmony::keyAt (song, c->beat);
        return c;
    }

    int PianoRollView::keyInScale (int key, bool preferUp, bool bypass, double atBeat) const
    {
        if (! scaleSnap || bypass)
            return key;
        if (chordSnap && atBeat >= 0.0 && activeKey())
        {
            model::scale::SongKey ck;
            if (const auto* c = chordAtPatternBeat (atBeat, &ck))
            {
                const auto tones = model::harmony::pitchClasses (*c, ck);
                // Nearest chord tone, ties going the way the note moves.
                for (int d = 0; d <= 6; ++d)
                    for (const auto k : preferUp ? std::array<int, 2> { key + d, key - d } : std::array<int, 2> { key - d, key + d })
                        if (k >= 0 && k <= 127 && std::find (tones.begin(), tones.end(), ((k % 12) + 12) % 12) != tones.end())
                            return k;
            }
        }
        const auto k = activeKey();
        return k ? model::scale::snapToKey (key, *k, preferUp) : key;
    }

    void PianoRollView::addChord (double startBeat, int nearKey, int degree, int count)
    {
        auto* p = pattern();
        const auto k = activeKey();
        if (p == nullptr || ! k)
            return;
        studio.checkpoint();
        selection.clear();
        for (const auto n : model::scale::chordOnDegree (degree, *k, nearKey, count))
            selection.insert (studio.project().addNote (p->id, studio.selectedInstrument(), newNote (startBeat, lastLength, n)));
        extendPatternToFit (startBeat + lastLength);
        studio.changed();
        studio.setMessage ("Added " + juce::String (model::scale::chordNameOnDegree (degree, *k, count)) + " ("
                           + juce::String::fromUTF8 (model::scale::romanNumeral (degree, *k, count).c_str()) + " in "
                           + juce::String (model::scale::songKeyName (*k)) + ")");
    }

    void PianoRollView::showScaleMenu()
    {
        using model::scale::Mode;
        using model::scale::SongKey;
        enum { snapItem = 1, rowsItem, fitItem, clearItem, chordSnapItem, stripItem, panelItem, keyBase = 100, moveBase = 200 };
        const auto current = studio.songKey();
        const bool pitched = activeKey().has_value();

        juce::PopupMenu keys, move;
        for (int i = 0; i < 24; ++i)
        {
            const SongKey k { i % 12, i < 12 ? Mode::major : Mode::minor };
            if (i == 12)
            {
                keys.addColumnBreak();
                move.addColumnBreak();
            }
            keys.addItem (keyBase + i, juce::String (model::scale::songKeyName (k)), true, current == k);
            move.addItem (moveBase + i, juce::String (model::scale::songKeyName (k)), current.has_value() && current != k);
        }

        juce::PopupMenu m;
        if (current)
            m.addSectionHeader ("Key: " + juce::String (model::scale::songKeyName (*current)) + (pitched ? juce::String() : juce::String (" (drums ignore it)")));
        const bool hasChords = ! studio.project().chords.empty() && patternSongStart().has_value();
        m.addItem (snapItem, "Snap notes to the scale (hold Alt for any note)", current.has_value(), scaleSnap && ! chordSnap);
        m.addItem (chordSnapItem, "Snap notes to the chord's tones (chord lane)", current.has_value() && hasChords, scaleSnap && chordSnap);
        m.addItem (stripItem, "Show the chords over the notes", ! studio.project().chords.empty(), chordStrip);
        m.addItem (rowsItem, "Light the scale's rows", current.has_value(), scaleRows);
        m.addItem (fitItem, selection.empty() ? "Move notes outside the key into it" : "Move selected notes outside the key into it", pitched);
        m.addSeparator();
        m.addSubMenu (current ? "Change key (notes stay)" : "Set the song key", keys);
        m.addSubMenu ("Change key and move the notes", move, current.has_value());
        m.addItem (clearItem, "No key", current.has_value());
        m.addItem (panelItem, "Other scales and key changes...");

        juce::Component::SafePointer<PianoRollView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&scaleButton), [safe] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            auto& v = *safe;
            if (r == snapItem)
            {
                v.scaleSnap = v.chordSnap ? true : ! v.scaleSnap;
                v.chordSnap = false;
                v.studio.setMessage (v.scaleSnap ? "Scale snap on: notes stay in the key (hold Alt for any note)" : "Scale snap off: any note");
            }
            else if (r == chordSnapItem)
            {
                v.chordSnap = ! (v.scaleSnap && v.chordSnap);
                v.scaleSnap = v.chordSnap ? true : v.scaleSnap;
                v.studio.setMessage (v.chordSnap ? "Chord snap on: new and moved notes land on the tones of the chord above them (hold Alt for any note)"
                                                 : "Chord snap off: notes snap to the scale");
            }
            else if (r == stripItem)
                v.chordStrip = ! v.chordStrip;
            else if (r == panelItem)
                KeyPanel::open (v.studio, v.scaleButton, v.scaleButton.getLocalBounds(), 0.0);
            else if (r == rowsItem)
                v.scaleRows = ! v.scaleRows;
            else if (r == fitItem)
                v.performEdit (fitToKey);
            else if (r == clearItem)
                v.studio.setSongKey (std::nullopt);
            else if (r >= moveBase && r < moveBase + 24)
            {
                const SongKey to { (r - moveBase) % 12, r - moveBase < 12 ? Mode::major : Mode::minor };
                const auto moved = v.studio.moveSongToKey (to);
                v.studio.setMessage ("Key " + juce::String (model::scale::songKeyName (to)) + ": moved " + juce::String (moved)
                                     + (moved == 1 ? " note" : " notes") + " (drums stay). Undo puts them back.");
            }
            else if (r >= keyBase && r < keyBase + 24)
            {
                const SongKey k { (r - keyBase) % 12, r - keyBase < 12 ? Mode::major : Mode::minor };
                v.studio.setSongKey (k);
                v.studio.setMessage ("Key " + juce::String (model::scale::songKeyName (k)) + ". Notes outside it are marked; nothing moved.");
            }
            v.refreshHeader();
            v.repaint();
        });
    }

    void PianoRollView::repaintNotes()
    {
        grid->repaint();
        velocity->repaint();
    }

    juce::Component* PianoRollView::gridComponent() const noexcept { return grid.get(); }
}
