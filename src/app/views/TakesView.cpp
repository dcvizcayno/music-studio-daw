#include "TakesView.h"

#include <ms/model/Takes.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int namesWidth = 150;
        constexpr int rulerHeight = 20;

        juce::String barText (double beat, double beatsPerBar)
        {
            const auto bar = beat / beatsPerBar + 1.0;
            return std::abs (bar - std::round (bar)) < 1.0e-6 ? juce::String (static_cast<int> (std::round (bar)))
                                                                : juce::String (bar, 2);
        }
    }

    TakesView::TakesView (Studio& s) : studio (s)
    {
        fillSnapMenu (snapBox);
        snapBox.setSelectedId (menuFromSnap (snap), juce::dontSendNotification);
        snapBox.onChange = [this] { snap = snapFromMenu (snapBox.getSelectedId()); };
        snapBox.setTooltip ("Swipes snap to this grid");
        addAndMakeVisible (snapBox);

        groupBox.setTooltip ("Recorded ranges on this track that have takes");
        groupBox.onChange = [this]
        {
            const auto* t = track();
            const auto index = groupBox.getSelectedItemIndex();
            if (t != nullptr && index >= 0 && index < static_cast<int> (t->takeGroups.size()))
                groupId = t->takeGroups[static_cast<size_t> (index)].id;
            repaint();
        };
        addAndMakeVisible (groupBox);

        trackLabel.setFont (font (type::label, Weight::medium));
        trackLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (trackLabel);

        flattenButton.setLabel ("Flatten");
        flattenButton.onClick = [this] { showGroupMenu(); };
        addAndMakeVisible (flattenButton);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    void TakesView::timerCallback()
    {
        // Follow the playhead while it moves through the range.
        const auto beat = studio.playhead();
        if (isShowing() && group() != nullptr && std::abs (beat - lastPlayhead) > 1.0e-4)
        {
            lastPlayhead = beat;
            repaint();
        }
    }

    TakesView::~TakesView()
    {
        studio.removeListener (this);
    }

    model::Track* TakesView::track() const
    {
        return studio.project().findTrack (studio.selectedTrack());
    }

    model::TakeGroup* TakesView::group() const
    {
        auto* t = track();
        if (t == nullptr)
            return nullptr;
        for (auto& g : t->takeGroups)
            if (g.id == groupId)
                return &g;
        return nullptr;
    }

    void TakesView::refresh()
    {
        auto* t = track();
        if (t != nullptr && group() == nullptr)
            groupId = t->takeGroups.empty() ? model::invalidId : t->takeGroups.back().id;   // the newest range

        const auto bpb = studio.project().beatsPerBar();
        groupBox.clear (juce::dontSendNotification);
        if (t != nullptr)
            for (size_t i = 0; i < t->takeGroups.size(); ++i)
            {
                const auto& g = t->takeGroups[i];
                groupBox.addItem ("Bars " + barText (g.fromBeat, bpb) + " to " + barText (std::max (g.fromBeat, g.toBeat - bpb), bpb)
                                      + "  (" + juce::String (static_cast<int> (g.takes.size())) + " takes)",
                                  static_cast<int> (i) + 1);
                if (g.id == groupId)
                    groupBox.setSelectedItemIndex (static_cast<int> (i), juce::dontSendNotification);
            }
        groupBox.setVisible (t != nullptr && ! t->takeGroups.empty());
        flattenButton.setEnabled (group() != nullptr);

        trackLabel.setText (t != nullptr ? "in " + juce::String::fromUTF8 (t->name.c_str()) : juce::String ("No track selected"),
                            juce::dontSendNotification);
        emptyText = t == nullptr ? "Select a track to see its takes."
                                 : "No takes on " + juce::String::fromUTF8 (t->name.c_str())
                                       + " yet. Set the loop range, turn on Loop (or Punch) and record: every pass becomes a take here.";
        repaint();
    }

    juce::Rectangle<int> TakesView::namesArea() const
    {
        return getLocalBounds().withTrimmedTop (headerBarHeight + rulerHeight).removeFromLeft (namesWidth);
    }

    juce::Rectangle<int> TakesView::lanesArea() const
    {
        return getLocalBounds().withTrimmedTop (headerBarHeight + rulerHeight).withTrimmedLeft (namesWidth).withTrimmedRight (space::sm);
    }

    double TakesView::xToBeat (float x) const
    {
        const auto* g = group();
        const auto area = lanesArea();
        if (g == nullptr || area.getWidth() <= 0)
            return 0.0;
        const auto t = (x - static_cast<float> (area.getX())) / static_cast<float> (area.getWidth());
        return g->fromBeat + juce::jlimit (0.0, 1.0, static_cast<double> (t)) * (g->toBeat - g->fromBeat);
    }

    float TakesView::beatToX (double beat) const
    {
        const auto* g = group();
        const auto area = lanesArea();
        if (g == nullptr || g->toBeat <= g->fromBeat)
            return static_cast<float> (area.getX());
        return static_cast<float> (area.getX()) + static_cast<float> ((beat - g->fromBeat) / (g->toBeat - g->fromBeat)) * static_cast<float> (area.getWidth());
    }

    int TakesView::laneAt (int y) const
    {
        const auto* g = group();
        const auto area = lanesArea();
        if (g == nullptr || y < area.getY())
            return -2;
        const auto row = (y - area.getY()) / laneHeight;
        if (row == 0)
            return -1;
        return row - 1 < static_cast<int> (g->takes.size()) ? row - 1 : -2;
    }

    juce::Colour TakesView::takeColour (size_t index) const
    {
        return app::takeColour (index);
    }

    void TakesView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        const auto* grp = group();
        if (grp == nullptr)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawFittedText (emptyText, getLocalBounds().withTrimmedTop (headerBarHeight).reduced (space::xl), juce::Justification::centred, 3);
            return;
        }

        auto& song = studio.project();
        const auto bpb = song.beatsPerBar();
        const auto lanes = lanesArea();
        const auto names = namesArea();

        // Ruler: bar numbers and beat ticks across the range.
        const auto ruler = juce::Rectangle<int> (lanes.getX(), headerBarHeight, lanes.getWidth(), rulerHeight);
        g.setFont (font (type::caption));
        for (auto beat = std::ceil (grp->fromBeat); beat < grp->toBeat; beat += 1.0)
        {
            const auto x = beatToX (beat);
            const bool bar = std::fmod (beat, bpb) < 1.0e-6;
            g.setColour (bar ? colour::gridBar : colour::gridBeat);
            g.fillRect (x, static_cast<float> (lanes.getY()), 1.0f, static_cast<float> (lanes.getHeight()));
            if (bar)
            {
                g.setColour (colour::textFaint);
                g.drawText (barText (beat, bpb), juce::Rectangle<float> (x + 3.0f, static_cast<float> (ruler.getY()), 40.0f, static_cast<float> (rulerHeight)),
                            juce::Justification::centredLeft);
            }
        }

        // Lane rows: the comp, then one per take.
        auto rowRect = [&] (int row) { return juce::Rectangle<int> (0, lanes.getY() + row * laneHeight, getWidth(), laneHeight); };
        for (int row = 0; row <= static_cast<int> (grp->takes.size()); ++row)
        {
            const auto r = rowRect (row);
            if (r.getY() > getHeight())
                break;
            g.setColour (row == 0 ? colour::raised : colour::panel);
            g.fillRect (r);
            g.setColour (colour::hairline);
            g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
        }

        auto takeIndexOf = [grp] (model::Id id) -> int
        {
            for (size_t i = 0; i < grp->takes.size(); ++i)
                if (grp->takes[i].id == id)
                    return static_cast<int> (i);
            return -1;
        };

        // Comp lane: which take plays where.
        {
            const auto r = rowRect (0);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::semibold));
            g.drawText ("Comp", names.getX() + space::md, r.getY(), namesWidth - space::md, laneHeight, juce::Justification::centredLeft);
            for (const auto& seg : grp->comp)
            {
                const auto index = takeIndexOf (seg.takeId);
                if (index < 0)
                    continue;
                const auto x0 = beatToX (seg.fromBeat), x1 = beatToX (seg.toBeat);
                const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 6.0f, x1 - x0, static_cast<float> (laneHeight) - 12.0f).reduced (0.5f, 0.0f);
                g.setColour (takeColour (static_cast<size_t> (index)).withAlpha (0.85f));
                g.fillRoundedRectangle (box, 3.0f);
                if (box.getWidth() > 28.0f)
                {
                    g.setColour (colour::onAccent);
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (juce::String (index + 1), box.reduced (6.0f, 0.0f), juce::Justification::centredLeft, false);
                }
            }
        }

        // Take lanes: the take's clips, bright where the comp plays them.
        for (size_t i = 0; i < grp->takes.size(); ++i)
        {
            const auto& take = grp->takes[i];
            const auto r = rowRect (static_cast<int> (i) + 1);
            if (r.getY() > getHeight())
                break;
            const auto c = takeColour (i);

            g.setColour (c);
            g.fillRect (names.getX() + space::sm, r.getY() + 12, 3, laneHeight - 24);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (juce::String::fromUTF8 (take.name.c_str()), names.getX() + space::lg, r.getY(), namesWidth - space::lg - space::sm, laneHeight,
                        juce::Justification::centredLeft, true);

            for (const auto& clip : take.clips)
            {
                const auto x0 = beatToX (clip.startBeat), x1 = beatToX (clip.endBeat());
                const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 4.0f, x1 - x0, static_cast<float> (laneHeight) - 8.0f);
                g.setColour (c.withAlpha (0.14f));
                g.fillRoundedRectangle (box, 3.0f);
                if (clip.kind == model::ClipKind::audio)
                {
                    if (const auto asset = studio.player().loadAudio (clip.audioFile))
                        drawWaveform (g, *asset, clip, song.tempoAt (clip.startBeat), box.reduced (0.0f, 2.0f), c.withAlpha (0.55f));
                }
                else if (const auto* pattern = song.findPattern (clip.patternId))
                {
                    // Notes as short bars, pitch across the lane height.
                    for (const auto& [inst, list] : pattern->notes)
                        for (const auto& n : list)
                        {
                            const auto start = clip.startBeat + n.startBeat - clip.patternOffsetBeats;
                            if (start < clip.startBeat || start >= clip.endBeat())
                                continue;
                            const auto y = box.getBottom() - 3.0f - (static_cast<float> (n.key % 36) / 36.0f) * (box.getHeight() - 6.0f);
                            g.setColour (c.withAlpha (0.7f));
                            g.fillRect (beatToX (start), y, std::max (2.0f, beatToX (start + n.lengthBeats) - beatToX (start)), 2.0f);
                        }
                }
            }

            // Where the comp plays this take: a clear outline over the part in use.
            for (const auto& seg : grp->comp)
                if (seg.takeId == take.id)
                {
                    const auto x0 = beatToX (seg.fromBeat), x1 = beatToX (seg.toBeat);
                    const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 4.0f, x1 - x0, static_cast<float> (laneHeight) - 8.0f);
                    g.setColour (c.withAlpha (0.22f));
                    g.fillRoundedRectangle (box, 3.0f);
                    g.setColour (c);
                    g.drawRoundedRectangle (box.reduced (0.75f), 3.0f, 1.5f);
                }
        }

        // Swipe in progress.
        if (dragging && dragLane >= 0)
        {
            const auto r = rowRect (dragLane + 1);
            const auto x0 = beatToX (std::min (dragFrom, dragTo)), x1 = beatToX (std::max (dragFrom, dragTo));
            g.setColour (colour::accent.withAlpha (0.25f));
            g.fillRect (juce::Rectangle<float> (x0, static_cast<float> (r.getY()), x1 - x0, static_cast<float> (laneHeight)));
            g.setColour (colour::accent);
            g.drawRect (juce::Rectangle<float> (x0, static_cast<float> (r.getY()), x1 - x0, static_cast<float> (laneHeight)), 1.5f);
        }

        // Playhead inside the range.
        const auto beat = studio.playhead();
        if (beat >= grp->fromBeat && beat <= grp->toBeat)
        {
            g.setColour (colour::playhead);
            g.fillRect (beatToX (beat), static_cast<float> (headerBarHeight), 1.5f, static_cast<float> (getHeight() - headerBarHeight));
        }

        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText ("Drag across a take to use it there. Double-click a name to use it everywhere.",
                    lanes.withTop (getHeight() - 20).withHeight (18), juce::Justification::centredRight);
    }

    void TakesView::resized()
    {
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        trackLabel.setBounds (bar.removeFromLeft (160));
        bar.removeFromLeft (space::sm);
        groupBox.setBounds (bar.removeFromLeft (220));
        snapBox.setBounds (bar.removeFromRight (118));
        bar.removeFromRight (space::sm);
        flattenButton.setBounds (bar.removeFromRight (96));
    }

    void TakesView::applyComp (double from, double to, size_t takeIndex)
    {
        auto* grp = group();
        auto* t = track();
        if (grp == nullptr || t == nullptr || takeIndex >= grp->takes.size())
            return;
        const auto takeId = grp->takes[takeIndex].id;
        const auto name = juce::String::fromUTF8 (grp->takes[takeIndex].name.c_str());
        const auto before = studio.project();
        if (model::setComp (studio.project(), t->id, groupId, from, to, takeId))
        {
            studio.checkpointFrom (before);
            const auto bpb = studio.project().beatsPerBar();
            studio.setMessage (name + " plays from bar " + barText (from, bpb) + " to bar " + barText (to, bpb));
        }
    }

    void TakesView::mouseDown (const juce::MouseEvent& e)
    {
        dragging = false;
        dragLane = laneAt (e.y);
        if (dragLane < 0)
            return;
        if (e.x < namesWidth)
        {
            if (e.mods.isPopupMenu())
                showTakeMenu (static_cast<size_t> (dragLane));
            dragLane = -2;
            return;
        }
        if (e.mods.isPopupMenu())
        {
            showTakeMenu (static_cast<size_t> (dragLane));
            dragLane = -2;
            return;
        }
        const auto bpb = studio.project().beatsPerBar();
        const auto beat = xToBeat (static_cast<float> (e.x));
        dragFrom = snap == Snap::off ? beat : snapDown (beat, snap, bpb);
        dragTo = snap == Snap::off ? beat : dragFrom + snapBeats (snap, bpb);
        dragging = true;
        repaint();
    }

    void TakesView::mouseDrag (const juce::MouseEvent& e)
    {
        if (! dragging || dragLane < 0)
            return;
        const auto bpb = studio.project().beatsPerBar();
        const auto beat = xToBeat (static_cast<float> (e.x));
        const auto anchor = xToBeat (static_cast<float> (e.getMouseDownX()));
        const auto step = snapBeats (snap, bpb);
        if (step <= 0.0)
        {
            dragFrom = anchor;
            dragTo = beat;
        }
        else
        {
            // Cover every grid cell between where the drag started and where it is now.
            dragFrom = std::floor (std::min (anchor, beat) / step) * step;
            dragTo = std::ceil (std::max (anchor, beat) / step - 1.0e-9) * step;
            if (dragTo <= dragFrom)
                dragTo = dragFrom + step;
        }
        repaint();
    }

    void TakesView::mouseUp (const juce::MouseEvent&)
    {
        if (dragging && dragLane >= 0)
        {
            const auto from = std::min (dragFrom, dragTo), to = std::max (dragFrom, dragTo);
            const auto lane = static_cast<size_t> (dragLane);
            dragging = false;
            dragLane = -2;
            if (to - from > 1.0e-3)
                applyComp (from, to, lane);   // may rebuild everything
        }
        dragging = false;
        repaint();
    }

    void TakesView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto lane = laneAt (e.y);
        if (lane >= 0 && e.x < namesWidth)
            if (const auto* grp = group())
                applyComp (grp->fromBeat, grp->toBeat, static_cast<size_t> (lane));
    }

    void TakesView::showTakeMenu (size_t takeIndex)
    {
        juce::PopupMenu m;
        m.addItem (1, "Use this take everywhere");
        m.addItem (2, "Delete take");
        m.showMenuAsync (juce::PopupMenu::Options(), [this, takeIndex] (int r)
        {
            auto* grp = group();
            auto* t = track();
            if (grp == nullptr || t == nullptr || takeIndex >= grp->takes.size())
                return;
            if (r == 1)
                applyComp (grp->fromBeat, grp->toBeat, takeIndex);
            else if (r == 2)
            {
                const auto before = studio.project();
                const auto name = juce::String::fromUTF8 (grp->takes[takeIndex].name.c_str());
                if (model::deleteTake (studio.project(), t->id, groupId, grp->takes[takeIndex].id))
                {
                    studio.checkpointFrom (before);
                    studio.setMessage ("Deleted " + name + " (Ctrl+Z brings it back)");
                }
            }
        });
    }

    void TakesView::showGroupMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "Flatten: keep the comp as clips, remove the takes");
        const auto* current = group();
        const auto unused = current != nullptr ? model::unusedTakes (*current).size() : size_t { 0 };
        m.addItem (3, unused == 0 ? juce::String ("Delete unused takes (every take plays somewhere)")
                                  : "Delete unused takes (" + juce::String (unused) + ")", unused > 0);
        m.addItem (2, "Delete all takes here");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&flattenButton), [this] (int r)
        {
            auto* grp = group();
            auto* t = track();
            if (grp == nullptr || t == nullptr)
                return;
            const auto before = studio.project();
            bool done = false;
            if (r == 1)
                done = model::flattenTakes (studio.project(), t->id, groupId);
            else if (r == 3)
                done = model::deleteUnusedTakes (studio.project(), t->id, groupId) > 0;
            else if (r == 2)
            {
                std::vector<model::Id> ids;
                for (const auto& take : grp->takes)
                    ids.push_back (take.id);
                const auto gid = groupId;
                for (const auto id : ids)
                    done = model::deleteTake (studio.project(), t->id, gid, id) || done;
            }
            if (done)
            {
                studio.checkpointFrom (before);
                studio.setMessage (r == 1 ? "Flattened the takes into clips"
                                   : r == 3 ? "Deleted the unused takes (Ctrl+Z brings them back)"
                                            : "Deleted the takes (Ctrl+Z brings them back)");
            }
        });
    }
}
