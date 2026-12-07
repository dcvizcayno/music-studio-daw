#include "PianoRollView.h"

#include <ms/model/Recording.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int keyboardWidth = 64;
        constexpr int velocityHeight = 72;
        constexpr int resizeHandle = 6;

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
    }

    // =================================================================================
    class PianoRollView::Keyboard final : public juce::Component
    {
    public:
        explicit Keyboard (PianoRollView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::raised);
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
                    g.setColour (juce::Colour (0xffd9dce3));
                    g.fillRect (row);
                    g.setColour (pressed ? colour::accent : juce::Colour (0xff15181d));
                    g.fillRoundedRectangle (row.withWidth (getWidth() * 60 / 100).toFloat(), 2.0f);
                }
                else
                {
                    g.setColour (pressed ? colour::accent.withAlpha (0.7f) : juce::Colour (0xffd9dce3));
                    g.fillRect (row);
                    // Separator only where two white keys meet (E-F and B-C).
                    if (key % 12 == 4 || key % 12 == 11)
                    {
                        g.setColour (juce::Colour (0xff9aa0aa));
                        g.fillRect (row.withHeight (1));
                    }
                }

                if (key % 12 == 0)
                {
                    g.setColour (pressed ? colour::text : colour::canvas.withAlpha (0.75f));
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (noteName (key), row.withTrimmedRight (6), juce::Justification::centredRight);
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
    class PianoRollView::Grid final : public juce::Component
    {
    public:
        explicit Grid (PianoRollView& o) : owner (o) { setWantsKeyboardFocus (true); }

        void paint (juce::Graphics& g) override
        {
            auto& song = owner.studio.project();
            const auto* pattern = owner.pattern();
            const auto bpb = song.beatsPerBar();

            // Rows
            for (int key = 0; key < 128; ++key)
            {
                const auto y = owner.keyToY (key);
                if (y > getHeight() || y + owner.rowHeight < 0)
                    continue;
                g.setColour (isBlackKey (key) ? colour::blackKeyRow : colour::whiteKeyRow);
                g.fillRect (0, y, getWidth(), owner.rowHeight);
                g.setColour (key % 12 == 0 ? colour::gridBar : colour::gridStep);
                g.fillRect (0, y + owner.rowHeight - 1, getWidth(), 1);
            }

            // Vertical grid
            const auto step = owner.pxPerBeat >= 40.0 ? 0.25 : 1.0;
            const auto first = std::floor (owner.viewStart / step) * step;
            for (double b = first; owner.beatToX (b) < getWidth(); b += step)
            {
                const auto x = static_cast<float> (owner.beatToX (b));
                const bool bar = std::fmod (b, bpb) < 1.0e-6;
                const bool beat = std::fmod (b, 1.0) < 1.0e-6;
                g.setColour (bar ? colour::lineStrong : beat ? colour::gridBar : colour::gridBeat);
                g.fillRect (x, 0.0f, 1.0f, static_cast<float> (getHeight()));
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
            if (endX < static_cast<float> (getWidth()))
            {
                g.setColour (colour::canvas.withAlpha (0.6f));
                g.fillRect (endX, 0.0f, static_cast<float> (getWidth()) - endX, static_cast<float> (getHeight()));
                g.setColour (colour::accent.withAlpha (0.6f));
                g.fillRect (endX, 0.0f, 2.0f, static_cast<float> (getHeight()));
            }

            // Ghost notes from other instruments
            for (const auto& [instId, list] : pattern->notes)
            {
                if (instId == owner.studio.selectedInstrument())
                    continue;
                g.setColour (colour::textFaint.withAlpha (0.28f));
                for (const auto& n : list)
                    g.fillRoundedRectangle (noteBounds (n), 2.0f);
            }

            // Notes
            const auto* inst = song.findInstrument (owner.studio.selectedInstrument());
            const auto c = inst != nullptr ? contentColour (inst->colour) : colour::accent;
            if (const auto* list = owner.notes())
                for (const auto& n : *list)
                {
                    const auto r = noteBounds (n);
                    if (r.getRight() < 0.0f || r.getX() > static_cast<float> (getWidth()))
                        continue;
                    const bool sel = owner.selection.count (n.id) > 0;
                    g.setColour (c.withMultipliedBrightness (0.55f + 0.45f * n.velocity));
                    g.fillRoundedRectangle (r, 2.5f);
                    g.setColour (sel ? colour::text : c.brighter (0.4f).withAlpha (0.8f));
                    g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, sel ? 1.5f : 1.0f);
                    if (r.getWidth() > 28.0f && owner.rowHeight >= 12)
                    {
                        g.setColour (colour::canvas.withAlpha (0.85f));
                        g.setFont (font (type::caption - 1.0f, Weight::semibold));
                        g.drawText (noteName (n.key), r.reduced (4.0f, 0.0f), juce::Justification::centredLeft, false);
                    }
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

            if (e.mods.isPopupMenu())
            {
                mode = Mode::erase;
                eraseAt (e.getPosition());
                return;
            }

            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                mode = Mode::marquee;
                marqueeStart = e.getPosition();
                if (! e.mods.isShiftDown())
                    owner.selection.clear();
                return;
            }

            bool edge = false;
            auto* hit = noteAt (e.getPosition(), &edge);
            if (hit == nullptr)
            {
                // Add a note, then keep dragging it.
                owner.studio.checkpoint();
                checkpointTaken = true;
                const auto start = std::max (0.0, snapDown (owner.xToBeat (e.x), owner.snap, song.beatsPerBar()));
                const auto key = owner.yToKey (e.y);
                const auto id = song.addNote (pattern->id, inst, model::Note { model::invalidId, start, owner.lastLength, key, 0.8f });
                extendPatternToFit (start + owner.lastLength);
                owner.selection = { id };
                hit = findNote (id);
                preview (key);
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
            auto& song = owner.studio.project();
            if (mode == Mode::erase)
            {
                eraseAt (e.getPosition());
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
            const auto snapMode = e.mods.isShiftDown() ? Snap::off : owner.snap;
            const auto bpb = song.beatsPerBar();

            if (mode == Mode::move)
            {
                const auto newStart = std::max (0.0, snapBeat (owner.xToBeat (e.x) - grabOffset, snapMode, bpb));
                const auto deltaBeats = newStart - anchorStart;
                const auto deltaKeys = owner.yToKey (e.y) - anchorKey;
                double furthest = 0.0;
                for (auto& n : *list)
                    if (const auto it = originals.find (n.id); it != originals.end())
                    {
                        n.startBeat = std::max (0.0, it->second.startBeat + deltaBeats);
                        n.key = juce::jlimit (0, 127, it->second.key + deltaKeys);
                        furthest = std::max (furthest, n.startBeat + n.lengthBeats);
                    }
                if (deltaKeys != lastPreviewDelta)
                {
                    lastPreviewDelta = deltaKeys;
                    preview (juce::jlimit (0, 127, anchorKey + deltaKeys));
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

        void mouseUp (const juce::MouseEvent&) override
        {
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
            if (auto* n = noteAt (e.getPosition()))
            {
                owner.studio.checkpoint();
                deleteIds ({ n->id });
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
                owner.zoomBy (w.deltaY > 0 ? 1.15 : 1.0 / 1.15, owner.xToBeat (e.x));
            else if (e.mods.isShiftDown())
                owner.hScroll.setCurrentRangeStart (owner.hScroll.getCurrentRangeStart() - w.deltaY * 4.0);
            else
                owner.vScroll.setCurrentRangeStart (owner.vScroll.getCurrentRangeStart() - w.deltaY * 160.0);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            auto* list = owner.notes();
            if (list == nullptr)
                return false;

            if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            {
                if (owner.selection.empty())
                    return false;
                owner.studio.checkpoint();
                deleteIds (owner.selection);
                return true;
            }
            if (key == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
            {
                owner.selection.clear();
                for (const auto& n : *list)
                    owner.selection.insert (n.id);
                repaint();
                return true;
            }
            if (key == juce::KeyPress ('q'))
            {
                owner.quantize (1.0f, false);
                return true;
            }
            if (key == juce::KeyPress ('d', juce::ModifierKeys::commandModifier, 0) && ! owner.selection.empty())
            {
                duplicateSelection();
                return true;
            }
            const auto up = key.isKeyCode (juce::KeyPress::upKey);
            const auto down = key.isKeyCode (juce::KeyPress::downKey);
            if ((up || down) && ! owner.selection.empty())
            {
                const auto amount = (key.getModifiers().isShiftDown() ? 12 : 1) * (up ? 1 : -1);
                owner.studio.checkpoint();
                for (auto& n : *list)
                    if (owner.selection.count (n.id) > 0)
                        n.key = juce::jlimit (0, 127, n.key + amount);
                owner.studio.changed();
                return true;
            }
            return false;
        }

        double playheadBeat = -1.0;

    private:
        enum class Mode { none, move, resize, erase, marquee };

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

        void extendPatternToFit (double endBeat)
        {
            auto* pattern = owner.pattern();
            if (pattern == nullptr || endBeat <= pattern->lengthBeats())
                return;
            const auto steps = static_cast<int> (std::ceil (endBeat / model::beatsPerStep / 16.0)) * 16;
            pattern->lengthSteps = juce::jlimit (16, 256, steps);
            for (auto& [inst, lane] : pattern->steps)
                lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
        }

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
    };

    // =================================================================================
    class PianoRollView::VelocityLane final : public juce::Component
    {
    public:
        explicit VelocityLane (PianoRollView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas);
            g.setColour (colour::hairline);
            g.fillRect (0, 0, getWidth(), 1);

            const auto* inst = owner.studio.project().findInstrument (owner.studio.selectedInstrument());
            const auto c = inst != nullptr ? contentColour (inst->colour) : colour::accent;
            const auto area = getLocalBounds().reduced (0, 8).toFloat();

            if (const auto* list = owner.notes())
                for (const auto& n : *list)
                {
                    const auto x = static_cast<float> (owner.beatToX (n.startBeat)) + 1.0f;
                    if (x < -4.0f || x > static_cast<float> (getWidth()))
                        continue;
                    const auto y = area.getBottom() - area.getHeight() * n.velocity;
                    const bool sel = owner.selection.count (n.id) > 0;
                    g.setColour (sel ? colour::text : c);
                    g.fillRect (x, y, 2.0f, area.getBottom() - y);
                    g.fillEllipse (x - 3.0f, y - 4.0f, 8.0f, 8.0f);
                }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            owner.studio.checkpoint();
            apply (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override { apply (e); }

    private:
        void apply (const juce::MouseEvent& e)
        {
            auto* list = owner.notes();
            if (list == nullptr)
                return;
            const auto area = getLocalBounds().reduced (0, 8).toFloat();
            const auto value = juce::jlimit (0.02f, 1.0f, (area.getBottom() - static_cast<float> (e.y)) / area.getHeight());
            const auto beat = owner.xToBeat (e.x);
            const auto tolerance = 6.0 / owner.pxPerBeat;
            bool any = false;
            for (auto& n : *list)
            {
                const bool inSelection = owner.selection.empty() || owner.selection.count (n.id) > 0;
                if (inSelection && std::abs (n.startBeat - beat) <= tolerance)
                {
                    n.velocity = value;
                    any = true;
                }
            }
            if (any)
                owner.studio.changed();
        }

        PianoRollView& owner;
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

        quantizeButton.setLabel ("Quantize");
        quantizeButton.setTooltip ("Move notes onto the grid (Q). Works on the selected notes, or all of them");
        quantizeButton.onClick = [this] { showQuantizeMenu(); };
        addAndMakeVisible (quantizeButton);

        instrumentBox.setTooltip ("Instrument whose notes you are editing");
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
        int lo = 127, hi = 0;
        if (const auto* p = pattern())
            for (const auto& [inst, list] : p->notes)
                for (const auto& n : list)
                {
                    lo = std::min (lo, n.key);
                    hi = std::max (hi, n.key);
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

    void PianoRollView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        auto corner = getLocalBounds().withTrimmedTop (headerBarHeight).removeFromBottom (velocityHeight + 10).removeFromLeft (keyboardWidth);
        g.setColour (colour::raised);
        g.fillRect (corner);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText ("VELOCITY", corner.withTrimmedBottom (10), juce::Justification::centred);
    }

    void PianoRollView::quantize (float strength, bool lengths)
    {
        auto* p = pattern();
        if (p == nullptr || notes() == nullptr)
            return;
        const auto gridBeats = snap == Snap::off ? 0.25 : snapBeats (snap, studio.project().beatsPerBar());
        const std::vector<model::Id> only (selection.begin(), selection.end());
        const auto before = studio.project();
        const auto moved = model::quantizeNotes (studio.project(), p->id, shownInstrument, gridBeats, strength, only, lengths);
        if (moved > 0)
            studio.checkpointFrom (before);
        studio.setMessage (moved > 0 ? "Quantized " + juce::String (moved) + (moved == 1 ? " note" : " notes")
                                     : juce::String ("Every note is already on the grid"));
    }

    void PianoRollView::showQuantizeMenu()
    {
        const juce::String scope = selection.empty() ? "all notes" : "selected notes";
        juce::PopupMenu m;
        m.addSectionHeader ("Quantize " + scope + " to " + (snap == Snap::off ? juce::String ("1/16") : snapBox.getText()));
        m.addItem (1, "Starts, fully (Q)");
        m.addItem (2, "Starts, 50% (keeps some feel)");
        m.addItem (3, "Starts and ends, fully");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&quantizeButton), [this] (int r)
        {
            if (r == 1) quantize (1.0f, false);
            else if (r == 2) quantize (0.5f, false);
            else if (r == 3) quantize (1.0f, true);
        });
    }

    void PianoRollView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidth + 28);
        instrumentBox.setBounds (bar.removeFromLeft (170));
        bar.removeFromLeft (space::sm);
        patternLabel.setBounds (bar.removeFromLeft (200));
        snapBox.setBounds (bar.removeFromRight (118));
        bar.removeFromRight (space::sm);
        quantizeButton.setBounds (bar.removeFromRight (104));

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
        updateScrollBars();
        grid->repaint();
        velocity->repaint();
    }

    void PianoRollView::selectionChanged()
    {
        refreshHeader();
        updateScrollBars();
        repaint();
    }

    void PianoRollView::timerCallback()
    {
        double beat = -1.0;
        if (studio.isPlaying())
            if (const auto* p = pattern())
            {
                const auto playhead = studio.playhead();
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
}
