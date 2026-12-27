#include "ArrangementView.h"
#include "MidiMergeDialog.h"
#include "EffectEditor.h"
#include <ms/dsp/Effects.h>

#include <ms/engine/ParamRanges.h>
#include "../ui/InstrumentIcons.h"
#include "FloatingStrip.h"
#include "GroupDialog.h"

#include <ms/model/TrackGroups.h>
#include <ms/model/Arrangements.h>

#include <ms/model/Routing.h>
#include "AutomationUi.h"
#include "AutomationClipEditor.h"
#include <ms/model/AutomationClips.h>
#include "InstrumentPicker.h"
#include "VideoViews.h"
#include "ChordEditing.h"
#include "ChordLane.h"
#include "LyricsLane.h"
#include <map>

namespace ms::app
{
    namespace
    {
        /** The six automation modes (ADR-0091) as menu items `firstId`..`firstId + 5`, in the
            order of model::AutomationMode, plus "Reset trim" as 20 when there is one. */
        void addModeItems (juce::PopupMenu& m, const model::Project& song, const model::AutomationLane& l, int firstId)
        {
            const auto range = engine::builtInRange (song, l);   // built-in effect settings trim too (ADR-0099)
            using M = model::AutomationMode;
            m.addItem (firstId + static_cast<int> (M::off), "Off: ignore the lane", true, l.mode == M::off);
            m.addItem (firstId + static_cast<int> (M::read), "Read: play the curve", true, l.mode == M::read);
            m.addItem (firstId + static_cast<int> (M::touch), "Touch: write while you hold the control", true, l.mode == M::touch);
            m.addItem (firstId + static_cast<int> (M::latch), "Latch: write from the first touch until stop", true, l.mode == M::latch);
            m.addItem (firstId + static_cast<int> (M::write), "Write: write one pass, then Touch", true, l.mode == M::write);
            m.addItem (firstId + static_cast<int> (M::trim), "Trim: move the whole curve, points kept", model::canTrim (l, range ? &*range : nullptr), l.mode == M::trim);
            if (l.trim != 0.0f && firstId == 1)
                m.addItem (20, "Reset trim");
        }
    }

    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int songMapHeight = 24;      // interactive Song Map strip above the ruler (BL-4, ADR-0184)
        constexpr int loopStripHeight = 10;
        constexpr int tempoStripHeight = 16;   // tempo map strip under the bar numbers (ADR-0033)
        constexpr int rulerTotalHeight = size::rulerHeight + tempoStripHeight;
        constexpr int clipTitleHeight = 16;
        constexpr int resizeHandle = 6;

        void drawPatternPreview (juce::Graphics& g, const model::Project& song, const model::Pattern& pattern,
                                 juce::Rectangle<float> area, double clipLength, double patternOffset, juce::Colour c)
        {
            const auto patternLength = pattern.lengthBeats();
            if (patternLength <= 0.0 || area.getWidth() < 4.0f)
                return;

            const auto pxPerBeat = area.getWidth() / static_cast<float> (clipLength);

            // Range of keys used, so the preview fills the clip height.
            int lo = 127, hi = 0;
            int laneCount = 0;
            for (const auto& [inst, notes] : pattern.notes)
                for (const auto& n : notes)
                {
                    lo = std::min (lo, n.key);
                    hi = std::max (hi, n.key);
                }
            for (const auto& [inst, lane] : pattern.steps)
                if (std::any_of (lane.begin(), lane.end(), [] (auto v) { return v > 0; }))
                    ++laneCount;

            const bool hasNotes = hi >= lo;
            const auto stepRows = std::max (1, laneCount);
            auto noteArea = area;
            auto stepArea = area;
            if (hasNotes && laneCount > 0)
            {
                noteArea = area.withTrimmedBottom (area.getHeight() * 0.45f);
                stepArea = area.withTrimmedTop (area.getHeight() * 0.6f);
            }

            // A split clip starts `offset` beats into its pattern.
            const auto offset = std::fmod (std::max (0.0, patternOffset), patternLength);
            for (double rep = -offset; rep < clipLength - 1.0e-9; rep += patternLength)
            {
                const auto repX = area.getX() + static_cast<float> (rep) * pxPerBeat;
                if (rep > 0.0)
                {
                    g.setColour (c.withAlpha (0.25f));
                    g.fillRect (repX, area.getY(), 1.0f, area.getHeight());
                }

                if (hasNotes)
                {
                    const auto range = std::max (6, hi - lo + 1);
                    const auto rowH = noteArea.getHeight() / static_cast<float> (range);
                    g.setColour (c.brighter (0.4f).withAlpha (0.9f));
                    for (const auto& [inst, notes] : pattern.notes)
                        for (const auto& n : notes)
                        {
                            if (rep + n.startBeat >= clipLength || rep + n.startBeat < 0.0)
                                continue;
                            const auto x = repX + static_cast<float> (n.startBeat) * pxPerBeat;
                            const auto w = std::max (1.5f, static_cast<float> (std::min (n.lengthBeats, clipLength - rep - n.startBeat)) * pxPerBeat - 1.0f);
                            const auto y = noteArea.getBottom() - (static_cast<float> (n.key - lo) + 1.0f) * rowH
                                         - (static_cast<float> (range - (hi - lo + 1)) * rowH * 0.5f);
                            g.fillRoundedRectangle (x, y, w, std::max (1.5f, rowH - 0.5f), 1.0f);
                        }
                }

                if (laneCount > 0)
                {
                    const auto rowH = std::min (6.0f, stepArea.getHeight() / static_cast<float> (stepRows));
                    int row = 0;
                    g.setColour (c.brighter (0.5f).withAlpha (0.85f));
                    for (const auto& [inst, lane] : pattern.steps)
                    {
                        if (! std::any_of (lane.begin(), lane.end(), [] (auto v) { return v > 0; }))
                            continue;
                        const auto y = stepArea.getY() + (stepArea.getHeight() - rowH * static_cast<float> (stepRows)) * 0.5f
                                     + static_cast<float> (row) * rowH;
                        for (size_t s = 0; s < lane.size(); ++s)
                        {
                            if (lane[s] == 0)
                                continue;
                            const auto beat = static_cast<double> (s) * model::beatsPerStep;
                            if (rep + beat >= clipLength)
                                break;
                            if (rep + beat < 0.0)
                                continue;
                            const auto x = repX + static_cast<float> (beat) * pxPerBeat;
                            g.fillRect (x, y + 0.5f, std::max (1.5f, pxPerBeat * 0.25f - 1.0f), std::max (1.0f, rowH - 1.5f));
                        }
                        ++row;
                    }
                }
            }
            (void) song;
        }
    }

    // =================================================================================
    // Interactive Song Map strip (BL-4, ADR-0184): section chips aligned with the
    // arrangement timeline above the ruler. Click to jump, drag horizontally to reorder
    // sections atomically, right-click to duplicate, move, or loop.
    class ArrangementView::SongMapStrip final : public juce::Component, public juce::TooltipClient, public tooltip::Titled
    {
    public:
        juce::String getTooltipTitle() override { return "Song Map"; }
        explicit SongMapStrip (ArrangementView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            const auto& song = owner.studio.project();
            const auto sections = model::arrangements::songSections (song);
            g.fillAll (colour::panel);

            const auto w = static_cast<float> (getWidth());
            const auto h = static_cast<float> (getHeight());
            const auto playhead = owner.studio.playhead();
            const auto bpb = std::max (1.0e-6, song.beatsPerBar());

            g.setFont (font (type::caption, Weight::semibold));
            for (const auto& s : sections)
            {
                const auto x0 = static_cast<float> (owner.beatToX (s.startBeat));
                const auto x1 = static_cast<float> (owner.beatToX (s.endBeat));
                if (x1 < 0.0f || x0 > w)
                    continue;

                const auto chipX = x0 + 1.0f;
                const auto chipW = std::max (8.0f, x1 - x0 - 2.0f);
                const juce::Rectangle<float> chip (chipX, 3.0f, chipW, h - 6.0f);

                const auto baseCol = ui::bandColour (s.index % 7);
                const bool isDragged = (draggedIndex == s.index && dragMoved);
                const bool isHovered = (hoveredIndex == s.index);
                const bool isActive = (playhead >= s.startBeat - 1.0e-6 && playhead < s.endBeat - 1.0e-6);

                g.setColour (baseCol.withAlpha (isDragged ? 0.52f : (isHovered ? 0.36f : (isActive ? 0.30f : 0.22f))));
                g.fillRoundedRectangle (chip, 4.0f);

                // Crisp left accent bar and subtle outline
                g.setColour (baseCol.withAlpha (isActive || isHovered || isDragged ? 0.95f : 0.65f));
                g.fillRoundedRectangle (chip.withWidth (std::min (3.0f, chipW)), 1.5f);
                g.drawRoundedRectangle (chip.reduced (0.5f), 4.0f, isActive ? 1.25f : 1.0f);

                // Keep label readable even when the left edge is scrolled past x = 0.
                const auto visibleLeft = std::max (chip.getX() + 6.0f, 6.0f);
                const auto visibleRight = std::min (chip.getRight() - 4.0f, w - 4.0f);
                if (visibleRight - visibleLeft > 14.0f)
                {
                    const auto labelRect = juce::Rectangle<float> (visibleLeft, chip.getY(), visibleRight - visibleLeft, chip.getHeight());
                    const auto bars = s.lengthBeats() / bpb;
                    const auto barSuffix = (std::abs (bars - std::round (bars)) < 0.01)
                                               ? ("  " + juce::String (static_cast<int> (std::round (bars))) + "b")
                                               : juce::String();
                    auto title = juce::String::fromUTF8 (s.name.c_str());
                    if (barSuffix.isNotEmpty() && labelRect.getWidth() >= 76.0f)
                        title += barSuffix;

                    g.setColour (colour::text);
                    g.drawText (title, labelRect, juce::Justification::centredLeft, true);
                }
            }

            // Playhead tick through the song map
            const auto px = static_cast<float> (owner.beatToX (playhead));
            if (px >= -2.0f && px <= w + 2.0f)
            {
                g.setColour (colour::playhead);
                g.fillRect (px - 0.5f, 0.0f, 1.5f, h);
            }

            // Drop boundary indicator while dragging a section chip
            if (draggedIndex >= 0 && dragMoved && hasDropTarget)
            {
                const auto dx = static_cast<float> (owner.beatToX (dropTargetBeat));
                g.setColour (colour::accent);
                g.fillRect (dx - 1.5f, 1.0f, 3.0f, h - 2.0f);
                juce::Path cap;
                cap.addTriangle (dx - 4.5f, 1.0f, dx + 4.5f, 1.0f, dx, 6.0f);
                g.fillPath (cap);
            }

            g.setColour (colour::hairline);
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto idx = sectionIndexAt (e.x);
            if (idx != hoveredIndex)
            {
                hoveredIndex = idx;
                setMouseCursor (idx >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoveredIndex >= 0)
            {
                hoveredIndex = -1;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto sections = model::arrangements::songSections (owner.studio.project());
            const auto idx = sectionIndexAt (e.x, sections);
            draggedIndex = -1;
            dragMoved = false;
            hasDropTarget = false;
            if (idx < 0 || idx >= static_cast<int> (sections.size()))
                return;

            if (e.mods.isPopupMenu())
            {
                showSectionMenu (idx, sections);
                return;
            }

            draggedIndex = idx;
            draggedSection = sections[static_cast<size_t> (idx)];
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (draggedIndex < 0)
                return;
            if (! dragMoved && std::abs (e.getDistanceFromDragStartX()) < 5)
                return;

            dragMoved = true;
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            const auto sections = model::arrangements::songSections (owner.studio.project());
            const auto beat = owner.xToBeat (e.x);

            // Candidate boundaries: every section's startBeat plus the final section's endBeat.
            std::vector<double> boundaries;
            boundaries.reserve (sections.size() + 1);
            for (const auto& s : sections)
                boundaries.push_back (s.startBeat);
            if (! sections.empty())
                boundaries.push_back (sections.back().endBeat);

            double bestBeat = 0.0;
            double bestDist = 1.0e30;
            bool found = false;
            for (const auto b : boundaries)
            {
                if (b >= draggedSection.startBeat - 1.0e-6 && b <= draggedSection.endBeat + 1.0e-6)
                    continue;
                const auto d = std::abs (b - beat);
                if (d < bestDist)
                {
                    bestDist = d;
                    bestBeat = b;
                    found = true;
                }
            }
            hasDropTarget = found;
            dropTargetBeat = bestBeat;
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (draggedIndex < 0)
                return;
            const bool didDrag = dragMoved;
            const bool validDrop = hasDropTarget;
            const auto section = draggedSection;
            const auto target = dropTargetBeat;

            draggedIndex = -1;
            dragMoved = false;
            hasDropTarget = false;
            setMouseCursor (hoveredIndex >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);

            if (! didDrag)
            {
                owner.studio.setPlayhead (section.startBeat);
            }
            else if (validDrop)
            {
                owner.studio.moveSongSection (section.startBeat, section.endBeat, target);
            }
            repaint();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            owner.zoomBy (w.deltaY > 0 ? 1.15 : 1.0 / 1.15, owner.xToBeat (e.x));
        }

        juce::String getTooltip() override
        {
            return "Click a section to jump the playhead, drag horizontally to reorder sections, "
                   "or right-click to duplicate, move left/right, or loop.";
        }

    private:
        int sectionIndexAt (int x, const std::vector<model::arrangements::SongSection>& sections) const
        {
            const auto beat = owner.xToBeat (x);
            for (const auto& s : sections)
                if (beat >= s.startBeat - 1.0e-6 && beat < s.endBeat - 1.0e-6)
                    return s.index;
            return -1;
        }

        int sectionIndexAt (int x) const
        {
            return sectionIndexAt (x, model::arrangements::songSections (owner.studio.project()));
        }

        void showSectionMenu (int index, const std::vector<model::arrangements::SongSection>& sections)
        {
            if (index < 0 || index >= static_cast<int> (sections.size()))
                return;
            const auto s = sections[static_cast<size_t> (index)];
            const auto songEnd = sections.back().endBeat;
            const bool canMoveLeft = index > 0;
            const bool canMoveRight = index + 1 < static_cast<int> (sections.size());
            const auto leftTarget = canMoveLeft ? sections[static_cast<size_t> (index - 1)].startBeat : 0.0;
            const auto rightTarget = canMoveRight ? sections[static_cast<size_t> (index + 1)].endBeat : songEnd;

            juce::PopupMenu menu;
            menu.addItem (1, "Duplicate section after");
            menu.addItem (2, "Duplicate section at end");
            menu.addSeparator();
            menu.addItem (3, "Move section left", canMoveLeft);
            menu.addItem (4, "Move section right", canMoveRight);
            menu.addSeparator();
            menu.addItem (5, "Loop section");

            menu.showMenuAsync (juce::PopupMenu::Options(),
                                [this, s, songEnd, leftTarget, rightTarget, canMoveLeft, canMoveRight] (int choice)
                                {
                                    if (choice == 1)
                                        owner.studio.duplicateSongSection (s.startBeat, s.endBeat, s.endBeat);
                                    else if (choice == 2)
                                        owner.studio.duplicateSongSection (s.startBeat, s.endBeat, songEnd);
                                    else if (choice == 3 && canMoveLeft)
                                        owner.studio.moveSongSection (s.startBeat, s.endBeat, leftTarget);
                                    else if (choice == 4 && canMoveRight)
                                        owner.studio.moveSongSection (s.startBeat, s.endBeat, rightTarget);
                                    else if (choice == 5)
                                    {
                                        owner.studio.checkpoint();
                                        auto& proj = owner.studio.project();
                                        proj.loopStartBeat = s.startBeat;
                                        proj.loopEndBeat = s.endBeat;
                                        proj.loopEnabled = true;
                                        owner.studio.changed();
                                    }
                                });
        }

        ArrangementView& owner;
        int hoveredIndex = -1;
        int draggedIndex = -1;
        bool dragMoved = false;
        bool hasDropTarget = false;
        double dropTargetBeat = 0.0;
        model::arrangements::SongSection draggedSection {};
    };

    // =================================================================================
    class ArrangementView::Ruler final : public juce::Component, public juce::TooltipClient, public tooltip::Titled
    {
    public:
        juce::String getTooltipTitle() override { return "Timeline"; }
        explicit Ruler (ArrangementView& o) : owner (o) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

        void paint (juce::Graphics& g) override
        {
            auto& song = owner.studio.project();
            const auto bpb = song.beatsPerBar();
            g.fillAll (colour::raised);

            // Loop strip
            const auto loopStrip = getLocalBounds().removeFromTop (loopStripHeight).toFloat();
            if (song.loopEndBeat > song.loopStartBeat)
            {
                const auto x0 = static_cast<float> (owner.beatToX (song.loopStartBeat));
                const auto x1 = static_cast<float> (owner.beatToX (song.loopEndBeat));
                const bool punchOn = owner.studio.punchEnabled();
                const auto c = punchOn ? colour::record : song.loopEnabled ? colour::accent : colour::textFaint;
                g.setColour (c.withAlpha (song.loopEnabled || punchOn ? 0.55f : 0.3f));
                g.fillRoundedRectangle (juce::Rectangle<float> (x0, loopStrip.getY() + 2.0f, x1 - x0, loopStrip.getHeight() - 3.0f), 2.0f);
                g.setColour (c);
                g.fillRect (x0, 2.0f, 2.0f, static_cast<float> (getHeight() - 2));
                g.fillRect (x1 - 2.0f, 2.0f, 2.0f, static_cast<float> (getHeight() - 2));
            }

            // Bars and beats
            const auto first = std::max (0, static_cast<int> (std::floor (owner.viewStart)));
            const auto last = static_cast<int> (std::ceil (owner.xToBeat (getWidth())));
            const auto barLabelEvery = owner.pxPerBeat * bpb < 36.0 ? (owner.pxPerBeat * bpb < 18.0 ? 4 : 2) : 1;

            for (int beat = first; beat <= last; ++beat)
            {
                const auto x = static_cast<float> (owner.beatToX (beat));
                const bool isBar = std::fmod (static_cast<double> (beat), bpb) < 1.0e-6;
                if (isBar)
                {
                    const auto bar = static_cast<int> (beat / bpb);
                    g.setColour (colour::lineStrong);
                    g.fillRect (x, static_cast<float> (loopStripHeight), 1.0f, static_cast<float> (getHeight() - loopStripHeight));
                    if (bar % barLabelEvery == 0)
                    {
                        g.setColour (colour::textDim);
                        g.setFont (monoFont (type::caption));
                        g.drawText (juce::String (bar + 1), juce::Rectangle<float> (x + 4.0f, static_cast<float> (loopStripHeight), 40.0f,
                                                                                    static_cast<float> (tempoStripTop() - loopStripHeight)),
                                    juce::Justification::centredLeft);
                    }
                }
                else if (owner.pxPerBeat > 10.0)
                {
                    g.setColour (colour::line);
                    g.fillRect (x, static_cast<float> (tempoStripTop() - 6), 1.0f, 6.0f);
                }
            }

            // Song markers: a flag with the name, over the bar numbers
            g.setFont (font (type::caption, Weight::medium));
            for (const auto& m : song.markers)
            {
                const auto r = markerBounds (m, g.getCurrentFont());
                if (r.getRight() < 0.0f || r.getX() > static_cast<float> (getWidth()))
                    continue;
                g.setColour (colour::control);
                g.fillRoundedRectangle (r, 3.0f);
                // The flag pole sits on the marker's beat; the label starts past the bar number.
                const auto x = static_cast<float> (owner.beatToX (m.beat));
                g.setColour (m.id == draggedMarker ? colour::playhead : colour::accent);
                g.fillRect (x, r.getY(), 2.0f, static_cast<float> (getHeight()) - r.getY());
                g.setColour (colour::text);
                g.drawText (juce::String::fromUTF8 (m.name.c_str()), r.withTrimmedLeft (6.0f).withTrimmedRight (4.0f),
                            juce::Justification::centredLeft, true);
            }

            // Playhead marker
            const auto px = static_cast<float> (owner.beatToX (owner.studio.playhead()));
            juce::Path tri;
            tri.addTriangle (px - 5.0f, static_cast<float> (loopStripHeight), px + 5.0f, static_cast<float> (loopStripHeight), px,
                             static_cast<float> (loopStripHeight) + 7.0f);
            g.setColour (colour::playhead);
            g.fillPath (tri);
            g.fillRect (px - 0.5f, static_cast<float> (loopStripHeight), 1.0f, static_cast<float> (getHeight() - loopStripHeight));

            paintTempoStrip (g, song);

            g.setColour (colour::hairline);
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto& song = owner.studio.project();
            const auto beat = owner.xToBeat (e.x);
            draggedMarker = model::invalidId;
            markerMoved = false;
            draggedTempo = -1;

            if (e.y >= tempoStripTop())
            {
                tempoMouseDown (e);
                return;
            }

            if (e.y >= loopStripHeight && ! e.mods.isShiftDown())
            {
                if (const auto* m = markerAt (e.position))
                {
                    if (e.mods.isPopupMenu())
                        showMarkerMenu (m->id);
                    else
                    {
                        draggedMarker = m->id;
                        markerGrab = beat - m->beat;
                        repaint();
                    }
                    return;
                }
                if (e.mods.isPopupMenu())
                {
                    showRulerMenu (beat);
                    return;
                }
            }

            draggingLoop = e.y < loopStripHeight || e.mods.isShiftDown();
            if (draggingLoop)
            {
                owner.studio.checkpoint();
                loopAnchor = snapBeat (beat, owner.snap == Snap::off ? Snap::beat : owner.snap, song.beatsPerBar());
                song.loopStartBeat = loopAnchor;
                song.loopEndBeat = loopAnchor + song.beatsPerBar();
                song.loopEnabled = true;
                owner.studio.changed();
            }
            else
            {
                scrub (e);
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            auto& song = owner.studio.project();
            if (draggedTempo >= 0)
            {
                tempoMouseDrag (e);
                return;
            }
            if (draggedMarker != model::invalidId)
            {
                if (! markerMoved && e.getDistanceFromDragStart() < 3)
                    return;
                if (song.findMarker (draggedMarker) != nullptr)
                {
                    auto beat = std::max (0.0, owner.xToBeat (e.x) - markerGrab);
                    if (! e.mods.isAltDown() && owner.snap != Snap::off)
                        beat = snapBeat (beat, owner.snap, song.beatsPerBar());
                    if (! markerMoved)
                    {
                        owner.studio.checkpoint();
                        markerMoved = true;
                    }
                    song.moveMarker (draggedMarker, beat);
                    owner.studio.changed();
                }
                return;
            }
            if (e.mods.isPopupMenu())
                return;
            if (draggingLoop)
            {
                const auto beat = snapBeat (owner.xToBeat (e.x), owner.snap == Snap::off ? Snap::beat : owner.snap, song.beatsPerBar());
                if (std::abs (beat - loopAnchor) < 1.0e-6)
                    return;
                song.loopStartBeat = std::max (0.0, std::min (loopAnchor, beat));
                song.loopEndBeat = std::max (loopAnchor, beat);
                owner.studio.changed();
            }
            else
            {
                scrub (e);
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            draggedTempo = -1;
            if (draggedMarker != model::invalidId)
            {
                // A click without a drag jumps to the marker.
                if (! markerMoved)
                    if (const auto* m = owner.studio.project().findMarker (draggedMarker))
                        owner.studio.setPlayhead (m->beat);
                draggedMarker = model::invalidId;
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.y >= tempoStripTop())
            {
                if (const auto index = tempoAt (e.position); index >= 0)
                    editTempo (index);
                else
                    addTempoAt (owner.xToBeat (e.x));
                return;
            }
            if (e.y < loopStripHeight)
            {
                owner.studio.toggleLoop();
                return;
            }
            if (const auto* m = markerAt (e.position))
                renameMarker (m->id);
            else
                owner.studio.addMarker (snapBeat (owner.xToBeat (e.x), Snap::bar, owner.studio.project().beatsPerBar()));
        }

        juce::String getTooltip() override
        {
            return "Click to move the playhead. Drag the top strip (or Shift-drag) to set the loop. "
                   "Double-click to add a marker; drag a marker to move it, right-click it to rename or delete. "
                   "Bottom strip: the tempo map. Double-click it to add a tempo change, drag one to move it, right-click to edit or remove.";
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            owner.zoomBy (w.deltaY > 0 ? 1.15 : 1.0 / 1.15, owner.xToBeat (e.x));
        }

    private:
        // ---- tempo strip (ADR-0033)
        int tempoStripTop() const noexcept { return getHeight() - tempoStripHeight; }

        juce::Rectangle<float> tempoBounds (const model::TempoPoint& pt) const
        {
            const auto x = static_cast<float> (owner.beatToX (pt.beat));
            const auto w = juce::GlyphArrangement::getStringWidth (monoFont (type::caption), tempoText (pt.bpm)) + 10.0f;
            return { x, static_cast<float> (tempoStripTop()) + 1.0f, w, static_cast<float> (tempoStripHeight) - 3.0f };
        }

        static juce::String tempoText (double bpm)
        {
            return juce::String (bpm, std::abs (bpm - std::round (bpm)) < 0.005 ? 0 : 2);
        }

        void paintTempoStrip (juce::Graphics& g, const model::Project& song)
        {
            const auto top = static_cast<float> (tempoStripTop());
            g.setColour (colour::panel);
            g.fillRect (0.0f, top, static_cast<float> (getWidth()), static_cast<float> (tempoStripHeight));
            g.setColour (colour::hairline);
            g.fillRect (0.0f, top, static_cast<float> (getWidth()), 1.0f);
            g.setFont (monoFont (type::caption));

            // The song's own tempo, from the start.
            if (const auto x0 = static_cast<float> (owner.beatToX (0.0)); x0 > -60.0f)
            {
                g.setColour (colour::textFaint);
                g.drawText (tempoText (song.bpm), juce::Rectangle<float> (x0 + 5.0f, top, 60.0f, static_cast<float> (tempoStripHeight)),
                            juce::Justification::centredLeft, false);
            }
            for (size_t i = 0; i < song.tempoPoints.size(); ++i)
            {
                const auto r = tempoBounds (song.tempoPoints[i]);
                if (r.getRight() < 0.0f || r.getX() > static_cast<float> (getWidth()))
                    continue;
                const bool active = static_cast<int> (i) == draggedTempo;
                g.setColour (active ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (colour::warning);
                g.fillRect (r.getX(), top, 2.0f, static_cast<float> (tempoStripHeight));
                g.setColour (colour::text);
                g.drawText (tempoText (song.tempoPoints[i].bpm), r.withTrimmedLeft (5.0f), juce::Justification::centredLeft, false);
            }
        }

        int tempoAt (juce::Point<float> p) const
        {
            const auto& points = owner.studio.project().tempoPoints;
            for (int i = static_cast<int> (points.size()) - 1; i >= 0; --i)
                if (tempoBounds (points[static_cast<size_t> (i)]).expanded (3.0f, 2.0f).contains (p))
                    return i;
            return -1;
        }

        double snapTempoBeat (double beat, bool free) const
        {
            auto& song = owner.studio.project();
            beat = std::max (0.0, beat);
            return free || owner.snap == Snap::off ? beat : snapBeat (beat, owner.snap, song.beatsPerBar());
        }

        void tempoMouseDown (const juce::MouseEvent& e)
        {
            const auto index = tempoAt (e.position);
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu menu;
                const auto beat = snapTempoBeat (owner.xToBeat (e.x), false);
                if (index >= 0)
                {
                    menu.addItem (1, "Change tempo...");
                    menu.addItem (2, "Remove tempo change");
                }
                else
                {
                    menu.addItem (3, "Add tempo change here...", beat > 0.0);
                }
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, index, beat] (int r)
                {
                    if (r == 1) editTempo (index);
                    if (r == 2) removeTempo (index);
                    if (r == 3) addTempoAt (beat);
                });
                return;
            }
            if (index >= 0)
            {
                draggedTempo = index;
                tempoMoved = false;
                tempoGrab = owner.xToBeat (e.x) - owner.studio.project().tempoPoints[static_cast<size_t> (index)].beat;
                repaint();
            }
        }

        void tempoMouseDrag (const juce::MouseEvent& e)
        {
            auto& song = owner.studio.project();
            if (draggedTempo < 0 || draggedTempo >= static_cast<int> (song.tempoPoints.size()))
                return;
            if (! tempoMoved && e.getDistanceFromDragStart() < 3)
                return;
            const auto beat = snapTempoBeat (owner.xToBeat (e.x) - tempoGrab, e.mods.isAltDown());
            if (beat <= 0.0)
                return;
            if (! tempoMoved)
            {
                owner.studio.checkpoint();
                tempoMoved = true;
            }
            auto& pt = song.tempoPoints[static_cast<size_t> (draggedTempo)];
            pt.beat = beat;
            const auto moved = pt;
            song.sortTempoPoints();
            for (size_t i = 0; i < song.tempoPoints.size(); ++i)   // follow it through the sort
                if (song.tempoPoints[i].beat == moved.beat && song.tempoPoints[i].bpm == moved.bpm)
                    draggedTempo = static_cast<int> (i);
            owner.studio.changed();
        }

        void askTempo (const juce::String& title, double initial, std::function<void (double)> then)
        {
            auto* box = new juce::AlertWindow (title, "Beats per minute, 20 to 999", juce::MessageBoxIconType::NoIcon, this);
            box->addTextEditor ("bpm", tempoText (initial));
            box->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<Ruler> safe (this);
            box->enterModalState (true, juce::ModalCallbackFunction::create ([safe, box, then] (int r)
            {
                if (r != 1 || safe == nullptr)
                    return;
                const auto value = box->getTextEditorContents ("bpm").trim().getDoubleValue();
                if (value >= 20.0 && value <= 999.0)
                    then (value);
                else
                    safe->owner.studio.setMessage ("Tempo must be between 20 and 999 BPM");
            }), true);
        }

        void addTempoAt (double beat)
        {
            beat = snapTempoBeat (beat, false);
            if (beat <= 0.0)
            {
                owner.studio.setMessage ("The tempo at the start is the song tempo: change it in the transport bar");
                return;
            }
            const auto current = owner.studio.project().tempoAt (beat);
            const auto perBar = owner.studio.project().beatsPerBar();
            const auto bar = static_cast<int> (std::floor (beat / perBar));
            const auto beatInBar = beat - bar * perBar;
            askTempo ("Tempo change at " + juce::String (bar + 1) + "." + juce::String (beatInBar + 1.0, std::abs (beatInBar - std::round (beatInBar)) < 1.0e-6 ? 0 : 2), current, [this, beat] (double bpm)
            {
                auto& song = owner.studio.project();
                const auto before = song;
                if (song.setTempoPoint (beat, bpm, true))
                {
                    owner.studio.checkpointFrom (before);
                    owner.studio.changed();
                }
                else
                    owner.studio.setMessage ("This song already has the most tempo changes it can hold");
            });
        }

        void editTempo (int index)
        {
            const auto& points = owner.studio.project().tempoPoints;
            if (index < 0 || index >= static_cast<int> (points.size()))
                return;
            const auto pt = points[static_cast<size_t> (index)];
            askTempo ("Change tempo", pt.bpm, [this, pt] (double bpm)
            {
                auto& song = owner.studio.project();
                const auto before = song;
                if (song.setTempoPoint (pt.beat, bpm, true))
                {
                    owner.studio.checkpointFrom (before);
                    owner.studio.changed();
                }
            });
        }

        void removeTempo (int index)
        {
            auto& song = owner.studio.project();
            if (index < 0 || index >= static_cast<int> (song.tempoPoints.size()))
                return;
            owner.studio.checkpoint();
            song.removeTempoPoint (static_cast<size_t> (index), true);
            owner.studio.changed();
        }

        juce::Rectangle<float> markerBounds (const model::Marker& m, const juce::Font& f) const
        {
            const auto x = static_cast<float> (owner.beatToX (m.beat)) + markerLabelOffset;
            const auto width = std::clamp (juce::GlyphArrangement::getStringWidth (f, juce::String::fromUTF8 (m.name.c_str())) + 12.0f,
                                           16.0f, 140.0f);
            return { x, static_cast<float> (loopStripHeight) + 2.0f, width, static_cast<float> (tempoStripTop() - loopStripHeight) - 5.0f };
        }

        const model::Marker* markerAt (juce::Point<float> p) const
        {
            const auto f = font (type::caption, Weight::medium);
            const auto& markers = owner.studio.project().markers;
            for (auto it = markers.rbegin(); it != markers.rend(); ++it)   // the later one is drawn on top
                if (markerBounds (*it, f).withLeft (static_cast<float> (owner.beatToX (it->beat)) - 2.0f).contains (p))
                    return &*it;
            return nullptr;
        }

        void showRulerMenu (double beat)
        {
            const auto at = snapBeat (beat, owner.snap == Snap::off ? Snap::beat : owner.snap, owner.studio.project().beatsPerBar());
            juce::PopupMenu menu;
            menu.addItem (1, "Add marker here");
            menu.addItem (2, "Add marker at the playhead (Ctrl+M)");
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, at] (int r)
            {
                if (r == 1) owner.studio.addMarker (at);
                if (r == 2) owner.studio.addMarker (owner.studio.playhead());
            });
        }

        void showMarkerMenu (model::Id id)
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Go to marker");
            menu.addItem (2, "Rename...");
            menu.addItem (3, "Loop from here to the next marker");
            menu.addSeparator();
            menu.addItem (4, "Delete marker");
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, id] (int r)
            {
                auto& song = owner.studio.project();
                const auto* m = song.findMarker (id);
                if (m == nullptr)
                    return;
                if (r == 1) owner.studio.setPlayhead (m->beat);
                if (r == 2) renameMarker (id);
                if (r == 3)
                {
                    const auto* next = song.nextMarker (m->beat);
                    const auto end = next != nullptr ? next->beat : m->beat + 4.0 * song.beatsPerBar();
                    owner.studio.checkpoint();
                    song.loopStartBeat = m->beat;
                    song.loopEndBeat = end;
                    song.loopEnabled = true;
                    owner.studio.changed();
                }
                if (r == 4) owner.studio.removeMarker (id);
            });
        }

        void renameMarker (model::Id id)
        {
            const auto* m = owner.studio.project().findMarker (id);
            if (m == nullptr)
                return;
            auto* box = new juce::AlertWindow ("Rename marker", {}, juce::MessageBoxIconType::NoIcon, this);
            box->addTextEditor ("name", juce::String::fromUTF8 (m->name.c_str()));
            box->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<Ruler> safe (this);
            box->enterModalState (true, juce::ModalCallbackFunction::create ([safe, box, id] (int r)
            {
                if (r == 1 && safe != nullptr)
                {
                    const auto name = box->getTextEditorContents ("name").trim().substring (0, 64);
                    if (name.isNotEmpty())
                        safe->owner.studio.renameMarker (id, name.toStdString());
                }
            }), true);
        }

        void scrub (const juce::MouseEvent& e)
        {
            const auto beat = owner.xToBeat (e.x);
            owner.studio.setPlayhead (e.mods.isAltDown() ? beat : snapBeat (beat, Snap::beat, 4.0));
            owner.repaint();
        }

        ArrangementView& owner;
        bool draggingLoop = false;
        double loopAnchor = 0.0;
        model::Id draggedMarker = model::invalidId;
        double markerGrab = 0.0;
        static constexpr float markerLabelOffset = 24.0f;   // clears a bar number of up to three digits
        bool markerMoved = false;
        int draggedTempo = -1;
        double tempoGrab = 0.0;
        bool tempoMoved = false;
    };

    // =================================================================================
    namespace
    {
        /** Point editing state on an automation row. */
        struct AutomationDrag
        {
            struct Value { double beat; float value; };
            /** point: one point; move: the selected points; bend: a segment's curve;
                freehand: drawing; box: a selection rectangle. */
            enum class Kind { point, move, bend, freehand, box, block, leftEdge, rightEdge, height };
            // block: the whole lane by its title bar; the edges: its length (ADR-0222); height: its row (ADR-0224)
            model::LaneSpan span;                           // the lane's stretch when the drag began
            double grabBeat = 0.0;
            model::Id laneId = model::invalidId;
            int point = -1;
            bool dragging = false, checkpointTaken = false;
            Kind kind = Kind::point;
            std::vector<model::AutomationPoint> original;   // the lane's points when the drag began
            std::vector<model::AutomationPoint> drawn;      // freehand points so far
            std::vector<bool> originalSelected;
            model::AutomationLane originalLane;             // moving or resizing the lane
            int segment = -1;
            float startCurve = 0.0f;
            int startHeight = 0;
            juce::Point<float> start;
        };

        /** A row in the header column: a track or an automation lane. */
        struct HeaderRow : public juce::Component
        {
            virtual void refresh() = 0;
        };
    }

    class ArrangementView::TrackHeader final : public HeaderRow, public juce::TooltipClient, public tooltip::Titled
    {
    public:
        TrackHeader (ArrangementView& o, model::Id id) : owner (o), trackId (id)
        {
            addAndMakeVisible (name);
            name.setFont (font (type::body, Weight::medium));
            name.setEditable (false, true, false);
            name.onTextChange = [this]
            {
                if (owner.studio.project().findTrack (trackId) != nullptr)
                {
                    owner.studio.checkpoint();
                    model::routing::renameTrack (owner.studio.project(), trackId, name.getText().toStdString());   // its own channel too
                    owner.studio.changed();
                }
            };
            name.setInterceptsMouseClicks (false, false);

            muteButton.setTooltip ("Mute track");
            soloButton.setTooltip ("Solo track (Ctrl-click: only this one). Drag the header to reorder.");
            armButton.setTooltip ("Arm for recording (R records here)");
            for (auto* b : { &muteButton, &soloButton, &armButton })
                addAndMakeVisible (*b);
            addChildComponent (disclosure);
            disclosure.setTooltip ("Folder: show or hide its tracks");
            disclosure.onClick = [this]
            {
                const auto* t = owner.studio.project().findTrack (trackId);
                if (t != nullptr && t->kind != model::TrackKind::folder)
                    owner.studio.setTakeLanesShown (trackId, ! owner.studio.takeLanesShown (*t));
                else
                    toggle ([] (model::Track& f) { f.collapsed = ! f.collapsed; });
            };

            muteButton.onClick = [this] { toggle ([] (model::Track& t) { t.muted = ! t.muted; }); };
            soloButton.onClick = [this]
            {
                const bool exclusive = juce::ModifierKeys::currentModifiers.isCommandDown();
                auto& song = owner.studio.project();
                auto* t = song.findTrack (trackId);
                if (t == nullptr)
                    return;
                owner.studio.checkpoint();
                const bool newState = exclusive ? true : ! t->solo;
                if (exclusive)
                    for (auto& other : song.tracks)
                        other.solo = false;
                t->solo = newState;
                model::groups::copyFlags (song, trackId);
                owner.studio.changed();
            };
            armButton.onClick = [this]
            {
                auto& song = owner.studio.project();
                owner.studio.checkpoint();
                const bool newState = ! song.findTrack (trackId)->armed;
                for (auto& t : song.tracks)
                    t.armed = false;  // one armed track at a time in this version
                song.findTrack (trackId)->armed = newState;
                model::groups::copyFlags (song, trackId);
                owner.studio.changed();
            };
            refresh();
        }

        juce::String getTooltipTitle() override { return name.getText(); }
        juce::String getTooltip() override
        {
            const auto* t = owner.studio.project().findTrack (trackId);
            if (t == nullptr)
                return {};
            return (t->kind == model::TrackKind::folder ? juce::String ("Folder track. ") : juce::String())
                 + "Click to select, double-click the name to rename. Drag up or down to reorder, right-click for more.";
        }

        void refresh() override
        {
            const auto* t = owner.studio.project().findTrack (trackId);
            if (t == nullptr)
                return;
            name.setText (juce::String::fromUTF8 (t->name.c_str()), juce::dontSendNotification);
            const bool isFolder = t->kind == model::TrackKind::folder;
            const bool lanesOpen = owner.studio.takeLanesShown (*t);
            disclosure.setVisible (isFolder || ! t->takeGroups.empty());
            disclosure.setIcon ((isFolder ? t->collapsed : ! lanesOpen) ? ui::icons::plus() : ui::icons::minus());
            disclosure.setTooltip (isFolder ? (t->collapsed ? "Folder: show its tracks" : "Folder: hide its tracks")
                                            : (lanesOpen ? "Take lanes: hide this track's takes" : "Take lanes: show this track's takes as rows"));
            armButton.setVisible (t->holdsClips());
            muteButton.setTooltip (isFolder ? "Mute every track in this folder" : "Mute track");
            soloButton.setTooltip (isFolder ? "Solo every track in this folder" : "Solo track (Ctrl-click: only this one). Drag the header to reorder.");
            depth = owner.studio.project().trackDepth (*t);
            resized();
            muteButton.setToggleState (t->muted, juce::dontSendNotification);
            soloButton.setToggleState (t->solo, juce::dontSendNotification);
            armButton.setToggleState (t->armed, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto* t = owner.studio.project().findTrack (trackId);
            if (t == nullptr)
                return;
            const bool selected = owner.studio.selectedTrack() == trackId || owner.isTrackPicked (trackId);
            auto r = getLocalBounds();

            g.setColour (selected ? colour::control : colour::raised);
            g.fillRect (r);
            g.setColour (colour::hairline);
            g.fillRect (r.removeFromBottom (1));

            const auto c = contentColour (t->colour);
            // Tracks in a folder sit indented under it, with a guide in the folder's colour.
            for (int d = 0; d < depth; ++d)
            {
                g.setColour (colour::hairline);
                g.fillRect (r.removeFromLeft (indentPerLevel).removeFromLeft (indentPerLevel - 2).withTrimmedLeft (indentPerLevel / 2 - 1).withWidth (1));
            }
            g.setColour (c);
            g.fillRect (r.removeFromLeft (4));

            // Output routing and clip count
            auto& song = owner.studio.project();

            // The part's instrument icon (ADR-0097) before the name, or a plain dot in the track colour.
            if (! iconArea.isEmpty()
                && ! ui::drawInstrumentIcon (g, model::icons::forTrack (song, *t), iconArea.toFloat()))
            {
                g.setColour (c);
                g.fillEllipse (iconArea.toFloat().withSizeKeepingCentre (7.0f, 7.0f));
            }
            const auto ch = t->mixerChannel;
            const auto routing = ch > 0 && ch < static_cast<int> (song.mixer.size())
                ? "Ch " + juce::String (ch) + "  " + juce::String::fromUTF8 (song.mixer[static_cast<size_t> (ch)].name.c_str())
                : juce::String ("Master");
            auto info = r.reduced (space::md, 0).withTrimmedTop (30).withHeight (16);
            if (getHeight() < 50)   // a small row (ADR-0087) has room for the name line only
            {
                if (! song.isTrackAudible (*t))
                {
                    g.setColour (colour::canvas.withAlpha (0.35f));
                    g.fillRect (getLocalBounds());
                }
                return;
            }

            // Type badge first: AUDIO, MIDI, BUS or FOLDER.
            {
                static const char* badges[] { "AUDIO", "MIDI", "BUS", "FOLDER" };
                const bool groupFolder = t->kind == model::TrackKind::folder
                    && std::any_of (song.trackGroups.begin(), song.trackGroups.end(), [t] (const model::TrackGroup& gr) { return gr.folder == t->id; });
                const juce::String badge (t->recordTrack ? "REC" : groupFolder ? "GROUP" : badges[static_cast<int> (t->kind)]);
                const auto f = font (type::caption, Weight::semibold);
                const auto w = juce::GlyphArrangement::getStringWidth (f, badge) + 10.0f;
                auto pill = info.removeFromLeft (static_cast<int> (w)).toFloat().reduced (0.0f, 1.0f);
                g.setColour (colour::control);
                g.fillRoundedRectangle (pill, size::radiusSmall);
                if (t->recordTrack)
                {
                    // A record track (ADR-0089): the record colour rings the badge (a graphic, 3:1).
                    g.setColour (colour::record);
                    g.drawRoundedRectangle (pill.reduced (0.5f), size::radiusSmall, 1.0f);
                }
                g.setColour (colour::textDim);
                g.setFont (f);
                g.drawText (badge, pill, juce::Justification::centred, false);
                info.removeFromLeft (6);
            }
            if (const auto* group = model::groups::find (song, t->group))
            {
                // A member of a track group (ADR-0090): the group's name, ringed in the accent when
                // its controls or edits are linked.
                const auto label = juce::String::fromUTF8 (group->name.c_str());
                const auto f = font (type::caption, Weight::semibold);
                const auto w = juce::GlyphArrangement::getStringWidth (f, label) + 12.0f;
                auto pill = info.removeFromLeft (static_cast<int> (std::min (w, 96.0f))).toFloat().reduced (0.0f, 1.0f);
                g.setColour (colour::control);
                g.fillRoundedRectangle (pill, size::radiusSmall);
                if (group->linkControls || group->linkEdits)
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (pill.reduced (0.5f), size::radiusSmall, 1.0f);
                }
                g.setColour (colour::text);
                g.setFont (f);
                g.drawText (label, pill, juce::Justification::centred, true);
                info.removeFromLeft (6);
            }
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            if (t->kind == model::TrackKind::folder)
            {
                int members = 0;
                for (const auto& other : song.tracks)
                    members += song.isInside (other, t->id) ? 1 : 0;
                g.drawText (juce::String (members) + (members == 1 ? " track" : " tracks") + (t->collapsed ? ", hidden" : ""),
                            info, juce::Justification::centredLeft, true);
                if (! song.isTrackAudible (*t))
                {
                    g.setColour (colour::canvas.withAlpha (0.35f));
                    g.fillRect (getLocalBounds());
                }
                return;
            }
            if (t->kind == model::TrackKind::bus)
            {
                g.drawText (routing + (ch > 0 && ch < static_cast<int> (song.mixer.size()) && song.mixer[static_cast<size_t> (ch)].output > 0
                                           ? "  to Ch " + juce::String (song.mixer[static_cast<size_t> (ch)].output) : juce::String ("  to Master")),
                            info, juce::Justification::centredLeft, true);
                return;
            }
            const auto clips = static_cast<int> (t->clips.size());
            if (t->frozen)
            {
                // Frozen state first: it changes what you hear, so it gets the signal colour.
                const auto current = song.playsFrozen (*t);
                const juce::String state = current ? "Frozen" : "Changed, plays live";
                const auto f = font (type::caption, Weight::semibold);
                const auto w = juce::GlyphArrangement::getStringWidth (f, state) + 10.0f;
                g.setColour (current ? colour::accent : colour::warning);
                g.setFont (f);
                g.drawText (state, info.removeFromLeft (static_cast<int> (w)), juce::Justification::centredLeft, false);
                g.setFont (font (type::caption));
                g.setColour (colour::textFaint);
            }
            if (t->monitor == model::InputMonitor::always || (t->monitor == model::InputMonitor::armed && t->armed))
            {
                // Like the frozen state: what you hear changes, so it leads. A record-coloured dot
                // carries the signal (a graphic, 3:1); the word stays in text colour for contrast.
                const juce::String state = "Monitoring";
                const auto f = font (type::caption, Weight::semibold);
                const auto w = juce::GlyphArrangement::getStringWidth (f, state) + 10.0f;
                auto dot = info.removeFromLeft (10).toFloat();
                g.setColour (colour::record);
                g.fillEllipse (dot.withSizeKeepingCentre (6.0f, 6.0f).translated (-1.0f, 0.0f));
                g.setColour (colour::text);
                g.setFont (f);
                g.drawText (state, info.removeFromLeft (static_cast<int> (w)), juce::Justification::centredLeft, false);
                g.setFont (font (type::caption));
                g.setColour (colour::textFaint);
            }
            size_t takeCount = 0;
            for (const auto& grp : t->takeGroups)
                takeCount += grp.takes.size();
            g.drawText (juce::String (clips) + (clips == 1 ? " clip" : " clips")
                            + (takeCount > 0 ? "   " + juce::String (static_cast<int> (takeCount)) + " takes" : juce::String())
                            + "   Audio to " + routing,
                        info, juce::Justification::centredLeft, true);
            if (! song.isTrackAudible (*t))   // muted, or another track is soloed
            {
                g.setColour (colour::canvas.withAlpha (0.35f));
                g.fillRect (getLocalBounds());
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::sm, 0).withTrimmedLeft (6 + depth * indentPerLevel);
            auto top = r.removeFromTop (30).withTrimmedTop (6);
            if (disclosure.isVisible())
            {
                disclosure.setBounds (top.removeFromLeft (18).withHeight (18));
                top.removeFromLeft (4);
            }
            if (armButton.isVisible())
            {
                armButton.setBounds (top.removeFromRight (20).withHeight (18));
                top.removeFromRight (4);
            }
            soloButton.setBounds (top.removeFromRight (20).withHeight (18));
            top.removeFromRight (4);
            muteButton.setBounds (top.removeFromRight (20).withHeight (18));
            top.removeFromRight (4);
            iconArea = top.removeFromLeft (18).withHeight (18);
            top.removeFromLeft (2);
            name.setBounds (top.withTrimmedLeft (-4));
        }

        /** The strip along the bottom edge that resizes the row (ADR-0087). */
        [[nodiscard]] bool onResizeEdge (juce::Point<int> p) const noexcept { return p.y >= getHeight() - resizeEdge; }

        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (onResizeEdge (e.getPosition()) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragging = false;
            resizing = ! e.mods.isPopupMenu() && onResizeEdge (e.getPosition());
            if (resizing)
            {
                resizeStart = getHeight();
                resizeCheckpointed = false;
                return;
            }
            owner.pickTrack (trackId, e.mods.isCommandDown() && ! e.mods.isPopupMenu());   // Ctrl-click picks several, for Ctrl+G
            owner.studio.selectTrack (trackId);
            if (e.mods.isPopupMenu())
                showMenu();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (! e.mods.isAltDown() || w.deltaY == 0.0f)
            {
                HeaderRow::mouseWheelMove (e, w);   // scrolls the header column
                return;
            }
            const auto index = owner.studio.project().trackIndex (trackId);
            owner.setTrackHeight (index, owner.trackHeightAt (index) + (w.deltaY > 0 ? 8 : -8));
        }

        // Drag a header up or down to reorder tracks (defined after Headers), or its bottom
        // edge to resize the row.
        void mouseDrag (const juce::MouseEvent& e) override;
        void mouseUp (const juce::MouseEvent& e) override;

        void mouseDoubleClick (const juce::MouseEvent&) override { name.showEditor(); }

    private:
        template <typename Fn>
        void toggle (Fn&& fn)
        {
            if (auto* t = owner.studio.project().findTrack (trackId))
            {
                owner.studio.checkpoint();
                fn (*t);
                model::groups::copyFlags (owner.studio.project(), trackId);   // a linked group follows (ADR-0090)
                owner.studio.changed();
            }
        }

        void showMenu()
        {
            auto& song = owner.studio.project();
            juce::PopupMenu route;
            const auto current = song.findTrack (trackId)->mixerChannel;
            route.addItem (100, "Master", true, current == 0);
            for (size_t c = 1; c < song.mixer.size(); ++c)
                route.addItem (100 + static_cast<int> (c), "Ch " + juce::String (static_cast<int> (c)) + "  "
                               + juce::String::fromUTF8 (song.mixer[c].name.c_str()), true, current == static_cast<int> (c));

            juce::PopupMenu colours;
            for (int i = 0; i < 10; ++i)
                colours.addColouredItem (200 + i, "Colour " + juce::String (i + 1), juce::Colour (model::paletteColour (i)));

            juce::PopupMenu monitor;
            const auto mode = song.findTrack (trackId)->monitor;
            monitor.addItem (300, "Off", true, mode == model::InputMonitor::off);
            monitor.addItem (301, "Auto (when armed)", true, mode == model::InputMonitor::armed);
            monitor.addItem (302, "Always", true, mode == model::InputMonitor::always);
            monitor.addSeparator();
            monitor.addSectionHeader ("Use headphones: speakers and a mic can feed back");

            // Input (ADR-0047): 5000 none, 5001 + k mono input k, 5101 + k stereo pair from k.
            juce::PopupMenu inputs;
            {
                const auto current = song.findTrack (trackId)->input;
                const auto names = owner.studio.inputNames();
                const auto count = static_cast<int> (names.size());
                const auto label = [&names] (int k)
                {
                    const auto n = juce::String::fromUTF8 (names[static_cast<size_t> (k)].c_str()).trim();
                    return n.isEmpty() ? juce::String() : "  ·  " + n;
                };
                inputs.addItem (5000, "No input", true, current.none());
                if (count == 0)
                    inputs.addItem (-1, "No input device is open", false, false);
                if (count > 1)
                {
                    inputs.addSectionHeader ("Stereo");
                    for (int k = 0; k + 1 < count; k += 2)
                        inputs.addItem (5101 + k, juce::String (model::TrackInput { k, 2 }.name()), true,
                                        current == model::TrackInput { k, 2 });
                }
                if (count > 0)
                    inputs.addSectionHeader ("Mono");
                for (int k = 0; k < count; ++k)
                    inputs.addItem (5001 + k, juce::String (model::TrackInput { k, 1 }.name()) + label (k), true,
                                    current == model::TrackInput { k, 1 });
                // A choice the current device does not offer stays visible (and ticked).
                if (! current.none() && current.first + current.channels > count)
                    inputs.addItem (-1, juce::String (current.name()) + " (not on this device)", false, true);
            }

            const auto index = song.trackIndex (trackId);
            const auto* self = song.findTrack (trackId);
            juce::PopupMenu folders;
            folders.addItem (400, "Root level", self->folder != model::invalidId, self->folder == model::invalidId);
            for (size_t i = 0; i < song.tracks.size(); ++i)
            {
                const auto& f = song.tracks[i];
                if (f.kind != model::TrackKind::folder || f.id == trackId || song.isInside (f, trackId))
                    continue;
                folders.addItem (401 + static_cast<int> (i), juce::String::fromUTF8 (f.name.c_str()), true, self->folder == f.id);
            }
            juce::PopupMenu m;
            m.addItem (1, "Rename");
            if (self->kind != model::TrackKind::folder)
                m.addSubMenu ("Audio output", route);
            if (self->holdsClips())
            {
                m.addSubMenu ("Input  (" + juce::String (self->input.name()) + ")", inputs);
                m.addSubMenu ("Input monitoring", monitor);
            }
            if (self->kind != model::TrackKind::folder)
                m.addItem (11, "Mixer strip on top", self->mixerChannel >= 0 && self->mixerChannel < static_cast<int> (song.mixer.size()));
            {
                // Automation lanes sit under the track that plays their channel (ADR-0091).
                const auto owners = model::laneOwners (song);
                const auto own = static_cast<int> (std::count (owners.begin(), owners.end(), index));
                if (own > 0)
                    m.addItem (720, "Show its automation lanes (" + juce::String (own) + ")", true, ! self->lanesHidden);
            }
            if (! self->takeGroups.empty())
                m.addItem (721, "Show its takes as lanes", true, owner.studio.takeLanesShown (*self));
            m.addSubMenu ("Colour", colours);
            {
                // Row height (ADR-0087). Also: drag the header's bottom edge, or Alt+wheel over it.
                juce::PopupMenu heights;
                const auto h = model::trackRowHeight (*self);
                const std::array<std::pair<int, const char*>, 4> presets { { { model::trackHeightSmall, "Small" }, { model::trackHeightNormal, "Normal" },
                                                                             { model::trackHeightLarge, "Large" }, { model::trackHeightHuge, "Huge" } } };
                for (size_t n = 0; n < presets.size(); ++n)
                    heights.addItem (600 + static_cast<int> (n), presets[n].second, true, h == presets[n].first);
                heights.addSeparator();
                heights.addItem (610, "Apply this height to every track");
                heights.addSectionHeader ("Or drag the bottom edge, or Alt+wheel");
                m.addSubMenu ("Height", heights);
            }
            m.addSubMenu ("Move to folder", folders);
            if (self->kind == model::TrackKind::folder)
                m.addItem (7, self->collapsed ? "Expand folder" : "Collapse folder");
            m.addSeparator();
            if (const auto* t = song.findTrack (trackId); t != nullptr && t->frozen)
            {
                if (! song.playsFrozen (*t))
                    m.addItem (6, "Refreeze track");
                m.addItem (5, "Unfreeze track");
            }
            else if (self->holdsClips())
            {
                m.addItem (6, "Freeze track", t != nullptr && t->hasPatternClips());
            }
            if (self->holdsClips())
            {
                m.addItem (8, "Bounce to audio track", self->hasPatternClips());
                m.addItem (9, "Consolidate track to audio", ! self->clips.empty());
                juce::String lockText = "Lock to content";
                if (const auto* lp = self->contentLock ? song.findPattern (self->lockedPattern) : nullptr)
                    lockText << " (" << juce::String::fromUTF8 (lp->name.c_str()) << ")";
                    else if (! self->lockedAudio.empty())
                        lockText << " (" << juce::File (juce::String::fromUTF8 (self->lockedAudio.c_str())).getFileName() << ")";
                m.addItem (10, lockText, true, self->contentLock);
            }
            {
                // Track groups (ADR-0090)
                const auto keyHint = [this] (keys::Action a)
                {
                    const auto k = keys::keyFor (owner.studio.keyLayout(), keys::Scope::arrangement, a);
                    return k.isEmpty() ? juce::String() : " (" + k + ")";
                };
                const auto groupId = model::groups::groupOf (song, trackId);
                const auto* group = model::groups::find (song, groupId);
                juce::PopupMenu grouping;
                const auto picked = owner.tracksToGroup();
                grouping.addItem (700, "Group " + juce::String (static_cast<int> (picked.size())) + " tracks..." + keyHint (keys::Action::groupTracks),
                                  picked.size() >= 2);
                if (group != nullptr)
                {
                    grouping.addSeparator();
                    grouping.addItem (701, "Link controls", true, group->linkControls);
                    grouping.addItem (702, "Link edits", true, group->linkEdits);
                    grouping.addItem (703, "Ungroup " + juce::String::fromUTF8 (group->name.c_str()) + "..." + keyHint (keys::Action::ungroupTracks));
                }
                m.addSubMenu (group != nullptr ? "Group: " + juce::String::fromUTF8 (group->name.c_str()) : juce::String ("Group"), grouping);
            }
            m.addSeparator();
            m.addItem (3, "Move up", index > 0);
            m.addItem (4, "Move down", index >= 0 && index + 1 < static_cast<int> (song.tracks.size()));
            m.addSeparator();
            m.addItem (2, self->kind == model::TrackKind::folder ? "Delete folder (keeps its tracks)" : "Delete track");

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this] (int r)
            {
                auto& s = owner.studio.project();
                if (r == 700)
                {
                    owner.groupTracks();
                    return;
                }
                if (r == 720)
                {
                    toggle ([] (model::Track& t) { t.lanesHidden = ! t.lanesHidden; });
                    owner.resized();
                    return;
                }
                if (r == 721)
                {
                    if (const auto* t = s.findTrack (trackId))
                        owner.studio.setTakeLanesShown (trackId, ! owner.studio.takeLanesShown (*t));
                    return;
                }
                if (r == 701 || r == 702)
                {
                    if (auto* group = model::groups::find (s, model::groups::groupOf (s, trackId)))
                    {
                        owner.studio.checkpoint();
                        auto& flag = r == 701 ? group->linkControls : group->linkEdits;
                        flag = ! flag;
                        owner.studio.changed();
                    }
                    return;
                }
                if (r == 703)
                {
                    owner.ungroupTracks();
                    return;
                }
                if (r == 11)
                {
                    if (const auto* t = s.findTrack (trackId))
                        FloatingStrip::show (owner.studio, t->mixerChannel);
                    return;
                }
                if (r >= 600 && r <= 603)
                {
                    constexpr std::array sizes { model::trackHeightSmall, model::trackHeightNormal, model::trackHeightLarge, model::trackHeightHuge };
                    owner.setTrackHeight (s.trackIndex (trackId), sizes[static_cast<size_t> (r - 600)]);
                    return;
                }
                if (r == 610)
                {
                    const auto* t = s.findTrack (trackId);
                    if (t == nullptr)
                        return;
                    owner.studio.checkpoint();
                    for (auto& other : s.tracks)
                        other.height = t->height;
                    owner.studio.changed();
                    return;
                }
                if (r == 8)
                {
                    auto& studio = owner.studio;
                    (void) studio.bounceTrack (trackId);   // reports in the status line; rebuilds headers
                    return;
                }
                if (r == 7)
                {
                    toggle ([] (model::Track& t) { t.collapsed = ! t.collapsed; });
                    return;
                }
                if (r == 9)
                {
                    // FL's track consolidate: every clip on the track, from the song start.
                    std::vector<model::Id> clips;
                    if (const auto* t = s.findTrack (trackId))
                        for (const auto& c : t->clips)
                            if (c.takeGroup == model::invalidId)
                                clips.push_back (c.id);
                    auto& studio = owner.studio;
                    (void) studio.consolidate (clips, true);   // reports in the status line; rebuilds headers
                    return;
                }
                if (r == 10)
                {
                    // The track list may be rebuilt while this runs, so do not touch `this` after.
                    auto& studio = owner.studio;
                    const auto id = trackId;
                    const auto before = s;
                    const bool on = ! s.findTrack (id)->contentLock;
                    if (model::arrangements::setContentLock (s, id, on))
                    {
                        studio.checkpointFrom (before);
                        studio.changed();
                        studio.setMessage (on ? juce::String ("Locked to content: double-click empty space on the track to place it")
                                              : juce::String ("Track unlocked"));
                    }
                    return;
                }
                if (r >= 400 && r < 400 + 1 + static_cast<int> (s.tracks.size()))
                {
                    const auto folder = r == 400 ? model::invalidId : s.tracks[static_cast<size_t> (r - 401)].id;
                    const auto before = s;
                    if (s.setTrackFolder (trackId, folder))
                        owner.studio.checkpointFrom (before);   // may rebuild this header
                    return;
                }
                if (r == 5 || r == 6)
                {
                    // The track list may be rebuilt while this runs, so do not touch `this` after.
                    auto& studio = owner.studio;
                    const auto id = trackId;
                    if (r == 5)
                        studio.unfreezeTrack (id);
                    else
                        (void) studio.freezeTrack (id);   // reports success or the reason in the status line
                    return;
                }
                if (r == 1) name.showEditor();
                else if (r == 3 || r == 4)
                    owner.moveTrack (trackId, s.trackIndex (trackId) + (r == 3 ? -1 : 1));  // may delete this header
                else if (r == 2)
                {
                    owner.studio.selectTrack (trackId);
                    owner.removeSelectedTrack();   // deletes this header
                }
                else if (r >= 5000 && r < 5200)
                {
                    const auto picked = r == 5000 ? model::TrackInput { 0, 0 }
                                      : r < 5101  ? model::TrackInput { r - 5001, 1 } : model::TrackInput { r - 5101, 2 };
                    owner.studio.setTrackInput (trackId, picked);   // may rebuild this header
                }
                else if (r >= 300 && r < 303)
                {
                    const auto picked = r == 300 ? model::InputMonitor::off
                                      : r == 301 ? model::InputMonitor::armed : model::InputMonitor::always;
                    owner.studio.setTrackMonitor (trackId, picked);   // may rebuild this header
                }
                else if (r >= 100 && r < 200)
                    toggle ([r] (model::Track& t) { t.mixerChannel = r - 100; });
                else if (r >= 200 && r < 300)
                    toggle ([r] (model::Track& t) { t.colour = model::paletteColour (r - 200); });
            });
        }

        ArrangementView& owner;
        model::Id trackId;
        juce::Label name;
        PillToggle muteButton { "M", colour::mute }, soloButton { "S", colour::solo }, armButton { "R", colour::record };
        ui::IconButton disclosure { "Folder", ui::icons::minus() };
        static constexpr int resizeEdge = 5;
        bool resizing = false, resizeCheckpointed = false;
        int resizeStart = 0;
        int depth = 0;
        juce::Rectangle<int> iconArea;   ///< the instrument icon before the name (ADR-0097)
        static constexpr int indentPerLevel = 12;
        bool dragging = false;
    };

    // =================================================================================
    class ArrangementView::LaneHeader final : public HeaderRow
    {
    public:
        LaneHeader (ArrangementView& o, model::Id id) : owner (o), laneId (id)
        {
            onButton.setTooltip ("Lane on: the curve drives the control. Off: the control keeps its own value.");
            onButton.onClick = [this]
            {
                if (auto* l = owner.studio.project().findLane (laneId))
                {
                    owner.studio.checkpoint();
                    l->enabled = ! l->enabled;
                    owner.studio.changed();
                }
            };
            addAndMakeVisible (onButton);

            modeButton.setTooltip ("Automation mode. Off ignores the lane; Read plays the curve; Touch writes while you hold the control; "
                                   "Latch writes from your first touch until you stop; Write writes one pass, then Touch; "
                                   "Trim moves the whole curve up or down without changing its points.");
            modeButton.setWantsKeyboardFocus (false);
            modeButton.onClick = [this] { showModeMenu(); };
            addAndMakeVisible (modeButton);
            refresh();
        }

        void refresh() override
        {
            if (const auto* l = owner.studio.project().findLane (laneId))
            {
                onButton.setToggleState (l->enabled, juce::dontSendNotification);
                static const char* letters[] { "R", "T", "L", "W", "O", "Tr" };
                modeButton.setButtonText (letters[static_cast<int> (l->mode)]);
                modeButton.setToggleState (l->mode != model::AutomationMode::read, juce::dontSendNotification);
            }
            repaint();
        }

        void showModeMenu()
        {
            const auto* l = owner.studio.project().findLane (laneId);
            if (l == nullptr)
                return;
            juce::PopupMenu m;
            addModeItems (m, owner.studio.project(), *l, 1);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&modeButton), [&o = owner, id = laneId] (int r)
            {
                if (r >= 1 && r <= 6)
                    o.studio.setLaneMode (id, static_cast<model::AutomationMode> (r - 1));
                else if (r == 20)
                    if (auto* lane = o.studio.project().findLane (id))
                    {
                        o.studio.checkpoint();
                        lane->trim = 0.0f;
                        o.studio.changed();
                    }
            });
        }

        void paint (juce::Graphics& g) override
        {
            const auto& song = owner.studio.project();
            const auto* l = song.findLane (laneId);
            if (l == nullptr)
                return;
            auto r = getLocalBounds();
            g.setColour (colour::panel);
            g.fillRect (r);
            g.setColour (colour::hairline);
            g.fillRect (r.removeFromBottom (1));
            g.setColour (l->enabled ? colour::accent : colour::textFaint);
            g.fillRect (r.removeFromLeft (2).reduced (0, 8));

            auto text = r.reduced (space::md, 0).withTrimmedRight (isLow() ? 54 : 30);
            g.setColour (l->mode == model::AutomationMode::read || l->mode == model::AutomationMode::off ? colour::textFaint
                         : l->mode == model::AutomationMode::trim ? colour::text : colour::record);
            g.setFont (font (type::caption, Weight::semibold));
            const auto low = isLow();   // room for two lines only: the value stays in the curve
            g.drawText (l->mode == model::AutomationMode::read ? juce::String ("AUTOMATION")
                                                               : "AUTOMATION  " + juce::String (model::automationModeName (l->mode)).toUpperCase(),
                        text.removeFromTop (low ? 22 : 24).withTrimmedTop (low ? 6 : 8), juce::Justification::centredLeft);
            g.setColour (automation::isPlayable (song, *l) ? colour::text : colour::danger);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (automation::name (song, *l), text.removeFromTop (18), juce::Justification::centredLeft, true);
            if (low)
                return;

            const auto value = l->points.empty() ? automation::currentControlValue (song, *l) : l->valueAt (owner.studio.playhead());
            g.setColour (colour::textDim);
            g.setFont (monoFont (type::caption));
            const auto range = engine::builtInRange (song, *l);
            const auto* pr = range ? &*range : nullptr;
            juce::String shown = l->points.empty() ? juce::String ("No points yet") : automation::valueText (song, *l, model::trimmed (*l, value, pr));
            if (l->trim != 0.0f && model::canTrim (*l, pr))
            {
                const bool dbTrim = l->target == model::AutomationTarget::volume || l->target == model::AutomationTarget::sendLevel;
                if (pr != nullptr)   // built-in settings keep their trim as a share of the range
                    shown << "  trim " << (l->trim > 0.0f ? "+" : "") << juce::roundToInt (l->trim * 100.0f) << "%";
                else
                    shown << "  trim " << (l->trim > 0.0f ? "+" : "") << juce::String (l->trim, dbTrim ? 1 : 2)
                          << (dbTrim ? " dB" : "");
            }
            g.drawText (shown, text.removeFromTop (16), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::sm, 0);
            if (isLow())   // side by side, so neither is cut off
            {
                onButton.setBounds (r.removeFromRight (20).withY (13).withHeight (18));
                r.removeFromRight (space::xs);
                modeButton.setBounds (r.removeFromRight (24).withY (12).withHeight (20));
                return;
            }
            onButton.setBounds (r.removeFromRight (20).withY (12).withHeight (18));
            modeButton.setBounds (getLocalBounds().reduced (space::sm, 0).removeFromRight (24).withY (36).withHeight (20));
        }

        // The bottom edge drags the row taller or shorter and Alt+wheel does it in steps, as on a track (ADR-0224).
        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (onResizeEdge (e.y) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            resizing = ! e.mods.isPopupMenu() && onResizeEdge (e.y);
            resizeStart = getHeight();
            resizeCheckpointed = false;
            if (e.mods.isPopupMenu())
                showMenu();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const auto wanted = resizeStart + e.getDistanceFromDragStartY();
            if (! resizing || (! resizeCheckpointed && wanted == resizeStart))
                return;
            if (! resizeCheckpointed)
                owner.studio.checkpoint();   // the whole drag is one undo step
            resizeCheckpointed = true;
            owner.setLaneHeight (laneId, wanted, false);   // re-lays out this header
        }

        void mouseUp (const juce::MouseEvent&) override { resizing = false; }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (! e.mods.isAltDown() || w.deltaY == 0.0f)
                HeaderRow::mouseWheelMove (e, w);   // scrolls the header column
            else
                owner.setLaneHeight (laneId, getHeight() + (w.deltaY > 0 ? 8 : -8));
        }

        void showMenu()
        {
            const auto* l = owner.studio.project().findLane (laneId);
            if (l == nullptr)
                return;
            juce::PopupMenu m;
            m.addItem (1, l->enabled ? "Turn off" : "Turn on");
            m.addItem (2, "Clear points", ! l->points.empty());
            m.addItem (4, "Move into an automation clip", ! l->points.empty());
            m.addSeparator();
            m.addItem (3, "Delete lane");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [&o = owner, id = laneId] (int r)
            {
                auto* lane = o.studio.project().findLane (id);
                if (lane == nullptr || r == 0)
                    return;
                if (r == 4) { o.studio.convertLaneToClip (id); return; }   // removes the lane and this header
                o.studio.checkpoint();
                if (r == 1) lane->enabled = ! lane->enabled;
                if (r == 2) lane->points.clear();
                if (r == 3) { o.studio.project().removeAutomationLane (id); return; }   // may delete this header
                o.studio.changed();
            });
        }

    private:
        [[nodiscard]] bool isLow() const noexcept { return getHeight() < 60; }
        [[nodiscard]] bool onResizeEdge (int y) const noexcept { return y >= getHeight() - 5; }

        ArrangementView& owner;
        model::Id laneId;
        bool resizing = false, resizeCheckpointed = false;
        int resizeStart = 0;
        PillToggle onButton { "A", colour::accent };
        juce::TextButton modeButton { "R" };
    };

    // =================================================================================
    /** The names of a track's take lanes (ADR-0218), with a button per lane that plays only it. */
    class ArrangementView::TakeLaneHeader final : public juce::Component
    {
    public:
        TakeLaneHeader (ArrangementView& o, model::Id track, int laneRow) : owner (o), trackId (track), row (laneRow)
        {
            useButton.setTooltip ("Play only this lane, wherever it has sound. To mix lanes, drag across the parts you want.");
            useButton.onClick = [this] { useEverywhere(); };
            addAndMakeVisible (useButton);
            refresh();
        }

        void refresh()
        {
            bool any = false, all = true;
            forEachTake ([&] (const model::TakeGroup& g, const model::Take& take)
            {
                for (const auto& [from, to] : model::recordedSpans (take, g.fromBeat, g.toBeat))
                {
                    any = true;
                    double at = from;
                    for (const auto& s : g.comp)
                        if (s.takeId == take.id && s.fromBeat <= at + 1.0e-6)
                            at = std::max (at, s.toBeat);
                    all = all && at >= to - 0.02;
                }
            });
            useButton.setToggleState (any && all, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (colour::panel);
            g.fillRect (r);
            g.setColour (colour::hairline);
            g.fillRect (r.removeFromBottom (1));
            juce::StringArray names;
            forEachTake ([&names] (const model::TakeGroup&, const model::Take& take)
                         { names.addIfNotAlreadyThere (juce::String::fromUTF8 (take.name.c_str())); });
            r.removeFromLeft (18);   // indented under its track
            g.setColour (takeColour (static_cast<size_t> (row)));
            g.fillRect (r.removeFromLeft (3).reduced (0, 10));
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (names.joinIntoString (", "), r.withTrimmedLeft (space::sm).withRight (useButton.getX() - space::xs),
                        juce::Justification::centredLeft, true);
        }

        void resized() override { useButton.setBounds (getLocalBounds().reduced (space::sm, 0).removeFromRight (40).withSizeKeepingCentre (40, 20)); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            owner.studio.selectTrack (trackId);
            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        void showMenu (juce::Component* target)
        {
            juce::PopupMenu m;
            m.addItem (1, "Play only this lane");
            m.addItem (2, "Open in Takes");
            m.addSeparator();
            m.addItem (3, "Delete this take");
            m.addItem (4, "Hide the take lanes");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
                             [safe = juce::Component::SafePointer<TakeLaneHeader> (this)] (int r)
            {
                if (safe == nullptr || r == 0)
                    return;
                auto& o = safe->owner;
                const auto id = safe->trackId;
                if (r == 1)
                    safe->useEverywhere();
                else if (r == 2)
                {
                    o.studio.selectTrack (id);
                    if (o.onOpenTakes) o.onOpenTakes();
                }
                else if (r == 3)
                {
                    // With several groups on the track, the take under the playhead, else the first.
                    model::Id group = model::invalidId, take = model::invalidId;
                    const auto beat = o.studio.playhead();
                    safe->forEachTake ([&] (const model::TakeGroup& g, const model::Take& t)
                    {
                        if (group == model::invalidId || (beat >= g.fromBeat && beat < g.toBeat))
                        {
                            group = g.id;
                            take = t.id;
                        }
                    });
                    o.studio.removeTake (id, group, take);   // may delete this header
                }
                else
                    o.studio.setTakeLanesShown (id, false);   // deletes this header
            });
        }

    private:
        template <typename Fn>
        void forEachTake (Fn&& fn) const
        {
            if (const auto* t = owner.studio.project().findTrack (trackId))
                for (const auto& g : t->takeGroups)
                    if (static_cast<size_t> (row) < g.takes.size())
                        fn (g, g.takes[static_cast<size_t> (row)]);
        }

        void useEverywhere()
        {
            struct Pick { model::Id group, take; double from, to; };
            std::vector<Pick> picks;
            forEachTake ([&picks] (const model::TakeGroup& g, const model::Take& t) { picks.push_back ({ g.id, t.id, g.fromBeat, g.toBeat }); });
            auto& studio = owner.studio;
            const auto id = trackId;
            for (const auto& p : picks)   // one step per group; almost always one
                studio.useTake (id, p.group, p.from, p.to, p.take);
        }

        ArrangementView& owner;
        model::Id trackId;
        int row;
        PillToggle useButton { "Play", colour::accent };
    };

    // =================================================================================
    class ArrangementView::Headers final : public juce::Component
    {
    public:
        explicit Headers (ArrangementView& o) : owner (o) {}

        void rebuild()
        {
            auto& song = owner.studio.project();
            std::vector<model::Id> ids;
            for (const auto& t : song.tracks)
                ids.push_back (t.id);
            for (const auto& l : song.automation)
                ids.push_back (l.id);

            if (ids != rowIds)
            {
                rows.clear();
                for (size_t i = 0; i < ids.size(); ++i)
                {
                    if (i < song.tracks.size())
                        rows.push_back (std::make_unique<TrackHeader> (owner, ids[i]));
                    else
                        rows.push_back (std::make_unique<LaneHeader> (owner, ids[i]));
                    addAndMakeVisible (*rows.back());
                }
                rowIds = std::move (ids);
            }
            for (auto& r : rows)
                r->refresh();

            std::vector<std::pair<model::Id, int>> wanted;
            for (const auto index : owner.shownTracks())
                for (int row = 0; row < owner.takeLaneCount (index); ++row)
                    wanted.push_back ({ song.tracks[static_cast<size_t> (index)].id, row });
            if (wanted != takeRowIds)
            {
                takeRows.clear();
                for (const auto& [track, row] : wanted)
                {
                    takeRows.push_back (std::make_unique<TakeLaneHeader> (owner, track, row));
                    addAndMakeVisible (*takeRows.back());
                }
                takeRowIds = std::move (wanted);
            }
            for (auto& r : takeRows)
                r->refresh();
            layout();
        }

        void layout()
        {
            const auto trackCount = std::min (rows.size(), owner.studio.project().tracks.size());
            for (size_t i = 0; i < rows.size(); ++i)
            {
                if (i < trackCount)
                {
                    const auto shown = owner.isTrackRowShown (static_cast<int> (i));
                    rows[i]->setVisible (shown);
                    if (shown)
                        rows[i]->setBounds (0, owner.trackRowY (static_cast<int> (i)), getWidth(), owner.trackHeightAt (static_cast<int> (i)));
                }
                else
                {
                    const auto lane = static_cast<int> (i - trackCount);
                    rows[i]->setBounds (0, owner.laneRowY (lane), getWidth(), owner.laneHeight (lane));
                }
            }
            for (size_t i = 0; i < takeRows.size(); ++i)
                if (const auto index = owner.studio.project().trackIndex (takeRowIds[i].first); index >= 0)
                    takeRows[i]->setBounds (0, owner.trackRowY (index) + owner.trackHeightAt (index) + takeRowIds[i].second * takeLaneHeight,
                                            getWidth(), takeLaneHeight);
        }

        void resized() override { layout(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            const auto bottom = owner.contentHeight() - owner.scrollY;
            if (bottom < getHeight())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::label));
                g.drawText ("Double-click to add a track", getLocalBounds().withTop (bottom).withHeight (40), juce::Justification::centred);
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.y >= owner.contentHeight() - owner.scrollY)   // below the tracks: choose what to add
                owner.showAddTrackMenu (nullptr, 0.0);
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            owner.vScroll.setCurrentRangeStart (owner.vScroll.getCurrentRangeStart() - w.deltaY * 120.0);
        }

        // Reordering: a line shows where the dragged track will land.
        /** Row index a track dropped at `y` moves to (a gap between rows, 0..N). */
        [[nodiscard]] int gapAt (int y) const noexcept
        {
            // The gap whose line is nearest: before a row while above its middle.
            const auto& shown = owner.shownTracks();
            for (int r = 0; r < static_cast<int> (shown.size()); ++r)
            {
                const auto index = shown[static_cast<size_t> (r)];
                if (y < owner.trackRowY (index) + owner.trackHeightAt (index) / 2)
                    return r;
            }
            return owner.shownTrackCount();
        }

        void showDropGap (int gap)
        {
            if (gap != dropGap)
            {
                dropGap = gap;
                repaint();
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (dropGap < 0)
                return;
            const auto& shown = owner.shownTracks();
            const auto y = dropGap < static_cast<int> (shown.size()) ? owner.trackRowY (shown[static_cast<size_t> (dropGap)])
                                                                    : owner.shownTracksHeight() - owner.scrollY;
            g.setColour (colour::accent);
            g.fillRect (0, std::clamp (y - 1, 0, getHeight() - 2), getWidth(), 2);
        }

    private:
        ArrangementView& owner;
        std::vector<std::unique_ptr<HeaderRow>> rows;
        std::vector<model::Id> rowIds;
        std::vector<std::unique_ptr<TakeLaneHeader>> takeRows;
        std::vector<std::pair<model::Id, int>> takeRowIds;   ///< track and lane of each
        int dropGap = -1;

    public:
        /** Lane headers show the value under the playhead: repaint them while it moves. */
        void repaintLaneHeaders()
        {
            for (size_t i = owner.studio.project().tracks.size(); i < rows.size(); ++i)
                rows[i]->repaint();
        }
    };

    void ArrangementView::TrackHeader::mouseDrag (const juce::MouseEvent& e)
    {
        if (resizing)
        {
            const auto index = owner.studio.project().trackIndex (trackId);
            const auto wanted = resizeStart + e.getDistanceFromDragStartY();
            if (! resizeCheckpointed && wanted != resizeStart)
            {
                owner.studio.checkpoint();   // the whole drag is one undo step
                resizeCheckpointed = true;
            }
            if (resizeCheckpointed)
                owner.setTrackHeight (index, wanted, false);   // re-lays out this header
            return;
        }
        if (e.mods.isPopupMenu() || (! dragging && std::abs (e.getDistanceFromDragStartY()) < 6))
            return;
        dragging = true;
        auto& h = *owner.headers;
        h.showDropGap (h.gapAt (e.getEventRelativeTo (&h).y));
    }

    void ArrangementView::TrackHeader::mouseUp (const juce::MouseEvent& e)
    {
        if (resizing)
        {
            resizing = false;
            return;
        }
        if (! dragging)
            return;
        dragging = false;
        auto& h = *owner.headers;
        const auto gap = h.gapAt (e.getEventRelativeTo (&h).y);
        h.showDropGap (-1);
        owner.dropTrackAtRow (trackId, gap);   // may delete this header
    }

    // =================================================================================
    class ArrangementView::Lanes final : public juce::Component
    {
    public:
        explicit Lanes (ArrangementView& o) : owner (o) { setWantsKeyboardFocus (true); }

        void paint (juce::Graphics& g) override
        {
            auto& song = owner.studio.project();
            const auto bpb = song.beatsPerBar();
            g.fillAll (colour::canvas);

            // Rows
            int rowCounter = 0;
            for (const auto index : owner.shownTracks())
            {
                const auto i = static_cast<size_t> (index);
                const auto shownRow = rowCounter++;
                const auto y = owner.trackRowY (index);
                const auto h = owner.trackHeightAt (index);
                if (y > getHeight() || y + h < 0)
                    continue;
                const bool selected = song.tracks[i].id == owner.studio.selectedTrack();
                const bool group = song.tracks[i].kind == model::TrackKind::folder || song.tracks[i].kind == model::TrackKind::bus;
                g.setColour (selected ? colour::panel.brighter (0.04f)
                             : group ? colour::panel.withAlpha (0.55f)
                                     : (shownRow % 2 == 0 ? colour::canvas : colour::canvas.brighter (0.015f)));
                g.fillRect (0, y, getWidth(), h);
                g.setColour (colour::hairline);
                g.fillRect (0, y + h - 1, getWidth(), 1);
                if (static_cast<int> (i) == owner.dropHighlightTrack)
                {
                    g.setColour (colour::accentSoft);
                    g.fillRect (0, y, getWidth(), h);
                }
            }

            // Grid
            const auto first = std::max (0, static_cast<int> (std::floor (owner.viewStart)));
            const auto last = static_cast<int> (std::ceil (owner.xToBeat (getWidth())));
            const bool showSixteenths = owner.pxPerBeat >= 48.0;
            for (int beat = first; beat <= last; ++beat)
            {
                const auto x = static_cast<float> (owner.beatToX (beat));
                const bool isBar = std::fmod (static_cast<double> (beat), bpb) < 1.0e-6;
                if (! isBar && owner.pxPerBeat < 8.0)
                    continue;
                g.setColour (isBar ? colour::gridBar : colour::gridBeat);
                g.fillRect (x, 0.0f, 1.0f, static_cast<float> (getHeight()));
                if (showSixteenths)
                {
                    g.setColour (colour::gridStep);
                    for (int s = 1; s < 4; ++s)
                        g.fillRect (x + static_cast<float> (owner.pxPerBeat * 0.25 * s), 0.0f, 1.0f, static_cast<float> (getHeight()));
                }
            }

            // Loop range
            if (song.loopEnabled && song.loopEndBeat > song.loopStartBeat)
            {
                const auto x0 = static_cast<float> (owner.beatToX (song.loopStartBeat));
                const auto x1 = static_cast<float> (owner.beatToX (song.loopEndBeat));
                g.setColour (colour::accent.withAlpha (0.045f));
                g.fillRect (x0, 0.0f, x1 - x0, static_cast<float> (getHeight()));
            }

            // Punch range (Loop is off while Punch is on)
            if (owner.studio.punchEnabled() && song.loopEndBeat > song.loopStartBeat)
            {
                const auto x0 = static_cast<float> (owner.beatToX (song.loopStartBeat));
                const auto x1 = static_cast<float> (owner.beatToX (song.loopEndBeat));
                g.setColour (colour::record.withAlpha (0.05f));
                g.fillRect (x0, 0.0f, x1 - x0, static_cast<float> (getHeight()));
            }

            // Clips (a folder row shows where its tracks have clips; a bus row names its channel)
            for (const auto index : owner.shownTracks())
            {
                const auto& track = song.tracks[static_cast<size_t> (index)];
                const auto y = owner.trackRowY (index);
                const auto h = owner.trackHeightAt (index);
                if (y > getHeight() || y + h < 0)
                    continue;
                if (track.kind == model::TrackKind::folder)
                    drawFolderSummary (g, song, track, y);
                else if (track.kind == model::TrackKind::bus)
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (type::caption));
                    const auto ch = track.mixerChannel;
                    const auto name = ch > 0 && ch < static_cast<int> (song.mixer.size())
                        ? juce::String::fromUTF8 (song.mixer[static_cast<size_t> (ch)].name.c_str()) : juce::String ("Master");
                    g.drawText ("Bus track: automation and routing for " + name, juce::Rectangle<int> (12, y, getWidth() - 24, h),
                                juce::Justification::centredLeft, true);
                }
                const auto xfs = model::editing::autoCrossfades (track.clips);
                for (size_t ci = 0; ci < track.clips.size(); ++ci)
                    drawClip (g, song, track, track.clips[ci], clipBounds (track.clips[ci], index), xfs[ci]);
                drawTrackCrossfades (g, track, xfs, index);
            }

            drawTakeLanes (g, song);

            // Automation lanes, below the tracks
            for (size_t i = 0; i < song.automation.size(); ++i)
                drawLane (g, song, song.automation[i], static_cast<int> (i));
            drawSelectionBox (g);

            if (owner.dropHighlightBeat >= 0.0)
            {
                const auto x = static_cast<float> (owner.beatToX (owner.dropHighlightBeat));
                g.setColour (colour::accent);
                g.fillRect (x, 0.0f, 2.0f, static_cast<float> (getHeight()));
            }

            if (song.tracks.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::body));
                g.drawText ("Drag a pattern or an audio file here, or press Add track", getLocalBounds(), juce::Justification::centred);
            }

            // Range selection and the pen's new clip
            if (owner.range.valid() || (toolDrag.kind == ToolDrag::range && ! owner.range.tracks.empty()))
            {
                const auto x0 = static_cast<float> (owner.beatToX (owner.range.fromBeat));
                const auto x1 = static_cast<float> (owner.beatToX (owner.range.toBeat));
                for (const auto id : owner.range.tracks)
                {
                    const auto row = song.trackIndex (id);
                    if (row < 0)
                        continue;
                    const auto y = static_cast<float> (owner.trackRowY (row));
                    const juce::Rectangle<float> band (x0, y, std::max (1.0f, x1 - x0), static_cast<float> (owner.trackHeightAt (row) - 1));
                    g.setColour (colour::accentSoft);
                    g.fillRect (band);
                    g.setColour (colour::accent);
                    g.fillRect (band.withWidth (1.0f));
                    g.fillRect (band.withLeft (band.getRight() - 1.0f));
                }
            }
            if (toolDrag.kind == ToolDrag::pen)
            {
                const auto x0 = static_cast<float> (owner.beatToX (toolDrag.anchorBeat));
                const auto x1 = static_cast<float> (owner.beatToX (toolDrag.currentBeat));
                const auto y = static_cast<float> (owner.trackRowY (toolDrag.anchorRow)) + 2.0f;
                const juce::Rectangle<float> ghost (x0, y, x1 - x0, static_cast<float> (owner.trackHeightAt (toolDrag.anchorRow)) - 5.0f);
                g.setColour (colour::accentSoft);
                g.fillRoundedRectangle (ghost, size::radiusSmall);
                g.setColour (colour::accent);
                g.drawRoundedRectangle (ghost, size::radiusSmall, 1.0f);
            }

            drawLivePreview (g, song);

            // Playhead
            const auto px = static_cast<float> (owner.beatToX (owner.studio.playhead()));
            g.setColour (colour::playhead.withAlpha (0.9f));
            g.fillRect (px - 0.5f, 0.0f, 1.0f, static_cast<float> (getHeight()));

            drawDragReadout (g, song);
        }

        /** What is being recorded, drawn as it arrives (ADR-0034): the input level as a
            waveform and played notes as dashes; the previous loop pass shows faint. */
        void drawLivePreview (juce::Graphics& g, const model::Project& song)
        {
            const auto& live = owner.studio.livePreview();
            if (! owner.studio.isRecording() || live.trackId == model::invalidId)
                return;
            const auto rowArea = [&] (model::Id track)   // empty when the row is hidden
            {
                const auto row = song.trackIndex (track);
                return row < 0 || ! owner.isTrackRowShown (row) ? juce::Rectangle<float>()
                    : juce::Rectangle<float> (0.0f, static_cast<float> (owner.trackRowY (row)) + 2.0f,
                                              static_cast<float> (getWidth()), static_cast<float> (owner.trackHeightAt (row)) - 5.0f);
            };
            const auto area = rowArea (live.trackId), noteArea = rowArea (live.noteTrackId);
            const auto mid = area.getCentreY();
            const auto half = area.getHeight() * 0.42f;

            auto drawPeaks = [&] (const std::vector<std::pair<double, float>>& peaks, juce::Colour c)
            {
                if (peaks.size() < 2 || area.isEmpty())
                    return;
                const auto x0 = static_cast<float> (owner.beatToX (peaks.front().first));
                const auto x1 = static_cast<float> (owner.beatToX (peaks.back().first));
                g.setColour (c.withAlpha (0.12f));
                g.fillRoundedRectangle (juce::Rectangle<float> (x0, area.getY(), std::max (1.0f, x1 - x0), area.getHeight()), size::radiusSmall);
                juce::Path wave;
                for (size_t i = 0; i < peaks.size(); ++i)
                {
                    const auto x = static_cast<float> (owner.beatToX (peaks[i].first));
                    const auto h = std::max (0.5f, std::min (1.0f, std::sqrt (peaks[i].second)) * half);   // sqrt: quiet input stays visible
                    if (i == 0) wave.startNewSubPath (x, mid - h); else wave.lineTo (x, mid - h);
                }
                for (size_t i = peaks.size(); i-- > 0;)
                {
                    const auto x = static_cast<float> (owner.beatToX (peaks[i].first));
                    const auto h = std::max (0.5f, std::min (1.0f, std::sqrt (peaks[i].second)) * half);
                    wave.lineTo (x, mid + h);
                }
                wave.closeSubPath();
                g.setColour (c);
                g.fillPath (wave);
            };
            drawPeaks (live.ghost, colour::record.withAlpha (0.3f));
            drawPeaks (live.peaks, colour::record.withAlpha (0.85f));

            if (! live.midi.empty() && ! noteArea.isEmpty())
            {
                const auto lastPass = live.midi.back().pass;
                std::map<int, double> held;   // key -> start beat, for the current pass
                auto dash = [&] (int key, double from, double to, bool current)
                {
                    const auto y = noteArea.getBottom() - 3.0f - (static_cast<float> (key) / 127.0f) * (noteArea.getHeight() - 6.0f);
                    const auto x0 = static_cast<float> (owner.beatToX (from));
                    const auto x1 = static_cast<float> (owner.beatToX (to));
                    g.setColour (colour::record.withAlpha (current ? 0.9f : 0.3f));
                    g.fillRect (x0, y - 1.0f, std::max (2.0f, x1 - x0), 2.0f);
                };
                const auto now = owner.studio.playhead();
                for (const auto& e : live.midi)
                {
                    if (e.pass + 1 < lastPass)
                        continue;
                    const bool current = e.pass == lastPass;
                    const bool on = (e.status & 0xf0) == 0x90 && e.data2 > 0;
                    const int key = e.data1 + (current ? 0 : 1000);   // keep the passes apart
                    if (on)
                        held[key] = e.beat;
                    else if (const auto it = held.find (key); it != held.end())
                    {
                        dash (e.data1, it->second, e.beat, current);
                        held.erase (it);
                    }
                }
                for (const auto& [key, from] : held)
                    if (key < 1000)
                        dash (key, from, std::max (from, now), true);
            }
        }

        // ---- take lanes (ADR-0218)
        struct TakeDrag
        {
            model::Id track = model::invalidId, group = model::invalidId, take = model::invalidId;
            int row = -1;
            double anchor = 0.0, from = 0.0, to = 0.0;
        };
        TakeDrag takeDrag;

        /** The group with a take in this row nearest to the beat (inside it, or beside it). */
        const model::TakeGroup* takeGroupNear (const TakeRow& at, double beat) const
        {
            const model::TakeGroup* best = nullptr;
            double bestDistance = 0.0;
            for (const auto& g : owner.studio.project().tracks[static_cast<size_t> (at.track)].takeGroups)
            {
                if (static_cast<size_t> (at.row) >= g.takes.size())
                    continue;
                const auto distance = std::max ({ g.fromBeat - beat, beat - g.toBeat, 0.0 });
                if (best == nullptr || distance < bestDistance)
                {
                    best = &g;
                    bestDistance = distance;
                }
            }
            return best;
        }

        void drawTakeLanes (juce::Graphics& g, const model::Project& song)
        {
            for (const auto index : owner.shownTracks())
            {
                const auto count = owner.takeLaneCount (index);
                const auto top = owner.trackRowY (index) + owner.trackHeightAt (index);
                const auto& track = song.tracks[static_cast<size_t> (index)];
                for (int row = 0; row < count; ++row)
                {
                    const juce::Rectangle<int> r (0, top + row * takeLaneHeight, getWidth(), takeLaneHeight);
                    if (r.getBottom() < 0 || r.getY() > getHeight())
                        continue;
                    g.setColour (colour::panel.withAlpha (0.55f));
                    g.fillRect (r);
                    g.setColour (colour::hairline);
                    g.fillRect (r.withTop (r.getBottom() - 1));
                    for (const auto& group : track.takeGroups)
                        if (static_cast<size_t> (row) < group.takes.size())
                            drawTakeLane (g, owner.studio, group, static_cast<size_t> (row), r,
                                          [this] (double beat) { return static_cast<float> (owner.beatToX (beat)); });
                    if (takeDrag.track == track.id && takeDrag.row == row && takeDrag.to > takeDrag.from)
                    {
                        const auto x0 = static_cast<float> (owner.beatToX (takeDrag.from)), x1 = static_cast<float> (owner.beatToX (takeDrag.to));
                        const juce::Rectangle<float> swipe (x0, static_cast<float> (r.getY()), x1 - x0, static_cast<float> (r.getHeight()));
                        g.setColour (colour::accent.withAlpha (0.25f));
                        g.fillRect (swipe);
                        g.setColour (colour::accent);
                        g.drawRect (swipe, 1.5f);
                    }
                }
            }
        }

        void takeMouseDown (const juce::MouseEvent& e, const TakeRow& at)
        {
            const auto trackId = owner.studio.project().tracks[static_cast<size_t> (at.track)].id;
            owner.studio.selectTrack (trackId);
            const auto beat = std::max (0.0, owner.xToBeat (e.x));
            const auto* group = takeGroupNear (at, beat);
            if (group == nullptr)
                return;
            const auto groupId = group->id, takeId = group->takes[static_cast<size_t> (at.row)].id;
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu m;
                m.addItem (1, "Play only this take");
                m.addItem (2, "Open in Takes");
                m.addSeparator();
                m.addItem (3, "Delete this take");
                m.showMenuAsync (juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<Lanes> (this), trackId, groupId, takeId] (int r)
                {
                    if (safe == nullptr)
                        return;
                    auto& o = safe->owner;
                    if (const auto* g = model::findTakeGroup (o.studio.project(), trackId, groupId); r == 1 && g != nullptr)
                        o.studio.useTake (trackId, groupId, g->fromBeat, g->toBeat, takeId);
                    else if (r == 2 && o.onOpenTakes)
                        o.onOpenTakes();
                    else if (r == 3)
                        o.studio.removeTake (trackId, groupId, takeId);
                });
                return;
            }
            takeDrag = { trackId, groupId, takeId, at.row, beat, beat, beat };
        }

        void takeMouseDrag (const juce::MouseEvent& e)
        {
            if (std::abs (e.getDistanceFromDragStartX()) < 4 && takeDrag.to <= takeDrag.from)
                return;
            const auto beat = std::max (0.0, owner.xToBeat (e.x));
            const auto low = std::min (takeDrag.anchor, beat), high = std::max (takeDrag.anchor, beat);
            const auto step = e.mods.isAltDown() ? 0.0 : snapBeats (owner.snap, owner.studio.project().beatsPerBar());
            takeDrag.from = step > 0.0 ? std::floor (low / step + 1.0e-9) * step : low;
            takeDrag.to = step > 0.0 ? std::ceil (high / step - 1.0e-9) * step : high;
            repaint();
        }

        void takeMouseUp()
        {
            const auto d = std::exchange (takeDrag, {});
            repaint();
            if (d.to - d.from > 1.0e-3)
                owner.studio.useTake (d.track, d.group, d.from, d.to, d.take);
            else if (owner.studio.showTakeNotes (d.track, d.group, d.take))
                owner.studio.setMessage ("Showing this take's notes. Drag across a take to use it there");
            else
                owner.studio.setMessage ("Drag across a take to use it there");
        }

        // ---- automation lanes
        static constexpr float pointRadius = 4.0f;
        static constexpr float pointHit = 8.0f;

        juce::Rectangle<float> laneArea (int laneIndex) const
        {
            const auto y = owner.laneRowY (laneIndex);
            return juce::Rectangle<float> (0.0f, static_cast<float> (y), static_cast<float> (getWidth()), static_cast<float> (owner.laneHeight (laneIndex)))
                .withTrimmedTop (static_cast<float> (clipTitleHeight) + 9.0f).withTrimmedBottom (8.0f);
        }

        /** The lane drawn as a clip: from where it starts to where it ends (ADR-0222). */
        juce::Rectangle<float> laneBlock (const model::Project& song, const model::AutomationLane& l, int laneIndex) const
        {
            const auto span = model::laneSpan (song, l);
            const auto x0 = static_cast<float> (owner.beatToX (span.from)), x1 = static_cast<float> (owner.beatToX (span.to));
            return { x0 + 0.5f, static_cast<float> (owner.laneRowY (laneIndex)) + 2.0f,
                     std::max (4.0f, x1 - x0 - 1.0f), static_cast<float> (owner.laneHeight (laneIndex)) - 5.0f };
        }

        enum class LanePart { outside, body, title, menu, leftEdge, rightEdge, bottomEdge };
        LanePart lanePartAt (const model::Project& song, const model::AutomationLane& l, int laneIndex, juce::Point<float> pos) const
        {
            const auto r = laneBlock (song, l, laneIndex);
            if (pos.y >= r.getBottom() - 2.0f)   // along the whole row, like a track's edge (ADR-0224)
                return LanePart::bottomEdge;
            const auto grab = std::min (5.0f, r.getWidth() / 4.0f);
            if (std::abs (pos.x - r.getRight()) <= grab) return LanePart::rightEdge;
            if (std::abs (pos.x - r.getX()) <= grab)     return LanePart::leftEdge;
            if (pos.x < r.getX() || pos.x > r.getRight()) return LanePart::outside;
            if (pos.y > r.getY() + static_cast<float> (clipTitleHeight)) return LanePart::body;
            return pos.x < std::max (r.getX(), 0.0f) + 20.0f ? LanePart::menu : LanePart::title;
        }

        std::optional<juce::Point<float>> tensionHandle (const model::Project& song, const model::AutomationLane& l, size_t i, juce::Rectangle<float> area) const
        {
            if (i + 1 >= l.points.size())
                return std::nullopt;
            return automation::tensionHandle (song, l, i, pointPosition (song, l, l.points[i], area), pointPosition (song, l, l.points[i + 1], area), area);
        }

        int tensionAt (const model::Project& song, const model::AutomationLane& l, int laneIndex, juce::Point<float> pos) const
        {
            const auto area = laneArea (laneIndex);
            for (size_t i = 0; i + 1 < l.points.size(); ++i)
                if (const auto h = tensionHandle (song, l, i, area); h && h->getDistanceFrom (pos) <= 7.0f)
                    return static_cast<int> (i);
            return -1;
        }

        juce::Point<float> pointPosition (const model::Project& song, const model::AutomationLane& l, const model::AutomationPoint& pt,
                                          juce::Rectangle<float> area) const
        {
            return { static_cast<float> (owner.beatToX (pt.beat)),
                     area.getBottom() - automation::toNorm (song, l, pt.value) * area.getHeight() };
        }

        void drawLane (juce::Graphics& g, const model::Project& song, const model::AutomationLane& l, int index)
        {
            const auto rowY = owner.laneRowY (index);
            const auto rowHeight = owner.laneHeight (index);
            if (rowHeight <= 0 || rowY > getHeight() || rowY + rowHeight < 0)
                return;   // folded away with its track (ADR-0091), or off screen

            g.setColour (colour::panel.withAlpha (0.55f));
            g.fillRect (0, rowY, getWidth(), rowHeight);
            g.setColour (colour::hairline);
            g.fillRect (0, rowY + rowHeight - 1, getWidth(), 1);

            const auto area = laneArea (index);
            const auto on = l.enabled && l.mode != model::AutomationMode::off && automation::isPlayable (song, l);
            const auto lineColour = on ? colour::accent : colour::textFaint;
            const auto span = model::laneSpan (song, l);
            const auto block = laneBlock (song, l, index);
            if (block.getRight() < 0.0f || block.getX() > static_cast<float> (getWidth()))
                return;

            // The lane as a clip: a title bar to move it by, a menu arrow, and its length.
            g.setColour (lineColour.withAlpha (0.07f));
            g.fillRoundedRectangle (block, size::radiusSmall);
            const auto titleBar = block.withHeight (static_cast<float> (clipTitleHeight));
            const auto titleFill = lineColour.withAlpha (on ? 0.88f : 0.45f);
            const auto ink = textOnColour (titleFill);
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (titleBar.toNearestInt());
                g.setColour (titleFill);
                g.fillRoundedRectangle (block, size::radiusSmall);
            }
            g.setColour (lineColour.withAlpha (0.85f));
            g.drawRoundedRectangle (block.reduced (0.5f), size::radiusSmall, 1.0f);
            {
                auto text = titleBar.withLeft (std::max (titleBar.getX(), 0.0f)).withRight (std::min (titleBar.getRight(), static_cast<float> (getWidth()))).reduced (6.0f, 0.0f);
                const auto arrow = text.removeFromLeft (14.0f).withSizeKeepingCentre (7.0f, 4.0f).translated (-3.0f, 0.0f);
                juce::Path tri;
                tri.addTriangle (arrow.getTopLeft(), arrow.getTopRight(), { arrow.getCentreX(), arrow.getBottom() });
                g.setColour (ink);
                g.fillPath (tri);
                g.setFont (font (type::caption, Weight::medium));
                if (text.getWidth() > 260.0f)
                {
                    const auto bars = (span.to - span.from) / std::max (1.0e-6, song.beatsPerBar());
                    const auto whole = std::abs (bars - std::round (bars)) < 0.005;
                    g.drawText (juce::String (bars, whole ? 0 : 2) + (std::abs (bars - 1.0) < 0.005 ? " bar" : " bars")
                                    + (l.followsSong() ? ", follows the song" : ""),
                                text.removeFromRight (150.0f), juce::Justification::centredRight, true);
                }
                g.drawText (automation::name (song, l).replace ("  ", " "), text, juce::Justification::centredLeft, true);
            }
            juce::Graphics::ScopedSaveState inBlock (g);
            g.reduceClipRegion (block.expanded (pointRadius + 3.0f, 0.0f).toNearestInt());

            if (l.points.empty())
            {
                const auto y = area.getBottom() - automation::toNorm (song, l, automation::currentControlValue (song, l)) * area.getHeight();
                g.setColour (colour::textFaint);
                const float dashes[] { 4.0f, 4.0f };
                g.drawDashedLine ({ block.getX(), y, block.getRight(), y }, dashes, 2, 1.0f);
                g.setFont (font (type::caption));
                const auto hint = area.withLeft (std::max (block.getX(), 0.0f)).withRight (std::min (block.getRight(), area.getRight())).toNearestInt().reduced (space::md, 0);
                g.drawText ("Click to add a point, Ctrl-drag (or the pen) to draw. Drag a small ring to bend; right-click for shapes.",
                            y < area.getCentreY() ? hint.withTrimmedTop (hint.getHeight() / 2) : hint.withTrimmedBottom (hint.getHeight() / 2),
                            juce::Justification::centredLeft, true);
                return;
            }

            // The curve inside the lane's stretch, in small steps where a segment has a shape.
            juce::Path curve;
            const auto left = std::max (block.getX(), -4.0f), right = std::min (block.getRight(), static_cast<float> (getWidth()) + 4.0f);
            const auto yAt = [&] (double beat) { return area.getBottom() - automation::toNorm (song, l, l.valueAt (beat)) * area.getHeight(); };
            curve.startNewSubPath (left, yAt (owner.xToBeat (left)));
            for (size_t i = 0; i < l.points.size(); ++i)
            {
                const auto pos = pointPosition (song, l, l.points[i], area);
                if (i > 0 && (std::abs (l.points[i - 1].curve) > 1.0e-4f || l.points[i - 1].shape != model::AutomationShape::curve))
                {
                    const auto from = static_cast<float> (owner.beatToX (l.points[i - 1].beat));
                    for (auto x = std::max (from, left) + 1.0f; x < std::min (pos.x, right); x += 1.0f)
                        curve.lineTo (x, yAt (owner.xToBeat (x)));
                }
                if (pos.x > left && pos.x < right)
                    curve.lineTo (pos);
            }
            curve.lineTo (right, yAt (std::min (owner.xToBeat (right), span.to)));

            auto fill = curve;
            fill.lineTo (right, area.getBottom());
            fill.lineTo (left, area.getBottom());
            fill.closeSubPath();
            g.setColour (lineColour.withAlpha (0.14f));
            g.fillPath (fill);
            g.setColour (lineColour.withAlpha (on ? 1.0f : 0.6f));
            g.strokePath (curve, juce::PathStrokeType (1.5f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));

            // Tension handles: small rings half way along each segment.
            for (size_t i = 0; i + 1 < l.points.size(); ++i)
                if (const auto h = tensionHandle (song, l, i, area); h && h->x > left && h->x < right)
                {
                    const bool active = laneDrag.laneId == l.id && laneDrag.kind == AutomationDrag::Kind::bend && laneDrag.segment == static_cast<int> (i);
                    const auto ring = juce::Rectangle<float> (6.0f, 6.0f).withCentre (*h);
                    g.setColour (colour::canvas);
                    g.fillEllipse (ring);
                    g.setColour (active ? colour::text : lineColour);
                    g.drawEllipse (ring, 1.2f);
                }

            for (size_t i = 0; i < l.points.size(); ++i)
            {
                const auto pos = pointPosition (song, l, l.points[i], area);
                if (pos.x < -pointHit || pos.x > static_cast<float> (getWidth()) + pointHit || ! heard (span, l.points[i].beat))
                    continue;
                const bool active = laneDrag.laneId == l.id && laneDrag.point == static_cast<int> (i);
                const bool selected = isSelectedPoint (l.id, static_cast<int> (i));
                const auto radius = active || selected ? pointRadius + 1.5f : pointRadius;
                g.setColour (colour::canvas);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f + 2.0f, radius * 2.0f + 2.0f).withCentre (pos));
                g.setColour (active || selected ? colour::text : lineColour);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (pos));

                if (active && laneDrag.dragging)
                {
                    const auto text = automation::valueText (song, l, l.points[i].value);
                    auto label = juce::Rectangle<float> (72.0f, 18.0f).withCentre (pos.translated (0.0f, pos.y - area.getY() > 24.0f ? -16.0f : 16.0f));
                    g.setColour (colour::raised);
                    g.fillRoundedRectangle (label, size::radiusSmall);
                    g.setColour (colour::text);
                    g.setFont (monoFont (type::caption));
                    g.drawText (text, label, juce::Justification::centred);
                }
            }
        }

        void drawSelectionBox (juce::Graphics& g) const
        {
            if (boxRect.isEmpty())
                return;
            g.setColour (colour::accentSoft);
            g.fillRect (boxRect);
            g.setColour (colour::accent);
            g.drawRect (boxRect, 1.0f);
        }

        /** True for a beat inside a lane's stretch, its ends included. */
        static bool heard (const model::LaneSpan& s, double beat) noexcept { return beat >= s.from - 1.0e-6 && beat <= s.to + 1.0e-6; }

        /** The point near `pos` on a lane row, or -1. */
        int pointAt (const model::Project& song, const model::AutomationLane& l, int laneIndex, juce::Point<float> pos) const
        {
            const auto area = laneArea (laneIndex);
            const auto span = model::laneSpan (song, l);
            int best = -1;
            float bestDistance = pointHit;
            for (size_t i = 0; i < l.points.size(); ++i)
            {
                if (! heard (span, l.points[i].beat))
                    continue;
                const auto d = pointPosition (song, l, l.points[i], area).getDistanceFrom (pos);
                if (d <= bestDistance)
                {
                    bestDistance = d;
                    best = static_cast<int> (i);
                }
            }
            return best;
        }

        AutomationDrag::Value pointFromMouse (const model::Project& song, const model::AutomationLane& l, int laneIndex,
                                              const juce::MouseEvent& e, bool free = false) const
        {
            const auto area = laneArea (laneIndex);
            // Freehand drawing follows the mouse, not the grid.
            const auto snapMode = free || e.mods.isShiftDown() ? Snap::off : (owner.snap == Snap::bar ? Snap::beat : owner.snap);
            // Points stay inside the lane; its edges change how long it is.
            const auto span = laneDrag.laneId == l.id && laneDrag.span.to > 0.0 ? laneDrag.span : model::laneSpan (song, l);
            const auto beat = juce::jlimit (span.from, span.to, snapBeat (owner.xToBeat (e.position.x), snapMode, song.beatsPerBar()));
            const auto norm = juce::jlimit (0.0f, 1.0f, (area.getBottom() - e.position.y) / area.getHeight());
            return { beat, automation::fromNorm (song, l, norm) };
        }

        int laneIndexOf (model::Id laneId) const
        {
            const auto& lanes = owner.studio.project().automation;
            for (size_t i = 0; i < lanes.size(); ++i)
                if (lanes[i].id == laneId)
                    return static_cast<int> (i);
            return -1;
        }

        bool isSelectedPoint (model::Id laneId, int index) const
        {
            return laneId == selectedLane && std::find (selectedPoints.begin(), selectedPoints.end(), index) != selectedPoints.end();
        }

        void clearPointSelection()
        {
            selectedLane = model::invalidId;
            selectedPoints.clear();
        }

        /** Deletes the selected points (Delete key). True when there were some. */
        bool deleteSelectedPoints()
        {
            auto* l = owner.studio.project().findLane (selectedLane);
            if (l == nullptr || selectedPoints.empty())
                return false;
            owner.studio.checkpoint();
            l = owner.studio.project().findLane (selectedLane);
            auto sorted = selectedPoints;
            std::sort (sorted.rbegin(), sorted.rend());
            for (const auto i : sorted)
                if (i >= 0 && i < static_cast<int> (l->points.size()))
                    l->points.erase (l->points.begin() + i);
            const auto removed = sorted.size();
            clearPointSelection();
            owner.studio.changed();
            owner.studio.setMessage (juce::String (static_cast<int> (removed)) + (removed == 1 ? " point deleted." : " points deleted."));
            return true;
        }

        /** The segment (index of its left point) under a beat, or -1. */
        static int segmentAt (const model::AutomationLane& l, double beat)
        {
            for (size_t i = 0; i + 1 < l.points.size(); ++i)
                if (beat >= l.points[i].beat && beat < l.points[i + 1].beat)
                    return static_cast<int> (i);
            return -1;
        }

        void showLaneMenu (model::AutomationLane& l, int hit, int segment)
        {
            juce::PopupMenu modes;
            addModeItems (modes, owner.studio.project(), l, 50);
            juce::PopupMenu heights;
            for (int rows = 1; rows <= 3; ++rows)
                heights.addItem (60 + rows, rows == 1 ? "Normal" : rows == 2 ? "Tall" : "Extra tall", true, l.height == 0 && l.rows == rows);

            // The segment that leaves the point, or for the last point the one that reaches it.
            const auto count = static_cast<int> (l.points.size());
            const auto shaped = hit >= 0 ? std::min (hit, count - 2) : segment;
            juce::PopupMenu shapes;
            automation::addShapeItems (shapes, shaped >= 0 ? l.points[static_cast<size_t> (shaped)].shape : model::AutomationShape::curve, 80, shaped >= 0);
            juce::PopupMenu m;
            if (hit >= 0)
            {
                const auto value = l.points[static_cast<size_t> (hit)].value;
                m.addSectionHeader ("Point " + juce::String (hit + 1) + " of " + juce::String (count) + ": " + automation::valueText (owner.studio.project(), l, value));
                m.addItem (10, "Type in value...");
                m.addItem (11, "Copy value");
                m.addItem (12, "Paste value", copiedValue.has_value());
            }
            m.addSubMenu (hit >= 0 && hit == count - 1 ? "Shape from the last point" : "Shape to the next point", shapes, shaped >= 0);
            m.addSeparator();
            m.addItem (1, "Delete point", hit >= 0);
            m.addItem (5, "Delete selected points (" + juce::String (static_cast<int> (selectedPoints.size())) + ")",
                       selectedLane == l.id && ! selectedPoints.empty());
            m.addItem (6, "Reset tension", shaped >= 0 && std::abs (l.points[static_cast<size_t> (shaped)].curve) > 1.0e-4f);
            m.addItem (2, "Clear lane", ! l.points.empty());
            m.addItem (3, l.enabled ? "Turn lane off (bypass)" : "Turn lane on");
            m.addSeparator();
            m.addSubMenu ("Mode", modes);
            m.addSubMenu ("Height", heights);
            m.addItem (8, "Length follows the song", true, l.followsSong());
            m.addSeparator();
            m.addItem (7, "Move into an automation clip", ! l.points.empty());
            m.addItem (4, "Delete lane");
            m.showMenuAsync (juce::PopupMenu::Options(), [this, id = l.id, hit, shaped] (int r)
            {
                auto* lane = owner.studio.project().findLane (id);
                if (lane == nullptr || r == 0)
                    return;
                if (r == 7)
                {
                    owner.studio.convertLaneToClip (id);
                    return;
                }
                if (r >= 50 && r < 56)
                {
                    owner.studio.setLaneMode (id, static_cast<model::AutomationMode> (r - 50));
                    return;
                }
                if (r == 5)
                {
                    deleteSelectedPoints();
                    return;
                }
                const bool onPoint = hit >= 0 && hit < static_cast<int> (lane->points.size());
                if (r == 10)
                {
                    if (onPoint)
                        askPointValue (id, hit);
                    return;
                }
                if (r == 11)
                {
                    if (onPoint)
                        copiedValue = automation::toNorm (owner.studio.project(), *lane, lane->points[static_cast<size_t> (hit)].value);
                    return;
                }
                owner.studio.checkpoint();
                lane = owner.studio.project().findLane (id);
                if (r == 1 && hit >= 0 && hit < static_cast<int> (lane->points.size()))
                    lane->points.erase (lane->points.begin() + hit);
                if (r == 12 && onPoint && copiedValue)
                    lane->points[static_cast<size_t> (hit)].value = automation::fromNorm (owner.studio.project(), *lane, *copiedValue);
                if (shaped >= 0 && shaped + 1 < static_cast<int> (lane->points.size()))
                {
                    auto& a = lane->points[static_cast<size_t> (shaped)];
                    if (r == 6)
                        a.curve = 0.0f;
                    if (r >= 80 && r < 80 + model::numAutomationShapes)
                    {
                        a.shape = static_cast<model::AutomationShape> (r - 80);
                        if (a.shape != model::AutomationShape::hold && std::abs (a.value - lane->points[static_cast<size_t> (shaped) + 1].value) < 1.0e-6f)
                            owner.studio.setMessage ("Both points have the same value: move one up or down to hear the shape.");
                    }
                }
                if (r == 8)
                {
                    if (lane->followsSong())
                    {
                        const auto span = model::laneSpan (owner.studio.project(), *lane);
                        model::setLaneSpan (*lane, span.from, span.to);
                    }
                    else
                        lane->startBeat = lane->lengthBeats = 0.0;
                }
                if (r == 2) lane->points.clear();
                if (r == 3) lane->enabled = ! lane->enabled;
                if (r > 60 && r <= 63)
                {
                    lane->rows = r - 60;
                    lane->height = 0;
                }
                if (r == 4) { owner.studio.project().removeAutomationLane (id); clearPointSelection(); return; }
                clearPointSelection();
                owner.studio.changed();
                owner.resized();   // a height change moves the rows below
            });
        }

        void askPointValue (model::Id laneId, int point)
        {
            const auto& song = owner.studio.project();
            const auto* lane = song.findLane (laneId);
            auto* box = new juce::AlertWindow ("Point value", automation::name (song, *lane).replace ("  ", " "), juce::MessageBoxIconType::NoIcon, this);
            box->addTextEditor ("value", automation::valueText (song, *lane, lane->points[static_cast<size_t> (point)].value));
            box->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<Lanes> safe (this);
            box->enterModalState (true, juce::ModalCallbackFunction::create ([safe, box, laneId, point] (int r)
            {
                if (r != 1 || safe == nullptr)
                    return;
                auto& studio = safe->owner.studio;
                const auto* l = studio.project().findLane (laneId);
                if (l == nullptr || point >= static_cast<int> (l->points.size()))
                    return;
                const auto value = automation::parseValue (studio.project(), *l, box->getTextEditorContents ("value"));
                if (! value)
                {
                    studio.setMessage ("Type a number, such as " + automation::valueText (studio.project(), *l, l->points[static_cast<size_t> (point)].value));
                    return;
                }
                studio.checkpoint();
                studio.project().findLane (laneId)->points[static_cast<size_t> (point)].value = *value;
                studio.changed();
            }), true);
        }

        void laneMouseDown (const juce::MouseEvent& e, int laneIndex)
        {
            auto& song = owner.studio.project();
            auto& l = song.automation[static_cast<size_t> (laneIndex)];
            const auto hit = pointAt (song, l, laneIndex, e.position);
            laneDrag = {};
            laneDrag.laneId = l.id;
            laneDrag.start = e.position;
            laneDrag.span = model::laneSpan (song, l);
            const auto beat = owner.xToBeat (e.position.x);
            const auto part = lanePartAt (song, l, laneIndex, e.position);
            if (part == LanePart::menu && ! e.mods.isPopupMenu())
            {
                showLaneMenu (l, -1, -1);
                laneDrag = {};
                return;
            }

            if (e.mods.isPopupMenu())
            {
                showLaneMenu (l, hit, hit < 0 ? segmentAt (l, beat) : -1);
                laneDrag = {};
                return;
            }

            if (hit >= 0)
            {
                if (e.mods.isShiftDown())
                {
                    // Shift-click adds or removes a point from the selection.
                    if (selectedLane != l.id)
                        clearPointSelection();
                    selectedLane = l.id;
                    if (const auto it = std::find (selectedPoints.begin(), selectedPoints.end(), hit); it != selectedPoints.end())
                        selectedPoints.erase (it);
                    else
                        selectedPoints.push_back (hit);
                    laneDrag = {};
                    repaint();
                    return;
                }
                if (isSelectedPoint (l.id, hit) && selectedPoints.size() > 1)
                {
                    laneDrag.kind = AutomationDrag::Kind::move;
                    laneDrag.original = l.points;
                    laneDrag.originalSelected.assign (l.points.size(), false);
                    for (const auto i : selectedPoints)
                        if (i >= 0 && i < static_cast<int> (l.points.size()))
                            laneDrag.originalSelected[static_cast<size_t> (i)] = true;
                }
                else
                {
                    selectedLane = l.id;
                    selectedPoints = { hit };
                }
                laneDrag.point = hit;   // the checkpoint waits for the first real move
                repaint();
                return;
            }

            if (part == LanePart::bottomEdge)
            {
                laneDrag.kind = AutomationDrag::Kind::height;
                laneDrag.startHeight = owner.laneHeight (laneIndex);
                return;
            }
            if (part == LanePart::title || part == LanePart::leftEdge || part == LanePart::rightEdge)
            {
                laneDrag.kind = part == LanePart::title ? AutomationDrag::Kind::block
                              : part == LanePart::leftEdge ? AutomationDrag::Kind::leftEdge : AutomationDrag::Kind::rightEdge;
                laneDrag.grabBeat = beat;
                laneDrag.originalLane = l;
                clearPointSelection();
                return;
            }
            if (part == LanePart::outside)
            {
                laneDrag = {};
                clearPointSelection();
                owner.studio.setMessage ("The automation does not reach here: drag its edge to make it longer.");
                repaint();
                return;
            }

            if (const auto handle = tensionAt (song, l, laneIndex, e.position); handle >= 0 || (e.mods.isAltDown() && l.points.size() >= 2))
            {
                // Dragging a segment's ring bends it; so does Alt-drag anywhere on it.
                laneDrag.kind = AutomationDrag::Kind::bend;
                laneDrag.segment = handle >= 0 ? handle : segmentAt (l, beat);
                if (laneDrag.segment < 0)
                    laneDrag = {};
                else
                    laneDrag.startCurve = l.points[static_cast<size_t> (laneDrag.segment)].curve;
                return;
            }

            if (owner.tool == Tool::pen || e.mods.isCommandDown())
            {
                // Freehand: draw over the lane; what you drew replaces the curve under it.
                owner.studio.checkpoint();
                laneDrag.checkpointTaken = true;
                laneDrag.kind = AutomationDrag::Kind::freehand;
                laneDrag.original = song.automation[static_cast<size_t> (laneIndex)].points;
                const auto v = pointFromMouse (song, l, laneIndex, e, true);
                laneDrag.drawn = { { v.beat, v.value, 0.0f } };
                laneDrag.dragging = true;
                clearPointSelection();
                return;
            }

            if (e.mods.isShiftDown())
            {
                laneDrag.kind = AutomationDrag::Kind::box;
                selectedLane = l.id;
                selectedPoints.clear();
                boxRect = {};
                return;
            }

            // A click on the curve's row adds a point there and keeps dragging it.
            owner.studio.checkpoint();
            laneDrag.checkpointTaken = true;
            const auto v = pointFromMouse (song, l, laneIndex, e);
            auto& lane = song.automation[static_cast<size_t> (laneIndex)];
            laneDrag.point = lane.setPoint ({ v.beat, v.value });
            laneDrag.dragging = true;
            selectedLane = lane.id;
            selectedPoints = { laneDrag.point };
            owner.studio.changed();
            repaint();
        }

        void laneMouseDrag (const juce::MouseEvent& e)
        {
            auto& song = owner.studio.project();
            auto* l = song.findLane (laneDrag.laneId);
            const auto laneIndex = laneIndexOf (laneDrag.laneId);
            if (l == nullptr || laneIndex < 0)
                return;
            if (! laneDrag.dragging && e.getDistanceFromDragStart() < 3)
                return;

            if (laneDrag.kind == AutomationDrag::Kind::box)
            {
                laneDrag.dragging = true;
                boxRect = juce::Rectangle<float> (laneDrag.start, e.position);
                selectedPoints.clear();
                const auto area = laneArea (laneIndex);
                for (size_t i = 0; i < l->points.size(); ++i)
                    if (boxRect.expanded (2.0f).contains (pointPosition (song, *l, l->points[i], area)))
                        selectedPoints.push_back (static_cast<int> (i));
                repaint();
                return;
            }

            if (! laneDrag.checkpointTaken)
            {
                owner.studio.checkpoint();
                laneDrag.checkpointTaken = true;
                l = song.findLane (laneDrag.laneId);
            }
            laneDrag.dragging = true;
            if (laneDrag.kind == AutomationDrag::Kind::height)
            {
                owner.setLaneHeight (laneDrag.laneId, laneDrag.startHeight + e.getDistanceFromDragStartY(), false);
                return;
            }
            const auto area = laneArea (laneIndex);

            switch (laneDrag.kind)
            {
                case AutomationDrag::Kind::bend:
                {
                    if (laneDrag.segment < 0 || laneDrag.segment + 1 >= static_cast<int> (l->points.size()))
                        return;
                    const auto& a = l->points[static_cast<size_t> (laneDrag.segment)];
                    const auto& b = l->points[static_cast<size_t> (laneDrag.segment) + 1];
                    const auto up = (laneDrag.start.y - e.position.y) / std::max (40.0f, area.getHeight());
                    l->points[static_cast<size_t> (laneDrag.segment)].curve
                        = automation::draggedTension (a, b, laneDrag.startCurve, up);
                    break;
                }
                case AutomationDrag::Kind::block:
                case AutomationDrag::Kind::leftEdge:
                case AutomationDrag::Kind::rightEdge:
                {
                    const auto bar = song.beatsPerBar();
                    const auto snapMode = e.mods.isShiftDown() || e.mods.isAltDown() ? Snap::off : owner.snap;
                    const auto moved = owner.xToBeat (e.position.x) - laneDrag.grabBeat;
                    const auto step = std::max (0.25, snapBeats (snapMode, bar));
                    *l = laneDrag.originalLane;
                    if (laneDrag.kind == AutomationDrag::Kind::block)
                        model::moveLane (song, *l, snapBeat (laneDrag.span.from + moved, snapMode, bar));
                    else if (laneDrag.kind == AutomationDrag::Kind::leftEdge)
                        model::setLaneSpan (*l, juce::jlimit (0.0, std::max (0.0, laneDrag.span.to - step), snapBeat (laneDrag.span.from + moved, snapMode, bar)), laneDrag.span.to);
                    else
                        model::setLaneSpan (*l, laneDrag.span.from, std::max (laneDrag.span.from + step, snapBeat (laneDrag.span.to + moved, snapMode, bar)));
                    break;
                }
                case AutomationDrag::Kind::freehand:
                {
                    const auto v = pointFromMouse (song, *l, laneIndex, e, true);
                    // Keep one point per position: the newest wins (drawing back over a stretch redraws it).
                    auto& drawn = laneDrag.drawn;
                    drawn.erase (std::remove_if (drawn.begin(), drawn.end(), [&] (const model::AutomationPoint& p) { return std::abs (p.beat - v.beat) < 1.0e-6; }),
                                 drawn.end());
                    drawn.push_back ({ v.beat, v.value, 0.0f });
                    applyFreehand (*l, false);
                    break;
                }
                case AutomationDrag::Kind::move:
                {
                    const auto snapMode = e.mods.isShiftDown() ? Snap::off : (owner.snap == Snap::bar ? Snap::beat : owner.snap);
                    const auto startBeat = owner.xToBeat (laneDrag.start.x);
                    const auto anchor = laneDrag.original[static_cast<size_t> (laneDrag.point)];
                    const auto anchorTarget = snapBeat (anchor.beat + owner.xToBeat (e.position.x) - startBeat, snapMode, song.beatsPerBar());
                    const auto dBeat = anchorTarget - anchor.beat;
                    const auto dNorm = (laneDrag.start.y - e.position.y) / area.getHeight();
                    std::vector<std::pair<model::AutomationPoint, bool>> moved;
                    for (size_t i = 0; i < laneDrag.original.size(); ++i)
                    {
                        auto p = laneDrag.original[i];
                        const bool sel = laneDrag.originalSelected[i];
                        if (sel)
                        {
                            p.beat = juce::jlimit (laneDrag.span.from, laneDrag.span.to, p.beat + dBeat);
                            p.value = automation::fromNorm (song, *l, juce::jlimit (0.0f, 1.0f, automation::toNorm (song, *l, p.value) + dNorm));
                        }
                        moved.emplace_back (p, sel);
                    }
                    std::stable_sort (moved.begin(), moved.end(), [] (const auto& x, const auto& y) { return x.first.beat < y.first.beat; });
                    l->points.clear();
                    selectedPoints.clear();
                    for (size_t i = 0; i < moved.size(); ++i)
                    {
                        l->points.push_back (moved[i].first);
                        if (moved[i].second)
                            selectedPoints.push_back (static_cast<int> (i));
                    }
                    break;
                }
                case AutomationDrag::Kind::point:
                {
                    if (laneDrag.point < 0 || laneDrag.point >= static_cast<int> (l->points.size()))
                        return;
                    const auto v = pointFromMouse (song, *l, laneIndex, e);
                    const auto old = l->points[static_cast<size_t> (laneDrag.point)];
                    l->points.erase (l->points.begin() + laneDrag.point);
                    laneDrag.point = l->setPoint ({ v.beat, v.value, old.curve, old.shape });
                    selectedLane = l->id;
                    selectedPoints = { laneDrag.point };
                    break;
                }
                case AutomationDrag::Kind::box:
                case AutomationDrag::Kind::height:
                    break;
            }
            owner.studio.changed();
        }

        /** Freehand drawing: the lane is its points before the drag with the drawn stretch
            written over them. `final` thins the drawn points. */
        void applyFreehand (model::AutomationLane& l, bool final)
        {
            if (laneDrag.drawn.empty())
                return;
            auto drawn = laneDrag.drawn;
            std::sort (drawn.begin(), drawn.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
            if (final)
            {
                const auto& song = owner.studio.project();
                const auto span = std::abs (automation::fromNorm (song, l, 1.0f) - automation::fromNorm (song, l, 0.0f));
                // A drawn line is only as precise as the mouse: allow about 1.5 pixels of the lane's height.
                const auto pixels = model::laneRowHeight (l);
                drawn = model::thinAutomation (drawn, span * 1.5f / static_cast<float> (pixels));
            }
            l.points = laneDrag.original;
            l.replaceRange (drawn.front().beat, drawn.back().beat, drawn, true);
        }

        void laneMouseUp()
        {
            if (laneDrag.kind == AutomationDrag::Kind::freehand && laneDrag.dragging)
                if (auto* l = owner.studio.project().findLane (laneDrag.laneId))
                {
                    applyFreehand (*l, true);
                    owner.studio.changed();
                    owner.studio.setMessage ("Drew " + juce::String (static_cast<int> (l->points.size())) + " points on the lane.");
                }
            if (laneDrag.kind == AutomationDrag::Kind::box)
            {
                boxRect = {};
                if (! selectedPoints.empty())
                    owner.studio.setMessage (juce::String (static_cast<int> (selectedPoints.size()))
                                             + " points selected: drag one to move them all, Delete removes them.");
            }
            laneDrag.kind = AutomationDrag::Kind::point;
            repaint();
        }

        void laneDoubleClick (const juce::MouseEvent& e, int laneIndex)
        {
            auto& song = owner.studio.project();
            auto& l = song.automation[static_cast<size_t> (laneIndex)];
            // On empty space the first click added a point here, so this removes it again.
            const auto hit = pointAt (song, l, laneIndex, e.position);
            if (hit < 0)
            {
                if (const auto ring = tensionAt (song, l, laneIndex, e.position); ring >= 0 && std::abs (l.points[static_cast<size_t> (ring)].curve) > 1.0e-4f)
                {
                    owner.studio.checkpoint();
                    song.automation[static_cast<size_t> (laneIndex)].points[static_cast<size_t> (ring)].curve = 0.0f;
                    owner.studio.changed();
                }
                return;
            }
            owner.studio.checkpoint();
            song.automation[static_cast<size_t> (laneIndex)].points.erase (song.automation[static_cast<size_t> (laneIndex)].points.begin() + hit);
            owner.studio.changed();
            laneDrag = {};
            clearPointSelection();
        }

        static constexpr float fadeHandleHit = 8.0f;
        static constexpr float gainLineHit = 4.5f;

        /** Vertical position of an audio clip's horizontal gain line inside `body` (ADR-0129).
            Piecewise linear around 0 dB (28 % from top): +12 dB at top, -48 dB at bottom. */
        static float gainLineY (float gain, juce::Rectangle<float> body) noexcept
        {
            const auto db = juce::Decibels::gainToDecibels (gain, -48.0f);
            const auto frac = db >= 0.0f
                                  ? 0.28f * (1.0f - std::clamp (db, 0.0f, 12.0f) / 12.0f)
                                  : 0.28f + 0.72f * (std::clamp (-db, 0.0f, 48.0f) / 48.0f);
            const auto pad = 3.0f;
            const auto usable = std::max (1.0f, body.getHeight() - pad * 2.0f);
            return body.getY() + pad + frac * usable;
        }

        static bool canShowGainLine (const model::Clip& clip, juce::Rectangle<float> body) noexcept
        {
            return clip.kind == model::ClipKind::audio && body.getHeight() >= 22.0f && body.getWidth() >= 24.0f;
        }

        static const char* fadeShapeLabel (model::FadeShape s) noexcept
        {
            switch (s)
            {
                case model::FadeShape::linear: return "Linear";
                case model::FadeShape::fast:   return "Fast";
                case model::FadeShape::slow:   return "Slow";
                case model::FadeShape::sCurve: return "S-curve";
            }
            return "Linear";
        }

        /** Draws the equal-power X-crossfade curves over overlapping audio clips on one track (ADR-0129). */
        void drawTrackCrossfades (juce::Graphics& g, const model::Track& track,
                                  const std::vector<model::editing::Crossfade>& xfs, int row) const
        {
            for (size_t i = 0; i < track.clips.size() && i < xfs.size(); ++i)
            {
                if (xfs[i].inBeats <= 1.0e-6)
                    continue;
                const auto& clip = track.clips[i];
                const auto clipRect = clipBounds (clip, row);
                const auto x0 = clipRect.getX();
                const auto x1 = static_cast<float> (owner.beatToX (clip.startBeat + xfs[i].inBeats));
                if (x1 <= x0 + 1.0f || x1 < 0.0f || x0 > static_cast<float> (getWidth()))
                    continue;
                const auto body = clipRect.withTrimmedTop (static_cast<float> (clipTitleHeight));
                const juce::Rectangle<float> zone (x0, body.getY(), x1 - x0, body.getHeight());

                g.setColour (colour::accentSoft.withMultipliedAlpha (0.65f));
                g.fillRect (zone);

                constexpr int steps = 20;
                juce::Path fadeIn, fadeOut;
                for (int s = 0; s <= steps; ++s)
                {
                    const auto t = static_cast<float> (s) / steps;
                    const auto x = zone.getX() + zone.getWidth() * t;
                    const auto yIn = zone.getBottom() - zone.getHeight() * model::crossfadeCurve (t);
                    const auto yOut = zone.getBottom() - zone.getHeight() * model::crossfadeCurve (1.0f - t);
                    if (s == 0)
                    {
                        fadeIn.startNewSubPath (x, yIn);
                        fadeOut.startNewSubPath (x, yOut);
                    }
                    else
                    {
                        fadeIn.lineTo (x, yIn);
                        fadeOut.lineTo (x, yOut);
                    }
                }
                g.setColour (colour::accent.withAlpha (0.9f));
                g.strokePath (fadeIn, juce::PathStrokeType (1.35f));
                g.setColour (colour::accent.withAlpha (0.65f));
                g.strokePath (fadeOut, juce::PathStrokeType (1.25f));
                g.setColour (colour::accent.withAlpha (0.45f));
                g.fillRect (zone.getX(), zone.getY(), 1.0f, zone.getHeight());
                g.fillRect (zone.getRight() - 1.0f, zone.getY(), 1.0f, zone.getHeight());
            }
        }

        /** Floating value pill while dragging a clip's gain line/badge or fade handle (ADR-0129). */
        void drawDragReadout (juce::Graphics& g, const model::Project& song) const
        {
            if (! dragging || dragClipId == model::invalidId)
                return;
            if (mode != Mode::gain && mode != Mode::fadeIn && mode != Mode::fadeOut)
                return;
            const model::Clip* clip = nullptr;
            int row = -1;
            for (size_t ti = 0; ti < song.tracks.size() && clip == nullptr; ++ti)
                for (const auto& c : song.tracks[ti].clips)
                    if (c.id == dragClipId)
                    {
                        clip = &c;
                        row = static_cast<int> (ti);
                        break;
                    }
            if (clip == nullptr || row < 0)
                return;

            const auto r = clipBounds (*clip, row);
            juce::String text;
            juce::Point<float> anchor;
            if (mode == Mode::gain)
            {
                text = clip->gain <= 1.0e-5f ? juce::String ("-inf dB") : gainText (clip->gain);
                const auto body = r.withTrimmedTop (static_cast<float> (clipTitleHeight) + 2.0f).reduced (2.0f, 2.0f);
                anchor = { std::clamp (lastDragPos.x, r.getX() + 18.0f, r.getRight() - 18.0f),
                           canShowGainLine (*clip, body) ? gainLineY (clip->gain, body) - 16.0f : r.getY() - 12.0f };
            }
            else
            {
                const bool isIn = mode == Mode::fadeIn;
                const auto beats = isIn ? clip->fadeInBeats : clip->fadeOutBeats;
                const auto shape = isIn ? clip->fadeInShape : clip->fadeOutShape;
                const auto bpm = std::max (20.0, song.tempoAt (clip->startBeat));
                const auto ms = juce::roundToInt (beats * 60000.0 / bpm);
                text = (isIn ? juce::String ("Fade in  ") : juce::String ("Fade out  "))
                       + juce::String (beats, 2) + " b (" + juce::String (ms) + " ms) · " + fadeShapeLabel (shape);
                const auto [inH, outH] = fadeHandles (*clip, r);
                anchor = (isIn ? inH : outH) + juce::Point<float> (0.0f, -16.0f);
            }

            const auto f = monoFont (type::caption);
            const auto w = juce::GlyphArrangement::getStringWidth (f, text) + 14.0f;
            const auto h = 20.0f;
            const float x = std::clamp (anchor.x - w * 0.5f, 4.0f, std::max (4.0f, static_cast<float> (getWidth()) - w - 4.0f));
            const float y = std::clamp (anchor.y - h * 0.5f, 4.0f, std::max (4.0f, static_cast<float> (getHeight()) - h - 4.0f));
            const juce::Rectangle<float> pill (x, y, w, h);

            g.setColour (colour::raised.withAlpha (0.96f));
            g.fillRoundedRectangle (pill, size::radiusSmall);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (pill.reduced (0.5f), size::radiusSmall, 1.2f);
            g.setColour (colour::text);
            g.setFont (f);
            g.drawText (text, pill, juce::Justification::centred, false);
        }

        /** Where the fade-in and fade-out handles sit: top edge of the clip body, at the
            end of each fade (at the clip's corners when there is no fade). */
        std::pair<juce::Point<float>, juce::Point<float>> fadeHandles (const model::Clip& clip, juce::Rectangle<float> r) const
        {
            const auto y = r.getY() + static_cast<float> (clipTitleHeight) + 4.0f;
            const auto inX = std::min (r.getRight() - 6.0f, r.getX() + 6.0f + static_cast<float> (clip.fadeInBeats * owner.pxPerBeat));
            const auto outX = std::max (r.getX() + 6.0f, r.getRight() - 6.0f - static_cast<float> (clip.fadeOutBeats * owner.pxPerBeat));
            return { { inX, y }, { outX, y } };
        }

        void drawFades (juce::Graphics& g, const model::Clip& clip, juce::Rectangle<float> r, juce::Colour c)
        {
            auto body = r.withTrimmedTop (static_cast<float> (clipTitleHeight));
            const auto px = static_cast<float> (owner.pxPerBeat);
            juce::Path shade, line;
            // A fade's curve: gain 0 at the bottom of the body, full at the top.
            auto addFade = [&] (float silentX, float fullX, model::FadeShape shape)
            {
                constexpr int steps = 24;
                juce::Path curve;
                for (int i = 0; i <= steps; ++i)
                {
                    const auto t = static_cast<float> (i) / steps;
                    const auto x = silentX + (fullX - silentX) * t;
                    const auto y = body.getBottom() - body.getHeight() * model::fadeCurve (shape, t);
                    if (i == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
                }
                line.addPath (curve);
                auto area = curve;
                area.lineTo (fullX, body.getY());
                area.lineTo (silentX, body.getY());
                area.closeSubPath();
                shade.addPath (area);
            };
            if (clip.fadeInBeats > 0.0)
                addFade (body.getX(), body.getX() + static_cast<float> (clip.fadeInBeats) * px, clip.fadeInShape);
            if (clip.fadeOutBeats > 0.0)
                addFade (body.getRight(), body.getRight() - static_cast<float> (clip.fadeOutBeats) * px, clip.fadeOutShape);
            g.setColour (colour::canvas.withAlpha (0.45f));
            g.fillPath (shade);
            g.setColour (currentLook().dark ? c.brighter (0.6f) : c.darker (0.35f));
            g.strokePath (line, juce::PathStrokeType (1.35f));

            // Handles: shown on hovered/selected clips, during fade drag, and wherever a fade exists (ADR-0129).
            const bool selected = owner.isClipSelected (clip.id);
            const bool hovered = hoverClipId == clip.id;
            const auto [inHandle, outHandle] = fadeHandles (clip, r);
            struct FadeHandleDraw { juce::Point<float> pos; bool has; int which; };
            const std::array<FadeHandleDraw, 2> handles { {
                { inHandle, clip.fadeInBeats > 0.0, 1 },
                { outHandle, clip.fadeOutBeats > 0.0, 2 }
            } };
            for (const auto& hd : handles)
            {
                const auto& pos = hd.pos;
                const bool has = hd.has;
                const int which = hd.which;
                const bool active = (which == 1 && mode == Mode::fadeIn && dragClipId == clip.id)
                                    || (which == 2 && mode == Mode::fadeOut && dragClipId == clip.id);
                const bool hot = active || (hovered && hoverFade == which);
                if (! selected && ! hovered && ! has && ! active)
                    continue;
                const float outer = hot ? 11.0f : 9.0f;
                const float inner = hot ? 8.0f : 6.5f;
                g.setColour (colour::canvas.withAlpha (0.92f));
                g.fillRoundedRectangle (juce::Rectangle<float> (outer, outer).withCentre (pos), 2.5f);
                g.setColour (hot ? colour::accent : (selected ? colour::text : (currentLook().dark ? c.brighter (0.6f) : c.darker (0.35f))));
                g.fillRoundedRectangle (juce::Rectangle<float> (inner, inner).withCentre (pos), 2.0f);
            }
        }

        /** Horizontal on-clip gain line across the body of an audio clip (ADR-0129). */
        void drawGainLine (juce::Graphics& g, const model::Clip& clip, juce::Rectangle<float> body, juce::Colour c) const
        {
            if (! canShowGainLine (clip, body))
                return;
            const bool selected = owner.isClipSelected (clip.id);
            const bool hovered = hoverClipId == clip.id;
            const bool active = mode == Mode::gain && dragClipId == clip.id;
            const bool unity = std::abs (clip.gain - 1.0f) <= 0.001f;
            if (unity && ! selected && ! hovered && ! active)
                return;

            const float y = gainLineY (clip.gain, body);
            const float y0 = gainLineY (1.0f, body);
            const bool hot = active || (hovered && hoverGain);

            // Subtle 0 dB reference hairline whenever clip gain is moved off unity or actively dragged.
            if (! unity || active)
            {
                g.setColour ((currentLook().dark ? colour::text : colour::onContent).withAlpha (0.22f));
                for (float x = body.getX() + 3.0f; x < body.getRight() - 3.0f; x += 6.0f)
                    g.fillRect (x, y0 - 0.5f, std::min (3.0f, body.getRight() - 3.0f - x), 1.0f);
            }

            // Main horizontal gain line.
            const auto lineCol = hot ? colour::accent
                                     : (currentLook().dark ? c.brighter (0.65f) : c.darker (0.45f)).withAlpha (unity ? 0.55f : 0.9f);
            g.setColour (colour::canvas.withAlpha (0.45f));
            g.fillRect (body.getX() + 2.0f, y - 1.0f, body.getWidth() - 4.0f, 2.5f);
            g.setColour (lineCol);
            g.fillRect (body.getX() + 2.0f, y - (hot ? 0.85f : 0.5f), body.getWidth() - 4.0f, hot ? 1.7f : 1.1f);

            // Small centred grab notch when hovered or actively dragged.
            if ((hot || hovered) && body.getWidth() >= 36.0f)
            {
                const juce::Rectangle<float> pill (body.getCentreX() - 9.0f, y - 2.5f, 18.0f, 5.0f);
                g.setColour (colour::canvas.withAlpha (0.9f));
                g.fillRoundedRectangle (pill.expanded (1.0f), 3.0f);
                g.setColour (hot ? colour::accent : lineCol);
                g.fillRoundedRectangle (pill, 2.5f);
            }
        }

        /** A folder row: thin bars where the tracks inside it have clips, in their colours. */
        void drawFolderSummary (juce::Graphics& g, const model::Project& song, const model::Track& folder, int y)
        {
            const auto top = static_cast<float> (y) + 10.0f;
            const auto rowHeight = owner.trackHeightAt (song.trackIndex (folder.id));
            const auto bottom = static_cast<float> (y + rowHeight) - 10.0f;
            std::vector<const model::Track*> members;
            for (const auto& t : song.tracks)
                if (song.isInside (t, folder.id) && t.holdsClips())
                    members.push_back (&t);
            if (members.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("Empty folder: drag tracks under it, or use a track's menu", juce::Rectangle<int> (12, y, getWidth() - 24, rowHeight),
                            juce::Justification::centredLeft, true);
                return;
            }
            const auto barHeight = std::max (2.0f, std::min (6.0f, (bottom - top) / static_cast<float> (members.size())));
            for (size_t m = 0; m < members.size(); ++m)
            {
                const auto rowTop = top + static_cast<float> (m) * barHeight;
                if (rowTop + barHeight > bottom + 0.5f)
                    break;
                for (const auto& clip : members[m]->clips)
                {
                    const auto x0 = static_cast<float> (owner.beatToX (clip.startBeat));
                    const auto x1 = static_cast<float> (owner.beatToX (clip.endBeat()));
                    if (x1 < 0.0f || x0 > static_cast<float> (getWidth()))
                        continue;
                    g.setColour (contentColour (clip.colour != 0 ? clip.colour : members[m]->colour).withAlpha (song.isTrackAudible (*members[m]) ? 0.8f : 0.3f));
                    g.fillRect (juce::Rectangle<float> (x0, rowTop, std::max (1.0f, x1 - x0), barHeight - 1.0f));
                }
            }
        }

        static juce::String gainText (float gain)
        {
            const auto db = juce::Decibels::gainToDecibels (gain, -100.0f);
            return (db > 0.05f ? "+" : "") + juce::String (db, 1) + " dB";
        }

        /** Where an audio clip's gain readout sits in its title bar (empty when the clip is too
            narrow, or for pattern clips). Shown at 0 dB too on selected clips, so it can be grabbed. */
        juce::Rectangle<float> gainArea (const model::Clip& clip, juce::Rectangle<float> r, const juce::String& label) const
        {
            if (clip.kind != model::ClipKind::audio)
                return {};
            if (std::abs (clip.gain - 1.0f) <= 0.001f && ! owner.isClipSelected (clip.id) && ! (mode == Mode::gain && dragClipId == clip.id))
                return {};
            auto titleText = r.withHeight (static_cast<float> (clipTitleHeight)).reduced (6.0f, 0.0f);
            const auto gainWidth = juce::GlyphArrangement::getStringWidth (monoFont (type::caption), gainText (clip.gain)) + 8.0f;
            const auto nameWidth = juce::GlyphArrangement::getStringWidth (font (type::caption, Weight::semibold), label);
            if (titleText.getWidth() < gainWidth + juce::jmin (nameWidth, 48.0f))
                return {};
            return titleText.removeFromRight (gainWidth);
        }

        static juce::String clipLabel (const model::Project& song, const model::Clip& clip)
        {
            if (clip.kind == model::ClipKind::audio)
                return juce::File (juce::String::fromUTF8 (clip.audioFile.c_str())).getFileNameWithoutExtension();
            if (clip.kind == model::ClipKind::automation)
            {
                if (const auto* curve = song.findAutomationClip (clip.automationId))
                    return juce::String::fromUTF8 (curve->name.c_str());
                return "Missing curve";
            }
            if (const auto* pattern = song.findPattern (clip.patternId))
                return juce::String::fromUTF8 (pattern->name.c_str());
            return "Missing pattern";
        }

        /** Length of the clip's file in seconds (0 when unknown or a pattern clip). */
        double sourceSeconds (const model::Clip& clip) const
        {
            if (clip.kind != model::ClipKind::audio)
                return 0.0;
            const auto asset = owner.studio.player().loadAudio (clip.audioFile);
            return asset != nullptr ? asset->lengthSeconds() : 0.0;
        }

        /** The track holding a clip in the shown arrangement, or invalidId. */
        model::Id ownerTrackOf (model::Id clipId) const
        {
            for (const auto& t : owner.studio.project().tracks)
                for (const auto& c : t.clips)
                    if (c.id == clipId)
                        return t.id;
            return model::invalidId;
        }

        juce::Rectangle<float> clipBounds (const model::Clip& clip, int row) const
        {
            const auto x0 = owner.beatToX (clip.startBeat);
            const auto x1 = owner.beatToX (clip.startBeat + clip.lengthBeats);
            return { static_cast<float> (x0) + 0.5f, static_cast<float> (owner.trackRowY (row)) + 2.0f,
                     static_cast<float> (x1 - x0) - 1.0f, static_cast<float> (owner.trackHeightAt (row)) - 5.0f };
        }

        /** An automation clip's curve across its body (ADR-0085), on the control's own scale. */
        void drawCurvePreview (juce::Graphics& g, const model::Project& song, const model::AutomationClip& curve,
                               const model::Clip& clip, juce::Rectangle<float> body, juce::Colour c) const
        {
            if (body.getWidth() < 2.0f || body.getHeight() < 2.0f || curve.points.empty())
                return;
            const auto lane = curve.asLane();
            const auto playable = automation::isPlayable (song, lane);
            juce::Path path;
            const auto x0 = std::max (body.getX(), 0.0f);
            const auto x1 = std::min (body.getRight(), static_cast<float> (getWidth()));
            for (auto x = x0; x <= x1 + 0.5f; x += 2.0f)
            {
                const auto beat = owner.xToBeat (static_cast<int> (std::min (x, x1)));
                const auto v = model::autoclips::clipValueAt (curve, clip, juce::jlimit (clip.startBeat, clip.endBeat(), beat));
                const auto y = body.getBottom() - automation::toNorm (song, lane, v) * body.getHeight();
                if (x == x0) path.startNewSubPath (x, y);
                else path.lineTo (std::min (x, x1), y);
            }
            auto fill = path;
            fill.lineTo (x1, body.getBottom());
            fill.lineTo (x0, body.getBottom());
            fill.closeSubPath();
            g.setColour (c.withAlpha (playable ? 0.18f : 0.08f));
            g.fillPath (fill);
            g.setColour (playable ? c : colour::textFaint);
            g.strokePath (path, juce::PathStrokeType (1.4f));
            if (! playable && body.getWidth() > 80.0f)
            {
                g.setFont (font (type::caption));
                g.drawText ("Control gone", body.reduced (4.0f), juce::Justification::bottomLeft, false);
            }
        }

        void drawClip (juce::Graphics& g, const model::Project& song, const model::Track& track, const model::Clip& clip,
                       juce::Rectangle<float> r, model::editing::Crossfade xf = {})
        {
            if (r.getRight() < 0.0f || r.getX() > static_cast<float> (getWidth()))
                return;

            const auto* pattern = clip.kind == model::ClipKind::pattern ? song.findPattern (clip.patternId) : nullptr;
            const auto* curve = clip.kind == model::ClipKind::automation ? song.findAutomationClip (clip.automationId) : nullptr;
            auto c = contentColour (clip.colour != 0 ? clip.colour
                                    : pattern != nullptr ? pattern->colour
                                    : curve != nullptr && curve->colour != 0 ? curve->colour : track.colour);
            if (clip.takeGroup != model::invalidId)   // comp pieces wear their take's colour, as in the take editor
                for (const auto& grp : track.takeGroups)
                    if (grp.id == clip.takeGroup)
                        for (size_t i = 0; i < grp.takes.size(); ++i)
                            if (grp.takes[i].id == clip.sourceTake)
                                c = takeColour (i);
            if (! song.isTrackAudible (track) || clip.muted)
                c = c.withSaturation (0.1f).darker (0.3f);
            else if (pattern != nullptr && track.frozen && song.playsFrozen (track))
                c = c.withMultipliedSaturation (0.4f);   // frozen: plays from rendered audio
            const bool selected = owner.isClipSelected (clip.id);

            const float bodyAlpha = currentLook().dark ? 0.20f : 0.16f;
            g.setColour (c.withAlpha (bodyAlpha));
            g.fillRoundedRectangle (r, size::radiusSmall);

            const auto headerFill = c.withAlpha (0.88f);
            const auto headerInk = textOnColour (headerFill);
            auto title = r.withHeight (static_cast<float> (clipTitleHeight));
            {
                juce::Graphics::ScopedSaveState s (g);
                g.reduceClipRegion (title.toNearestInt());
                g.setColour (headerFill);
                g.fillRoundedRectangle (r, size::radiusSmall);
            }

            g.setColour (selected ? colour::accent : c.withAlpha (0.85f));
            g.drawRoundedRectangle (r.reduced (0.5f), size::radiusSmall, selected ? 1.8f : 1.0f);

            const auto label = clipLabel (song, clip);

            // Clip gain sits at the right of the title bar: drag it up or down, double-click to reset.
            // It gives way to the name on narrow clips.
            auto titleText = title.reduced (6.0f, 0.0f);
            if (const auto gainBox = gainArea (clip, r, label); ! gainBox.isEmpty())
            {
                const bool active = mode == Mode::gain && dragClipId == clip.id;
                if (active)
                {
                    g.setColour (headerInk.withAlpha (0.20f));
                    g.fillRoundedRectangle (gainBox.reduced (0.0f, 2.0f), size::radiusSmall);
                }
                g.setColour (headerInk.withAlpha (0.95f));
                g.setFont (monoFont (type::caption));
                g.drawText (gainText (clip.gain), gainBox.withTrimmedRight (2.0f), juce::Justification::centredRight, false);
                titleText.setRight (gainBox.getX());
            }
            if (clip.kind == model::ClipKind::audio && clip.loop)
            {
                // A small loop mark after the name: the clip repeats its file.
                const auto mark = titleText.removeFromRight (14.0f).withSizeKeepingCentre (10.0f, 10.0f);
                juce::Path loopMark;
                loopMark.addCentredArc (mark.getCentreX(), mark.getCentreY(), 4.0f, 4.0f, 0.0f, 0.6f, 5.6f, true);
                g.setColour (headerInk.withAlpha (0.95f));
                g.strokePath (loopMark, juce::PathStrokeType (1.3f));
            }

            if (clip.group != model::invalidId && titleText.getWidth() > 40.0f)
            {
                // A small chain mark: the clip is in a group (ADR-0072).
                const auto mark = titleText.removeFromRight (16.0f).withSizeKeepingCentre (12.0f, 8.0f);
                juce::Path chain;
                chain.addRoundedRectangle (mark.getX(), mark.getY(), 7.0f, mark.getHeight(), 3.0f);
                chain.addRoundedRectangle (mark.getRight() - 7.0f, mark.getY(), 7.0f, mark.getHeight(), 3.0f);
                g.setColour (headerInk.withAlpha (0.95f));
                g.strokePath (chain, juce::PathStrokeType (1.2f));
            }

            g.setColour (headerInk);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (label, titleText, juce::Justification::centredLeft, true);

            auto body = r.withTrimmedTop (static_cast<float> (clipTitleHeight) + 2.0f).reduced (2.0f, 2.0f);
            {
                juce::Graphics::ScopedSaveState s (g);
                g.reduceClipRegion (body.toNearestInt());
                if (pattern != nullptr)
                    drawPatternPreview (g, song, *pattern, body, clip.lengthBeats, clip.patternOffsetBeats, c);
                else if (curve != nullptr)
                    drawCurvePreview (g, song, *curve, clip, body, c);
                else if (clip.kind == model::ClipKind::audio)
                {
                    if (const auto asset = owner.studio.player().loadAudio (clip.audioFile))
                    {
                        WaveformOptions wf;
                        wf.crossfadeInBeats = xf.inBeats;
                        wf.crossfadeOutBeats = xf.outBeats;
                        drawWaveform (g, *asset, clip, song.tempoAt (clip.startBeat), body, c, wf);
                    }
                    else
                    {
                        g.setColour (colour::danger);
                        g.setFont (font (type::caption));
                        g.drawText ("File missing", body, juce::Justification::centredLeft);
                    }
                }
            }

            if (clip.kind == model::ClipKind::audio)
            {
                juce::Graphics::ScopedSaveState s (g);
                g.reduceClipRegion (r.toNearestInt());
                drawFades (g, clip, r, c);
                drawGainLine (g, clip, body, c);
                drawProcessingChips (g, clip, body, c);
            }
        }

        /** What was done to an audio clip's file (ADR-0087), as chips along the bottom of the
            clip, newest first; "+N" when they do not all fit. Only on rows tall enough. */
        void drawProcessingChips (juce::Graphics& g, const model::Clip& clip, juce::Rectangle<float> body, juce::Colour c) const
        {
            if (clip.processing.empty() || body.getHeight() < 30.0f || body.getWidth() < 40.0f)
                return;
            const auto f = font (type::caption * 0.92f, Weight::medium);
            g.setFont (f);
            auto row = body.removeFromBottom (15.0f).reduced (2.0f, 0.0f);
            const auto total = static_cast<int> (clip.processing.size());
            for (int i = total - 1; i >= 0; --i)
            {
                const auto text = juce::String::fromUTF8 (clip.processing[static_cast<size_t> (i)].c_str());
                const auto w = juce::GlyphArrangement::getStringWidth (f, text) + 12.0f;
                const auto more = juce::String ("+") + juce::String (i + 1);
                const auto moreWidth = juce::GlyphArrangement::getStringWidth (f, more) + 12.0f;
                if (w > row.getWidth() - (i > 0 ? moreWidth + 3.0f : 0.0f))
                {
                    // The rest as a count.
                    if (moreWidth <= row.getWidth())
                    {
                        const auto chip = row.removeFromLeft (moreWidth);
                        g.setColour (colour::canvas.withAlpha (0.82f));
                        g.fillRoundedRectangle (chip, chip.getHeight() * 0.5f);
                        g.setColour (colour::textDim);
                        g.drawText (more, chip, juce::Justification::centred, false);
                    }
                    return;
                }
                const auto chip = row.removeFromLeft (w);
                row.removeFromLeft (3.0f);
                g.setColour (colour::canvas.withAlpha (0.82f));
                g.fillRoundedRectangle (chip, chip.getHeight() * 0.5f);
                g.setColour (c.withAlpha (0.9f));
                g.drawRoundedRectangle (chip.reduced (0.5f), chip.getHeight() * 0.5f, 1.0f);
                g.setColour (colour::text);
                g.drawText (text, chip, juce::Justification::centred, false);
            }
        }

        struct Hit
        {
            int row = -1;
            model::Id clipId = model::invalidId;
            bool rightEdge = false, leftEdge = false;
            bool gain = false;  // on the gain readout (audio clips)
            int fade = 0;   // 1 = fade-in handle, 2 = fade-out handle (audio clips)
        };

        Hit hitTest (juce::Point<int> p)
        {
            Hit h;
            auto& song = owner.studio.project();
            h.row = owner.trackAtY (p.y);
            if (h.row < 0)
                return h;
            const auto& track = song.tracks[static_cast<size_t> (h.row)];
            for (auto it = track.clips.rbegin(); it != track.clips.rend(); ++it)
            {
                const auto r = clipBounds (*it, h.row);
                if (r.contains (p.toFloat()))
                {
                    h.clipId = it->id;
                    if (it->kind == model::ClipKind::audio && owner.tool == Tool::smart)
                    {
                        const auto [inHandle, outHandle] = fadeHandles (*it, r);
                        if (inHandle.getDistanceFrom (p.toFloat()) <= fadeHandleHit) { h.fade = 1; return h; }
                        if (outHandle.getDistanceFrom (p.toFloat()) <= fadeHandleHit) { h.fade = 2; return h; }
                        if (gainArea (*it, r, clipLabel (song, *it)).contains (p.toFloat())) { h.gain = true; return h; }
                        const auto body = r.withTrimmedTop (static_cast<float> (clipTitleHeight) + 2.0f).reduced (2.0f, 2.0f);
                        if (canShowGainLine (*it, body)
                            && static_cast<float> (p.x) >= body.getX() + 8.0f && static_cast<float> (p.x) <= body.getRight() - 8.0f
                            && std::abs (static_cast<float> (p.y) - gainLineY (it->gain, body)) <= gainLineHit)
                        {
                            h.gain = true;
                            return h;
                        }
                    }
                    if (it->takeGroup == model::invalidId && r.getWidth() > 16.0f)
                    {
                        h.rightEdge = static_cast<float> (p.x) > r.getRight() - static_cast<float> (resizeHandle);
                        h.leftEdge = ! h.rightEdge && static_cast<float> (p.x) < r.getX() + static_cast<float> (resizeHandle);
                    }
                    return h;
                }
            }
            return h;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            if (owner.takeRowAtY (e.y).row >= 0)
            {
                mouseExit (e);
                setMouseCursor (juce::MouseCursor::IBeamCursor);
                return;
            }
            if (const auto li = owner.laneAtY (e.y); li >= 0)
            {
                if (hoverClipId != model::invalidId || hoverFade != 0 || hoverGain)
                {
                    hoverClipId = model::invalidId;
                    hoverFade = 0;
                    hoverGain = false;
                    repaint();
                }
                const auto& song = owner.studio.project();
                const auto& l = song.automation[static_cast<size_t> (li)];
                const auto part = lanePartAt (song, l, li, e.position);
                setMouseCursor (pointAt (song, l, li, e.position) >= 0 ? juce::MouseCursor::DraggingHandCursor
                                : part == LanePart::bottomEdge ? juce::MouseCursor::UpDownResizeCursor
                                : part == LanePart::leftEdge || part == LanePart::rightEdge ? juce::MouseCursor::LeftRightResizeCursor
                                : part == LanePart::title ? juce::MouseCursor::DraggingHandCursor
                                : part == LanePart::menu ? juce::MouseCursor::PointingHandCursor
                                : part == LanePart::outside ? juce::MouseCursor::NormalCursor
                                : tensionAt (song, l, li, e.position) >= 0 ? juce::MouseCursor::UpDownResizeCursor
                                                                          : juce::MouseCursor::CrosshairCursor);
                return;
            }
            const auto h = hitTest (e.getPosition());
            if (h.clipId != hoverClipId || h.fade != hoverFade || h.gain != hoverGain)
            {
                hoverClipId = h.clipId;
                hoverFade = h.fade;
                hoverGain = h.gain;
                repaint();
            }
            if (owner.tool == Tool::range || owner.tool == Tool::pen || (owner.tool == Tool::razor && h.clipId != model::invalidId))
            {
                setMouseCursor (owner.tool == Tool::razor ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::CrosshairCursor);
                return;
            }
            if (owner.tool == Tool::zoom)
            {
                setMouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor);
                return;
            }
            if (owner.tool == Tool::eraser || owner.tool == Tool::mute)
            {
                setMouseCursor (h.clipId != model::invalidId ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                return;
            }
            setMouseCursor (h.gain ? juce::MouseCursor::UpDownResizeCursor
                            : h.rightEdge || h.leftEdge || h.fade != 0 ? juce::MouseCursor::LeftRightResizeCursor
                            : h.clipId != model::invalidId ? juce::MouseCursor::DraggingHandCursor
                                                           : juce::MouseCursor::NormalCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverClipId != model::invalidId || hoverFade != 0 || hoverGain)
            {
                hoverClipId = model::invalidId;
                hoverFade = 0;
                hoverGain = false;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            laneDrag = {};
            takeDrag = {};
            if (const auto at = owner.takeRowAtY (e.y); at.row >= 0)
            {
                toolDrag = {};
                dragClipId = model::invalidId;
                dragging = false;
                takeMouseDown (e, at);
                return;
            }
            if (const auto li = owner.laneAtY (e.y); li >= 0)
            {
                laneMouseDown (e, li);
                return;
            }
            auto& song = owner.studio.project();
            const auto h = hitTest (e.getPosition());
            dragging = false;
            checkpointTaken = false;
            toolDrag = {};

            if (h.row >= 0)
                owner.studio.selectTrack (song.tracks[static_cast<size_t> (h.row)].id);

            const auto bpb = song.beatsPerBar();
            const auto gridMode = owner.snap == Snap::off ? Snap::off : owner.snap;

            if (owner.tool == Tool::zoom)
            {
                owner.zoomBy (e.mods.isPopupMenu() ? 1.0 / 1.5 : 1.5, owner.xToBeat (e.x));
                return;
            }
            if (owner.tool == Tool::mute && ! e.mods.isPopupMenu())
            {
                model::Track* owning = nullptr;
                if (auto* clip = song.findClip (h.clipId, &owning))
                {
                    owner.studio.checkpoint();
                    clip->muted = ! clip->muted;
                    owner.studio.changed();
                }
                return;
            }

            // Range tool, or a right-click inside an existing range.
            if (owner.tool == Tool::range || (e.mods.isPopupMenu() && inRange (e)))
            {
                if (e.mods.isPopupMenu())
                {
                    if (inRange (e))
                        showRangeMenu();
                    else if (h.clipId != model::invalidId)
                        showClipMenu (h.clipId);
                    else
                        showEmptyMenu (e);
                    return;
                }
                if (h.row < 0)
                    return;
                owner.setSelection ({});
                toolDrag.kind = ToolDrag::range;
                toolDrag.anchorRow = h.row;
                toolDrag.anchorBeat = e.mods.isAltDown() ? std::max (0.0, owner.xToBeat (e.x)) : snapBeat (owner.xToBeat (e.x), gridMode, bpb);
                owner.range = { toolDrag.anchorBeat, toolDrag.anchorBeat, { song.tracks[static_cast<size_t> (h.row)].id } };
                repaint();
                return;
            }

            if (owner.tool == Tool::eraser && ! e.mods.isPopupMenu())
            {
                toolDrag.kind = ToolDrag::erase;
                if (h.clipId != model::invalidId)
                    eraseClip (h.clipId);
                return;
            }

            if (owner.tool == Tool::pen && h.clipId == model::invalidId && h.row >= 0 && ! e.mods.isPopupMenu()
                && song.tracks[static_cast<size_t> (h.row)].holdsClips())
            {
                toolDrag.kind = ToolDrag::pen;
                toolDrag.anchorRow = h.row;
                toolDrag.anchorBeat = snapDown (owner.xToBeat (e.x), owner.snap == Snap::off ? Snap::beat : owner.snap, bpb);
                toolDrag.currentBeat = toolDrag.anchorBeat + std::max (snapBeats (owner.snap == Snap::off ? Snap::beat : owner.snap, bpb), 1.0);
                repaint();
                return;
            }

            if (h.clipId == model::invalidId)
            {
                owner.studio.selectClip (model::invalidId);
                owner.setSelection ({});
                owner.clearRange();
                if (e.mods.isPopupMenu())
                    showEmptyMenu (e);
                repaint();
                return;
            }

            // Shift-click adds a clip to the selection or takes it out. Ctrl/Cmd-click does the same
            // when the mouse comes up without a drag; Ctrl/Cmd-drag copies instead.
            if (e.mods.isShiftDown() && ! e.mods.isCommandDown() && owner.tool == Tool::smart && ! e.mods.isPopupMenu())
            {
                owner.toggleInSelection (h.clipId);
                return;
            }
            const bool commandHeld = e.mods.isCommandDown() && ! e.mods.isPopupMenu();
            pendingToggle = commandHeld && owner.tool == Tool::smart && ! h.rightEdge && ! h.leftEdge && h.fade == 0 && ! h.gain;

            if (! owner.isClipSelected (h.clipId) && ! pendingToggle)
                owner.setSelection ({ h.clipId });
            if (! pendingToggle)   // a Ctrl/Cmd-click decides on mouse-up (toggle) or drag (copy)
                owner.studio.selectClip (h.clipId);
            if (e.mods.isPopupMenu())
            {
                if (h.fade != 0)
                    showFadeMenu (h.clipId, h.fade == 1);
                else
                    showClipMenu (h.clipId);
                return;
            }

            if (owner.tool == Tool::razor)
            {
                const auto snapMode = e.mods.isAltDown() ? Snap::off : (owner.snap == Snap::bar ? Snap::beat : owner.snap);
                const auto at = snapBeat (owner.xToBeat (e.x), snapMode, bpb);
                const auto before = song;
                if (e.mods.isShiftDown())
                {
                    int cuts = 0;
                    for (const auto& t : before.tracks)
                        cuts += song.splitTrackAt (t.id, at);
                    if (cuts > 0)
                        owner.studio.checkpointFrom (before);
                    return;
                }
                if (const auto right = song.splitClip (h.clipId, at); right != model::invalidId)
                {
                    owner.studio.checkpointFrom (before);
                    owner.studio.selectClip (right);
                    owner.setSelection ({ right });
                }
                return;
            }

            // The pen on an existing clip acts like the smart tool.

            if (h.fade != 0)
            {
                dragClipId = h.clipId;
                mode = h.fade == 1 ? Mode::fadeIn : Mode::fadeOut;
                lastDragPos = e.position;
                return;
            }

            // Edges trim (Ctrl/Cmd on the right edge loops the file), Alt-drag slips the contents
            // under fixed edges, Ctrl/Cmd-drag leaves a copy behind, the gain readout drags up/down.
            dragClipId = h.clipId;
            lastDragPos = e.position;
            copyOnDrag = commandHeld && ! h.rightEdge && ! h.leftEdge && ! h.gain;
            mode = h.gain ? Mode::gain
                 : h.rightEdge ? (commandHeld ? Mode::loopResize : Mode::resize)
                 : h.leftEdge ? Mode::resizeLeft
                 : e.mods.isAltDown() ? Mode::slip
                                      : Mode::move;
            if (auto* clip = song.findClip (dragClipId))
            {
                originalStart = clip->startBeat;
                originalLength = clip->lengthBeats;
                originalRow = h.row;
                grabOffsetBeats = owner.xToBeat (e.x) - clip->startBeat;
                originalClip = *clip;
            }
            groupStarts.clear();
            if (owner.clipSelection.size() > 1 && owner.isClipSelected (h.clipId) && mode == Mode::move)
                for (const auto id : owner.clipSelection)
                    if (const auto* c = song.findClip (id))
                        groupStarts.emplace_back (id, c->startBeat);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (takeDrag.row >= 0)
            {
                takeMouseDrag (e);
                return;
            }
            if (laneDrag.laneId != model::invalidId)
            {
                laneMouseDrag (e);
                return;
            }
            if (toolDrag.kind != ToolDrag::none)
            {
                toolMouseDrag (e);
                return;
            }
            if (dragClipId == model::invalidId || e.mods.isPopupMenu())
                return;
            if (! dragging && e.getDistanceFromDragStart() < 3)
                return;

            auto& song = owner.studio.project();
            if (! checkpointTaken)
            {
                owner.studio.checkpoint();
                checkpointTaken = true;
                if (copyOnDrag && mode == Mode::move)
                {
                    // Leave copies behind, keep dragging the originals.
                    std::vector<model::Id> ids;
                    for (const auto& [id, start] : groupStarts)
                        ids.push_back (id);
                    if (ids.empty())
                        ids.push_back (dragClipId);
                    std::vector<model::Id> copies;
                    for (const auto id : ids)
                    {
                        model::Track* owning = nullptr;
                        if (auto* clip = song.findClip (id, &owning))
                        {
                            auto copy = *clip;
                            copy.id = song.newId();
                            copies.push_back (copy.id);
                            owning->clips.push_back (copy);
                        }
                    }
                    // The copies left behind form a group of their own (the originals keep theirs).
                    model::arrangements::regroupCopies (song, copies);
                    if (! owner.isClipSelected (dragClipId))
                        owner.setSelection ({ dragClipId });
                }
            }
            dragging = true;
            pendingToggle = false;
            lastDragPos = e.position;

            model::Track* owning = nullptr;
            auto* clip = song.findClip (dragClipId, &owning);
            if (clip == nullptr)
                return;
            const auto bpb = song.beatsPerBar();
            const auto snapMode = e.mods.isShiftDown() ? Snap::off : owner.snap;

            if (mode == Mode::fadeIn || mode == Mode::fadeOut)
            {
                const auto beat = owner.xToBeat (e.x);
                if (mode == Mode::fadeIn)
                    clip->fadeInBeats = std::max (0.0, beat - clip->startBeat);
                else
                    clip->fadeOutBeats = std::max (0.0, clip->endBeat() - beat);
                clip->clampFades();
            }
            else if (mode == Mode::resize || mode == Mode::loopResize)
            {
                if (mode == Mode::loopResize && clip->kind == model::ClipKind::audio)
                    clip->loop = true;
                const auto end = snapBeat (owner.xToBeat (e.x), snapMode, bpb);
                auto length = std::max (std::max (0.25, snapBeats (snapMode, bpb)), end - clip->startBeat);
                // Without looping, a clip ends where its audio does.
                length = std::min (length, model::editing::maxLengthBeats (song, *clip, sourceSeconds (*clip)));
                clip->lengthBeats = length;
                clip->clampFades();
            }
            else if (mode == Mode::resizeLeft)
            {
                *clip = originalClip;
                const auto start = snapBeat (owner.xToBeat (e.x) - grabOffsetBeats, snapMode, bpb);
                (void) model::editing::trimStart (song, *clip, start);
            }
            else if (mode == Mode::slip)
            {
                // Edges stay, the contents slide, free of the grid (Alt already means "off grid").
                const auto deltaBeats = (e.x - e.getMouseDownX()) / owner.pxPerBeat;
                *clip = originalClip;
                (void) model::editing::slip (song, *clip, deltaBeats, sourceSeconds (*clip));
            }
            else if (mode == Mode::gain)
            {
                // 0.25 dB per pixel up or down, Shift for 0.05 dB. -48 dB to +12 dB.
                const auto perPixel = e.mods.isShiftDown() ? 0.05f : 0.25f;
                const auto startDb = juce::Decibels::gainToDecibels (originalClip.gain, -48.0f);
                const auto db = juce::jlimit (-48.0f, 12.0f, startDb + perPixel * static_cast<float> (e.getMouseDownY() - e.y));
                clip->gain = db <= -47.99f ? 0.0f : juce::Decibels::decibelsToGain (db);
            }
            else if (groupStarts.size() > 1)
            {
                // Several clips: move them together in time, each on its own track.
                auto delta = snapBeat (owner.xToBeat (e.x) - grabOffsetBeats, snapMode, bpb) - originalStart;
                for (const auto& [id, start] : groupStarts)
                    delta = std::max (delta, -start);
                for (const auto& [id, start] : groupStarts)
                    if (auto* c = song.findClip (id))
                        c->startBeat = start + delta;
            }
            else
            {
                clip->startBeat = std::max (0.0, snapBeat (owner.xToBeat (e.x) - grabOffsetBeats, snapMode, bpb));

                const auto row = owner.trackAtY (e.y);
                if (row >= 0 && &song.tracks[static_cast<size_t> (row)] != owning && song.tracks[static_cast<size_t> (row)].holdsClips())
                {
                    auto moved = *clip;
                    owning->clips.erase (std::remove_if (owning->clips.begin(), owning->clips.end(),
                                                         [id = moved.id] (const auto& c) { return c.id == id; }),
                                         owning->clips.end());
                    song.tracks[static_cast<size_t> (row)].clips.push_back (moved);
                    owner.studio.selectTrack (song.tracks[static_cast<size_t> (row)].id);
                }
            }
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (takeDrag.row >= 0)
            {
                takeMouseUp();
                return;
            }
            if (pendingToggle && ! dragging && dragClipId != model::invalidId)
                owner.toggleInSelection (dragClipId);
            pendingToggle = false;
            copyOnDrag = false;
            const bool wasOverlay = mode == Mode::gain || mode == Mode::fadeIn || mode == Mode::fadeOut;
            if (mode == Mode::resize && dragging)
                owner.studio.followClipLength (dragClipId);   // Ctrl+drag (loopResize) repeats it instead
            mode = Mode::move;
            if (wasOverlay)
                repaint();
            if (toolDrag.kind == ToolDrag::pen)
                finishPen (e);
            else if (toolDrag.kind == ToolDrag::range && ! owner.range.valid())
                owner.clearRange();
            toolDrag = {};
            dragClipId = model::invalidId;
            dragging = false;
            if (laneDrag.laneId != model::invalidId)
                laneMouseUp();
            if (laneDrag.dragging)
            {
                laneDrag.dragging = false;   // keep laneId: a double-click may follow
                laneDrag.point = -1;
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (owner.takeRowAtY (e.y).row >= 0)
            {
                if (owner.onOpenTakes) owner.onOpenTakes();
                return;
            }
            if (const auto li = owner.laneAtY (e.y); li >= 0)
            {
                laneDoubleClick (e, li);
                return;
            }
            auto& song = owner.studio.project();
            const auto h = hitTest (e.getPosition());
            if (h.gain)
            {
                if (auto* clip = song.findClip (h.clipId); clip != nullptr && std::abs (clip->gain - 1.0f) > 1.0e-6f)
                {
                    owner.studio.checkpoint();
                    clip->gain = 1.0f;
                    owner.studio.changed();
                }
                return;
            }
            if (h.clipId != model::invalidId)
            {
                auto* clip = song.findClip (h.clipId);
                if (clip != nullptr && clip->takeGroup != model::invalidId)
                {
                    if (owner.onOpenTakes) owner.onOpenTakes();   // a comp piece: comp it in the take editor
                }
                else if (clip != nullptr && clip->kind == model::ClipKind::pattern)
                {
                    if (owner.onOpenPattern) owner.onOpenPattern (clip->patternId);
                }
                else if (clip != nullptr && clip->kind == model::ClipKind::automation)
                {
                    AutomationClipEditor::open (owner.studio, *this, clipBounds (*clip, h.row).toNearestInt(), clip->id);
                }
                else if (clip != nullptr && clip->kind == model::ClipKind::audio)
                {
                    owner.studio.selectClip (clip->id);
                    if (owner.onOpenAudio) owner.onOpenAudio();
                }
                return;
            }
            if (h.row < 0)   // below the tracks: choose a track to add, starting at this bar
            {
                if (e.y >= owner.contentHeight() - owner.scrollY)
                    owner.showAddTrackMenu (nullptr, snapDown (owner.xToBeat (e.x), Snap::bar, song.beatsPerBar()));
                return;
            }
            const auto beat = snapDown (owner.xToBeat (e.x), owner.snap == Snap::off ? Snap::bar : owner.snap, song.beatsPerBar());
            const auto trackId = song.tracks[static_cast<size_t> (h.row)].id;
            if (song.tracks[static_cast<size_t> (h.row)].contentLock)
            {
                // Lock to content (ADR-0072): the track places its own pattern or audio file.
                auto before = song;
                if (const auto locked = model::arrangements::lockedContent (song, trackId))
                {
                    auto clip = *locked;
                    if (clip.kind == model::ClipKind::audio && clip.lengthBeats <= 0.0)
                        clip.lengthBeats = std::max (0.25, song.beatsForSeconds (beat, sourceSeconds (clip)));
                    clip.id = song.newId();
                    clip.startBeat = beat;
                    song.findTrack (trackId)->clips.push_back (clip);
                    owner.studio.checkpointFrom (std::move (before));
                    owner.studio.changed();
                    owner.studio.selectClip (clip.id);
                    return;
                }
                // Nothing to lock to yet (the song is unchanged): place the selected pattern as usual.
            }
            if (owner.studio.selectedPattern() == model::invalidId)
                return;
            owner.studio.checkpoint();
            const auto id = song.addPatternClip (trackId, owner.studio.selectedPattern(), beat);
            owner.studio.selectClip (id);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                owner.zoomBy (w.deltaY > 0 ? 1.15 : 1.0 / 1.15, owner.xToBeat (e.x));
                return;
            }
            if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
            {
                const auto delta = std::abs (w.deltaX) > 0.0f ? w.deltaX : w.deltaY;
                owner.hScroll.setCurrentRangeStart (owner.hScroll.getCurrentRangeStart() - delta * owner.visibleBeats() * 0.5);
                return;
            }
            owner.vScroll.setCurrentRangeStart (owner.vScroll.getCurrentRangeStart() - w.deltaY * 120.0);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (owner.studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
                return true;
            const auto cmd = juce::ModifierKeys::commandModifier;
            const auto mods = key.getModifiers();
            if (key == juce::KeyPress (juce::KeyPress::deleteKey, juce::ModifierKeys::shiftModifier, 0)
                || key == juce::KeyPress (juce::KeyPress::backspaceKey, juce::ModifierKeys::shiftModifier, 0))
                return owner.deleteSelection (true);
            if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && deleteSelectedPoints())
                return true;
            if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
                return owner.deleteSelection();
            if (! mods.isAnyModifierKeyDown() && key.getKeyCode() >= '1' && key.getKeyCode() <= '5')
            {
                owner.setTool (static_cast<Tool> (key.getKeyCode() - '1'));
                return true;
            }
            if (key == juce::KeyPress::escapeKey)
            {
                owner.clearRange();
                owner.setSelection ({});
                return true;
            }
            if (const auto action = owner.studio.keyAction (keys::Scope::arrangement, key))
            {
                using A = keys::Action;
                switch (*action)
                {
                    case A::selectAll:  owner.selectAllClips(); return true;
                    case A::duplicate:  return owner.duplicateSelection();
                    case A::toolDraw:
                    case A::toolPaint:  owner.setTool (Tool::pen); return true;
                    case A::toolDelete: owner.setTool (Tool::eraser); return true;
                    case A::toolMute:   owner.setTool (Tool::mute); return true;
                    case A::toolSlice:  owner.setTool (Tool::razor); return true;
                    case A::toolSelect: owner.setTool (Tool::range); return true;
                    case A::toolZoom:   owner.setTool (Tool::zoom); return true;
                    case A::groupTracks:   owner.groupTracks(); return true;
                    case A::ungroupTracks: owner.ungroupTracks(); return true;
                    case A::groupClips:   return owner.groupSelection();
                    case A::ungroupClips: return owner.ungroupSelection();
                    case A::consolidate:          owner.consolidateSelection (false); return true;
                    case A::consolidateFromStart: owner.consolidateSelection (true); return true;
                    case A::mergeMidiClips:       owner.mergeMidiSelection(); return true;
                    default: break;
                }
            }
            if (key == juce::KeyPress ('s'))
                return owner.range.valid() ? owner.splitRangeEdges() : owner.splitAtPlayhead();
            if (key == juce::KeyPress ('c', cmd, 0))      return owner.copySelection();
            if (key == juce::KeyPress ('x', cmd, 0))      return owner.cutSelection();
            if (key == juce::KeyPress ('v', cmd, 0))      return owner.pasteAtPlayhead();
            if (key.getKeyCode() == juce::KeyPress::leftKey || key.getKeyCode() == juce::KeyPress::rightKey)
            {
                if (mods.isAltDown() || mods.isShiftDown())
                    return false;
                return owner.nudge (key.getKeyCode() == juce::KeyPress::leftKey ? -1 : 1, mods.isCommandDown());
            }
            return false;
        }

    private:
        enum class Mode { move, resize, resizeLeft, loopResize, slip, gain, fadeIn, fadeOut };

        struct ToolDrag
        {
            enum Kind { none, range, pen, erase } kind = none;
            int anchorRow = -1;
            double anchorBeat = 0.0, currentBeat = 0.0;
            bool erasedAny = false;
        };
        ToolDrag toolDrag;
        std::vector<std::pair<model::Id, double>> groupStarts;   // clip -> start when a group drag began

        bool inRange (const juce::MouseEvent& e) const
        {
            if (! owner.range.valid())
                return false;
            const auto row = owner.trackAtY (e.y);
            if (row < 0)
                return false;
            const auto& song = owner.studio.project();
            const auto id = song.tracks[static_cast<size_t> (row)].id;
            const auto beat = owner.xToBeat (e.x);
            return std::find (owner.range.tracks.begin(), owner.range.tracks.end(), id) != owner.range.tracks.end()
                && beat >= owner.range.fromBeat && beat < owner.range.toBeat;
        }

        void toolMouseDrag (const juce::MouseEvent& e)
        {
            auto& song = owner.studio.project();
            const auto bpb = song.beatsPerBar();
            if (toolDrag.kind == ToolDrag::range)
            {
                const auto beat = e.mods.isAltDown() ? std::max (0.0, owner.xToBeat (e.x)) : snapBeat (owner.xToBeat (e.x), owner.snap, bpb);
                auto row = owner.trackAtY (std::clamp (e.y, 0, getHeight() - 1));
                if (row < 0)
                    row = e.y < 0 ? 0 : static_cast<int> (song.tracks.size()) - 1;
                owner.range.fromBeat = std::max (0.0, std::min (toolDrag.anchorBeat, beat));
                owner.range.toBeat = std::max (toolDrag.anchorBeat, beat);
                owner.range.tracks = model::editing::tracksBetween (song, toolDrag.anchorRow, row);
                owner.ruler->repaint();
                owner.videoLane->repaint();
                if (owner.chordLane != nullptr) owner.chordLane->repaint();
                repaint();
            }
            else if (toolDrag.kind == ToolDrag::pen)
            {
                const auto step = snapBeats (owner.snap == Snap::off ? Snap::beat : owner.snap, bpb);
                toolDrag.currentBeat = std::max (toolDrag.anchorBeat + step, snapBeat (owner.xToBeat (e.x), owner.snap == Snap::off ? Snap::beat : owner.snap, bpb));
                repaint();
            }
            else if (toolDrag.kind == ToolDrag::erase)
            {
                if (const auto h = hitTest (e.getPosition()); h.clipId != model::invalidId)
                    eraseClip (h.clipId);
            }
        }

        void eraseClip (model::Id clipId)
        {
            auto& song = owner.studio.project();
            const auto* clip = song.findClip (clipId);
            if (clip == nullptr || clip->takeGroup != model::invalidId)
                return;
            if (! toolDrag.erasedAny)
                owner.studio.checkpoint();   // one undo step for the whole stroke
            toolDrag.erasedAny = true;
            model::editing::removeClips (song, model::arrangements::withGroups (song, { clipId }), owner.ripple);   // a group goes together
            owner.setSelection ({});
            owner.studio.selectClip (model::invalidId);
            owner.studio.changed();
        }

        void finishPen (const juce::MouseEvent&)
        {
            auto& song = owner.studio.project();
            if (toolDrag.anchorRow < 0 || toolDrag.anchorRow >= static_cast<int> (song.tracks.size()))
                return;
            const auto length = std::clamp (toolDrag.currentBeat - toolDrag.anchorBeat, 0.25, 64.0 * song.beatsPerBar());
            owner.studio.checkpoint();
            const auto patternId = song.addPattern ("Clip " + std::to_string (song.patterns.size() + 1));
            if (auto* pattern = song.findPattern (patternId))
                pattern->lengthSteps = std::clamp (static_cast<int> (std::lround (length / model::beatsPerStep)), 1, model::maxPatternSteps);
            const auto clipId = song.addPatternClip (song.tracks[static_cast<size_t> (toolDrag.anchorRow)].id, patternId, toolDrag.anchorBeat);
            if (auto* c = song.findClip (clipId))
                c->lengthBeats = length;
            owner.studio.changed();
            owner.studio.selectPattern (patternId);
            owner.studio.selectClip (clipId);
            owner.setSelection ({ clipId });
        }

        void showRangeMenu()
        {
            juce::PopupMenu m;
            m.addItem (1, "Loop this range");
            m.addItem (2, "Punch record in this range");
            m.addSeparator();
            m.addItem (3, "Split at the range edges", true, false);
            m.addItem (4, "Copy");
            m.addItem (5, "Cut");
            m.addItem (6, "Delete (leave a gap)");
            m.addItem (7, "Ripple delete (close the gap)");
            m.addSeparator();
            m.addItem (8, "Clear range");
            juce::Component::SafePointer<Lanes> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options(), [safe] (int r)
            {
                if (safe == nullptr)
                    return;
                auto& o = safe->owner;
                switch (r)
                {
                    case 1: o.rangeToLoop (false); break;
                    case 2: o.rangeToLoop (true); break;
                    case 3: o.splitRangeEdges(); break;
                    case 4: o.copySelection(); break;
                    case 5: o.cutSelection(); break;
                    case 6: o.deleteSelection (std::optional<bool> (false)); break;
                    case 7: o.deleteSelection (true); break;
                    case 8: o.clearRange(); break;
                    default: break;
                }
            });
        }

        void duplicate (model::Id clipId)
        {
            auto& song = owner.studio.project();
            model::Track* owning = nullptr;
            if (auto* clip = song.findClip (clipId, &owning))
            {
                owner.studio.checkpoint();
                auto copy = *clip;
                copy.id = song.newId();
                copy.group = model::invalidId;   // one clip copied alone joins no group
                copy.startBeat = clip->startBeat + clip->lengthBeats;
                owning->clips.push_back (copy);
                owner.studio.changed();
                owner.studio.selectClip (copy.id);
            }
        }

        void showFadeMenu (model::Id clipId, bool isFadeIn)
        {
            auto& song = owner.studio.project();
            auto* clip = song.findClip (clipId);
            if (clip == nullptr || clip->kind != model::ClipKind::audio)
                return;
            juce::PopupMenu m;
            m.addSectionHeader (isFadeIn ? "Fade-in shape" : "Fade-out shape");
            const std::array shapes { model::FadeShape::linear, model::FadeShape::fast, model::FadeShape::slow, model::FadeShape::sCurve };
            const std::array shapeNames { "Linear", "Fast", "Slow", "S-curve" };
            const auto current = isFadeIn ? clip->fadeInShape : clip->fadeOutShape;
            for (size_t i = 0; i < shapes.size(); ++i)
                m.addItem (10 + static_cast<int> (i), shapeNames[i], true, current == shapes[i]);
            m.addSeparator();
            const bool hasFade = isFadeIn ? clip->fadeInBeats > 0.0 : clip->fadeOutBeats > 0.0;
            m.addItem (20, isFadeIn ? "Remove fade-in" : "Remove fade-out", hasFade);
            juce::Component::SafePointer<Lanes> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options(), [safe, clipId, isFadeIn] (int r)
            {
                if (safe == nullptr || r == 0)
                    return;
                auto& s = safe->owner.studio.project();
                auto* c = s.findClip (clipId);
                if (c == nullptr)
                    return;
                safe->owner.studio.checkpoint();
                if (r >= 10 && r < 14)
                {
                    const auto shape = static_cast<model::FadeShape> (r - 10);
                    if (isFadeIn) c->fadeInShape = shape;
                    else c->fadeOutShape = shape;
                }
                else if (r == 20)
                {
                    if (isFadeIn) c->fadeInBeats = 0.0;
                    else c->fadeOutBeats = 0.0;
                }
                safe->owner.studio.changed();
            });
        }

        void showClipMenu (model::Id clipId)
        {
            auto& song = owner.studio.project();
            auto* clip = song.findClip (clipId);
            if (clip == nullptr)
                return;
            juce::PopupMenu m;
            if (clip->takeGroup != model::invalidId)
                m.addItem (9, "Open takes (comp)");
            if (clip->kind == model::ClipKind::pattern)
            {
                m.addItem (1, "Open pattern");
                m.addItem (16, "Rename pattern...");
                m.addItem (4, "Make unique (copy pattern)");
            }
            if (clip->kind == model::ClipKind::pattern && clip->takeGroup == model::invalidId)
                m.addItem (11, "Split pattern by channel");
            if (clip->kind == model::ClipKind::automation)
            {
                m.addItem (30, "Edit curve...");
                m.addItem (31, "Make unique (copy curve)", model::autoclips::uses (song, clip->automationId) > 1);
            }
            const auto playhead = owner.studio.playhead();
            m.addItem (5, "Split at playhead", playhead > clip->startBeat && playhead < clip->endBeat(), false);
            m.addItem (2, "Duplicate", true, false);
            m.addItem (6, "Copy");
            m.addItem (7, "Cut");
            if (clip->kind == model::ClipKind::audio && clip->takeGroup == model::invalidId)
                m.addItem (10, "Edit audio...");
            if (clip->kind == model::ClipKind::audio)
            {
                m.addItem (17, "Open in Mr Vocal PitchTune...");
                m.addItem (18, "Harmony Builder...");
                // Non-destructive Per-Item (Clip) FX submenu (P2-2, ADR-0176)
                {
                    juce::PopupMenu clipFxMenu;
                    for (const auto& fx : clip->effects)
                    {
                        const auto t = dsp::effectTypeFromString (fx.type);
                        const auto* retired = model::retiredNativeEffectDisplayName (fx.type);
                        const juce::String name = t ? juce::String (dsp::displayName (*t))
                                                : retired != nullptr ? juce::String (retired)
                                                                     : juce::String (fx.type);
                        juce::PopupMenu itemMenu;
                        const auto fxId = fx.id;
                        itemMenu.addItem ("Open editor...", [this, fxId] { EffectEditor::open (owner.studio, fxId, *this); });
                        itemMenu.addItem (fx.bypassed ? "Enable" : "Bypass", [this, fxId]
                        {
                            owner.studio.checkpoint();
                            if (auto* e = owner.studio.project().findEffect (fxId))
                                e->bypassed = ! e->bypassed;
                            owner.studio.changed();
                        });
                        itemMenu.addItem ("Remove", [this, clipId, fxId]
                        {
                            owner.studio.checkpoint();
                            owner.studio.project().removeClipEffect (clipId, fxId);
                            owner.studio.changed();
                        });
                        clipFxMenu.addSubMenu (name + (fx.bypassed ? " (bypassed)" : ""), itemMenu);
                    }
                    if (! clip->effects.empty())
                        clipFxMenu.addSeparator();

                    juce::PopupMenu addFx;
                    for (const auto type : dsp::allEffectTypes)
                    {
                        const std::string typeId = dsp::toString (type);
                        addFx.addItem (dsp::displayName (type),
                                       static_cast<int> (clip->effects.size()) < model::Clip::maxClipEffects, false,
                                       [this, clipId, typeId]
                                       {
                                           owner.studio.checkpoint();
                                           const auto fxId = owner.studio.project().addClipEffect (clipId, typeId);
                                           owner.studio.changed();
                                           if (fxId != model::invalidId)
                                               EffectEditor::open (owner.studio, fxId, *this);
                                       });
                    }
                    clipFxMenu.addSubMenu ("Add Clip FX", addFx);

                    juce::PopupMenu tailMenu;
                    for (const double sec : { 0.0, 1.0, 2.0, 4.0, 8.0 })
                    {
                        const bool sel = std::abs (clip->fxTailSeconds - sec) < 0.05;
                        tailMenu.addItem (juce::String (static_cast<int> (sec)) + " s", true, sel,
                                          [this, clipId, sec]
                                          {
                                              owner.studio.checkpoint();
                                              if (auto* c = owner.studio.project().findClip (clipId))
                                                  c->fxTailSeconds = sec;
                                              owner.studio.changed();
                                          });
                    }
                    clipFxMenu.addSubMenu ("FX tail length", tailMenu);

                    const juce::String fxLabel = clip->effects.empty()
                                                     ? "Clip FX"
                                                     : ("Clip FX (" + juce::String (static_cast<int> (clip->effects.size())) + ")");
                    m.addSubMenu (fxLabel, clipFxMenu);
                }
            }
            if (clip->kind == model::ClipKind::audio)
            {
                juce::PopupMenu gain;
                const auto currentDb = juce::roundToInt (juce::Decibels::gainToDecibels (clip->gain, -100.0f));
                for (const int db : { 6, 3, 0, -3, -6, -12 })
                    gain.addItem (100 + db + 50, (db > 0 ? "+" : "") + juce::String (db) + " dB", true, currentDb == db);
                m.addSubMenu ("Clip gain", gain);
                {
                    // The Audio tab's Normalize, over the whole clip or every selected one (ADR-0224).
                    juce::PopupMenu normalize;
                    normalize.addSectionHeader ("Loudest peak becomes");
                    for (const int db : { 0, -1, -3, -6, -12 })
                        normalize.addItem (normalizeIds - db, juce::String (db) + " dB" + (db == -1 ? "  (safe for most uses)" : ""));
                    m.addSubMenu ("Normalize", normalize, clip->takeGroup == model::invalidId);
                }
                m.addItem (8, "Remove fades", clip->fadeInBeats > 0.0 || clip->fadeOutBeats > 0.0);
                juce::PopupMenu inShape, outShape;
                const std::array shapes { model::FadeShape::linear, model::FadeShape::fast, model::FadeShape::slow, model::FadeShape::sCurve };
                const std::array shapeNames { "Linear", "Fast", "Slow", "S-curve" };
                for (size_t i = 0; i < shapes.size(); ++i)
                {
                    inShape.addItem (400 + static_cast<int> (i), shapeNames[i], true, clip->fadeInShape == shapes[i]);
                    outShape.addItem (410 + static_cast<int> (i), shapeNames[i], true, clip->fadeOutShape == shapes[i]);
                }
                m.addSubMenu ("Fade-in shape", inShape);
                m.addSubMenu ("Fade-out shape", outShape);
                m.addItem (420, "Loop file", clip->takeGroup == model::invalidId, clip->loop);
                m.addItem (421, "Crossfade overlaps", true, clip->crossfade);
            }
            {
                juce::PopupMenu colours;
                colours.addItem (300, "Default", true, clip->colour == 0);
                for (int i = 0; i < 8; ++i)
                    colours.addColouredItem (301 + i, "Colour " + juce::String (i + 1), juce::Colour (model::paletteColour (i)),
                                             true, clip->colour == model::paletteColour (i));
                m.addSubMenu ("Clip colour", colours, clip->takeGroup == model::invalidId);
            }
            m.addSeparator();
            const auto groupKey = [this] (keys::Action a)
            {
                const auto k = keys::keyFor (owner.studio.keyLayout(), keys::Scope::arrangement, a);
                return k.isEmpty() ? juce::String() : " (" + k + ")";
            };
            m.addItem (12, "Group clips" + groupKey (keys::Action::groupClips),
                       owner.clipSelection.size() >= 2 && clip->takeGroup == model::invalidId);
            m.addItem (13, "Ungroup" + groupKey (keys::Action::ungroupClips), clip->group != model::invalidId);
            {
                // Clip launcher (ADR-0086): the clip into a slot of its own track.
                const auto* track = owner.studio.project().findTrack (ownerTrackOf (clipId));
                juce::PopupMenu slots;
                for (int i = 0; i < model::launch::slotCount; ++i)
                {
                    const bool taken = track != nullptr && track->launchSlots.count (i) > 0;
                    slots.addItem (40 + i, "Slot " + juce::String (i + 1) + (taken ? " (replace)" : ""));
                }
                m.addSubMenu ("Put in launcher slot", slots, model::launch::canHold (song, *clip));
            }
            const bool canConsolidate = clip->takeGroup == model::invalidId && clip->kind != model::ClipKind::automation;
            const auto mergeSelection = owner.isClipSelected (clipId) ? owner.clipSelection : std::vector<model::Id> { clipId };
            const auto mergePreview = model::planClipMerge (song, model::ClipMergeRequest { mergeSelection });
            const bool canMergeMidi = mergeSelection.size() >= 2 && mergePreview.valid;
            m.addItem (19, "Merge MIDI Clips..." + groupKey (keys::Action::mergeMidiClips),
                       canMergeMidi || mergeSelection.size() >= 2);
            m.addItem (14, "Consolidate to audio" + groupKey (keys::Action::consolidate), canConsolidate);
            m.addItem (15, "Consolidate to audio from the song start", canConsolidate);
            m.addSeparator();
            m.addItem (3, "Delete");
            m.showMenuAsync (juce::PopupMenu::Options(), [this, clipId] (int r)
            {
                auto& s = owner.studio.project();
                auto* c = s.findClip (clipId);
                if (c == nullptr)
                    return;
                if (r == 9)
                {
                    if (owner.onOpenTakes) owner.onOpenTakes();
                }
                else if (r == 30)
                {
                    const auto row = owner.studio.project().trackIndex (ownerTrackOf (clipId));
                    if (row >= 0)
                        AutomationClipEditor::open (owner.studio, *this, clipBounds (*c, row).toNearestInt(), clipId);
                }
                else if (r == 31)
                    owner.studio.makeAutomationClipUnique (clipId);
                else if (r >= normalizeIds && r <= normalizeIds + 12)
                    (void) owner.studio.normalizeClips (owner.isClipSelected (clipId) ? owner.selectedClips() : std::vector<model::Id> { clipId },
                                                        static_cast<float> (normalizeIds - r));
                else if (r >= 40 && r < 40 + model::launch::slotCount)
                    owner.studio.putClipInSlot (clipId, r - 40);
                else if (r == 11)
                    owner.studio.splitPatternByChannel (c->patternId);
                else if (r == 16)
                    askToRenamePattern (owner.studio, c->patternId);
                else if (r == 12)
                    owner.groupSelection();
                else if (r == 13)
                {
                    if (! owner.isClipSelected (clipId))
                        owner.setSelection ({ clipId });
                    owner.ungroupSelection();
                }
                else if (r == 14 || r == 15)
                {
                    if (! owner.isClipSelected (clipId))
                        owner.setSelection ({ clipId });
                    owner.consolidateSelection (r == 15);
                }
                else if (r == 19)
                {
                    if (! owner.isClipSelected (clipId))
                        owner.setSelection ({ clipId });
                    owner.mergeMidiSelection();
                }
                else if (r == 10)
                {
                    owner.studio.selectClip (clipId);
                    if (owner.onOpenAudio) owner.onOpenAudio();
                }
                else if (r == 17)
                {
                    owner.studio.selectClip (clipId);
                    if (owner.studio.onOpenVocalPitchEditor)
                        owner.studio.onOpenVocalPitchEditor (clipId, model::invalidId);
                }
                else if (r == 18)
                {
                    owner.studio.selectClip (clipId);
                    if (owner.studio.onOpenVocalHarmonyBuilder)
                        owner.studio.onOpenVocalHarmonyBuilder (clipId);
                }
                else if (r == 5)
                {
                    owner.studio.selectClip (clipId);
                    owner.splitAtPlayhead();
                }
                else if (r == 6)
                    owner.studio.copyClip (clipId);
                else if (r == 7)
                {
                    owner.studio.copyClip (clipId);
                    owner.studio.selectClip (clipId);
                    owner.deleteSelection();
                }
                else if (r >= 300 && r < 430)
                {
                    // Colour applies to the whole selection when this clip is part of it.
                    std::vector<model::Id> targets { clipId };
                    if (r < 400 && owner.isClipSelected (clipId))
                        targets = owner.selectedClips();
                    owner.studio.checkpoint();
                    for (const auto id : targets)
                    {
                        auto* t = s.findClip (id);
                        if (t == nullptr)
                            continue;
                        if (r >= 300 && r < 310)
                            t->colour = r == 300 ? 0u : model::paletteColour (r - 301);
                        else if (r >= 400 && r < 404)
                            t->fadeInShape = static_cast<model::FadeShape> (r - 400);
                        else if (r >= 410 && r < 414)
                            t->fadeOutShape = static_cast<model::FadeShape> (r - 410);
                        else if (r == 420)
                        {
                            t->loop = ! t->loop;
                            if (! t->loop)   // back to one pass: the clip ends where the file does
                                t->lengthBeats = std::min (t->lengthBeats, model::editing::maxLengthBeats (s, *t, sourceSeconds (*t)));
                            t->clampFades();
                        }
                        else if (r == 421)
                            t->crossfade = ! t->crossfade;
                    }
                    owner.studio.changed();
                }
                else if (r == 8 || (r >= 100 && r < 200))
                {
                    owner.studio.checkpoint();
                    if (r == 8)
                        c->fadeInBeats = c->fadeOutBeats = 0.0;
                    else
                        c->gain = juce::Decibels::decibelsToGain (static_cast<float> (r - 150));
                    owner.studio.changed();
                }
                else if (r == 1 && owner.onOpenPattern)
                    owner.onOpenPattern (c->patternId);
                else if (r == 2)
                    duplicate (clipId);
                else if (r == 3)
                    owner.deleteSelection();
                else if (r == 4)
                {
                    if (const auto* p = s.findPattern (c->patternId))
                    {
                        owner.studio.checkpoint();
                        auto copy = *p;
                        copy.id = s.newId();
                        copy.name = p->name + " (copy)";
                        copy.colour = model::paletteColour (static_cast<int> (s.patterns.size()));
                        const auto newId = copy.id;
                        s.patterns.push_back (std::move (copy));
                        s.findClip (clipId)->patternId = newId;
                        owner.studio.changed();
                        owner.studio.selectPattern (newId);
                    }
                }
            });
        }

        static constexpr int normalizeIds = 500;   // minus the level in dB
        static constexpr int addTrackIds = 5000;   // after the pattern ids (1000 + index)

        void showEmptyMenu (const juce::MouseEvent& e)
        {
            auto& song = owner.studio.project();
            const auto row = owner.trackAtY (e.y);
            const auto beat = snapDown (owner.xToBeat (e.x), Snap::bar, song.beatsPerBar());
            juce::PopupMenu m;
            juce::PopupMenu patterns;
            for (const auto& p : song.patterns)
                patterns.addItem (static_cast<int> (1000 + (&p - song.patterns.data())), juce::String::fromUTF8 (p.name.c_str()));
            m.addSubMenu ("Insert pattern clip", patterns, row >= 0 && ! song.patterns.empty());
            const auto pasteBeat = std::max (0.0, snapBeat (owner.xToBeat (e.x), owner.snap, song.beatsPerBar()));
            m.addItem (4, "Paste here", row >= 0 && owner.studio.canPaste());
            juce::PopupMenu add;
            owner.fillAddTrackMenu (add, addTrackIds);
            m.addSubMenu ("Add track", add);
            m.addItem (3, "Set loop to this bar");
            m.showMenuAsync (juce::PopupMenu::Options(), [this, row, beat, pasteBeat] (int r)
            {
                auto& s = owner.studio.project();
                if (r == 4 && row >= 0 && row < static_cast<int> (s.tracks.size()))
                {
                    owner.studio.pasteClip (s.tracks[static_cast<size_t> (row)].id, pasteBeat);
                    return;
                }
                if (r >= 1000 && row >= 0 && r - 1000 < static_cast<int> (s.patterns.size()))
                {
                    owner.studio.checkpoint();
                    owner.studio.selectClip (s.addPatternClip (s.tracks[static_cast<size_t> (row)].id,
                                                               s.patterns[static_cast<size_t> (r - 1000)].id, beat));
                }
                else if (owner.handleAddTrackChoice (r, addTrackIds, beat))
                    return;
                else if (r == 3)
                {
                    owner.studio.checkpoint();
                    s.loopStartBeat = beat;
                    s.loopEndBeat = beat + s.beatsPerBar();
                    s.loopEnabled = true;
                    owner.studio.changed();
                }
            });
        }

        ArrangementView& owner;
        AutomationDrag laneDrag;
        std::optional<float> copiedValue;           // Copy value on an automation point, as a share of its range
        model::Id selectedLane = model::invalidId;   // automation points selected for moving or deleting
        std::vector<int> selectedPoints;
        juce::Rectangle<float> boxRect;
        Mode mode = Mode::move;
        model::Id dragClipId = model::invalidId;
        double originalStart = 0.0, originalLength = 0.0, grabOffsetBeats = 0.0;
        model::Clip originalClip;   // as it was when the drag began (trims and slips start from it)
        int originalRow = -1;
        bool dragging = false, checkpointTaken = false;
        bool pendingToggle = false, copyOnDrag = false;
        model::Id hoverClipId = model::invalidId;
        int hoverFade = 0;
        bool hoverGain = false;
        juce::Point<float> lastDragPos;
    };

    // =================================================================================
    // =================================================================================
    // The picker panel (ADR-0072): every pattern and audio file in the song. Click a pattern to
    // select it (double-click in a lane places it), drag either into the lanes, right-click to
    // rename, colour, find its clips or remove unused patterns.
    class ArrangementView::Picker final : public juce::Component
    {
    public:
        explicit Picker (ArrangementView& o) : owner (o)
        {
            filter.setSelected (0);
            filter.onChange = [this] (int) { scroll = 0; refresh(); };
            addAndMakeVisible (filter);
        }

        void refresh()
        {
            const auto& song = owner.studio.project();
            items.clear();
            const auto which = filter.getSelected();
            if (which != 2)
                for (const auto& p : song.patterns)
                    items.push_back ({ false, p.id, {}, juce::String::fromUTF8 (p.name.c_str()), juce::Colour (p.colour),
                                       model::arrangements::patternUses (song, p.id) });
            if (which != 1)
                for (const auto& file : model::arrangements::audioFiles (song))
                {
                    int uses = 0;
                    for (const auto& t : song.tracks)
                        for (const auto& c : t.clips)
                            if (c.kind == model::ClipKind::audio && c.audioFile == file)
                                ++uses;
                    items.push_back ({ true, model::invalidId, file,
                                       juce::File (juce::String::fromUTF8 (file.c_str())).getFileNameWithoutExtension(),
                                       colour::textDim, uses });
                }
            scroll = std::clamp (scroll, 0, std::max (0, static_cast<int> (items.size()) * rowHeight - listArea().getHeight()));
            repaint();
        }

        void resized() override
        {
            filter.setBounds (getLocalBounds().removeFromTop (headerHeight).reduced (space::xs, space::xs));
            refresh();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            g.setColour (colour::hairline);
            g.fillRect (getWidth() - 1, 0, 1, getHeight());
            const auto area = listArea();
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (area);
            const auto selectedPattern = owner.studio.selectedPattern();
            if (items.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::label));
                g.drawFittedText (filter.getSelected() == 2 ? "No audio clips in this arrangement" : "No patterns yet",
                                  area.reduced (space::sm), juce::Justification::centredTop, 3);
                return;
            }
            for (size_t i = 0; i < items.size(); ++i)
            {
                const auto& it = items[i];
                const auto row = juce::Rectangle<int> (area.getX(), area.getY() + static_cast<int> (i) * rowHeight - scroll, area.getWidth(), rowHeight);
                if (! row.intersects (area))
                    continue;
                const bool selected = ! it.audio && it.pattern == selectedPattern;
                if (selected)
                {
                    g.setColour (colour::accentSoft);
                    g.fillRect (row);
                }
                else if (static_cast<int> (i) == hover)
                {
                    g.setColour (colour::controlHover);
                    g.fillRect (row);
                }
                auto r = row.reduced (space::sm, 0);
                const auto swatch = r.removeFromLeft (4).withSizeKeepingCentre (4, rowHeight - space::sm).toFloat();
                g.setColour (it.colour);
                g.fillRoundedRectangle (swatch, 2.0f);
                r.removeFromLeft (space::sm);
                g.setFont (font (type::label));
                g.setColour (colour::textFaint);
                const auto count = juce::String (it.uses);
                g.drawText (count, r.removeFromRight (28), juce::Justification::centredRight);
                g.setColour (it.uses == 0 ? colour::textDim : colour::text);
                g.drawText ((it.audio ? "~ " : "") + it.name, r, juce::Justification::centredLeft, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto i = itemAt (e.getPosition());
            if (i != hover)
            {
                hover = i;
                repaint();
            }
            const auto* it = i >= 0 ? &items[static_cast<size_t> (i)] : nullptr;
            setMouseCursor (it != nullptr ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hover = -1;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragStarted = false;
            const auto i = itemAt (e.getPosition());
            if (i < 0)
            {
                if (e.mods.isPopupMenu())
                    showMenu (-1);
                return;
            }
            const auto& it = items[static_cast<size_t> (i)];
            if (! it.audio)
                owner.studio.selectPattern (it.pattern);
            if (e.mods.isPopupMenu())
                showMenu (i);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragStarted || e.mods.isPopupMenu() || e.getDistanceFromDragStart() < 5)
                return;
            const auto i = itemAt (e.getMouseDownPosition());
            if (i < 0)
                return;
            const auto& it = items[static_cast<size_t> (i)];
            if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
            {
                dragStarted = true;
                const auto description = it.audio ? "audio:" + juce::String::fromUTF8 (it.file.c_str())
                                                  : "pattern:" + juce::String (static_cast<juce::int64> (it.pattern));
                container->startDragging (description, this);
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto i = itemAt (e.getPosition());
            if (i >= 0 && ! items[static_cast<size_t> (i)].audio && owner.onOpenPattern)
                owner.onOpenPattern (items[static_cast<size_t> (i)].pattern);
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            const auto maxScroll = std::max (0, static_cast<int> (items.size()) * rowHeight - listArea().getHeight());
            scroll = std::clamp (scroll - juce::roundToInt (w.deltaY * 120.0f), 0, maxScroll);
            repaint();
        }

    private:
        struct Item
        {
            bool audio = false;
            model::Id pattern = model::invalidId;
            std::string file;
            juce::String name;
            juce::Colour colour;
            int uses = 0;
        };

        [[nodiscard]] juce::Rectangle<int> listArea() const { return getLocalBounds().withTrimmedTop (headerHeight).withTrimmedRight (1); }

        [[nodiscard]] int itemAt (juce::Point<int> p) const
        {
            const auto area = listArea();
            if (! area.contains (p))
                return -1;
            const auto i = (p.y - area.getY() + scroll) / rowHeight;
            return i >= 0 && i < static_cast<int> (items.size()) ? i : -1;
        }

        /** Selects the clips that play this item, in the shown arrangement (FL: Shift+C locates). */
        void locate (const Item& it)
        {
            const auto& song = owner.studio.project();
            std::vector<model::Id> ids;
            double first = -1.0;
            for (const auto& t : song.tracks)
                for (const auto& c : t.clips)
                    if (c.takeGroup == model::invalidId
                        && (it.audio ? c.kind == model::ClipKind::audio && c.audioFile == it.file
                                     : c.kind == model::ClipKind::pattern && c.patternId == it.pattern))
                    {
                        ids.push_back (c.id);
                        first = first < 0.0 ? c.startBeat : std::min (first, c.startBeat);
                    }
            owner.setSelection (ids);
            if (first >= 0.0 && (first < owner.viewStart || first > owner.viewStart + owner.visibleBeats()))
            {
                owner.viewStart = std::max (0.0, first - owner.visibleBeats() * 0.1);
                owner.updateScrollBars();
                owner.lanes->repaint();
                owner.ruler->repaint();
            }
            owner.studio.setMessage (juce::String (static_cast<int> (ids.size())) + (ids.size() == 1 ? " clip plays " : " clips play ") + it.name);
        }

        void showMenu (int index)
        {
            juce::PopupMenu m;
            const auto* it = index >= 0 ? &items[static_cast<size_t> (index)] : nullptr;
            if (it != nullptr)
            {
                m.addItem (1, "Select its clips in the arrangement");
                if (! it->audio)
                {
                    m.addItem (2, "Rename...");
                    juce::PopupMenu colours;
                    for (int c = 0; c < 8; ++c)
                        colours.addColouredItem (100 + c, "Colour " + juce::String (c + 1), juce::Colour (model::paletteColour (c)));
                    m.addSubMenu ("Colour", colours);
                    m.addItem (4, "Split by channel");
                }
                m.addSeparator();
            }
            m.addItem (3, "Delete unused patterns");
            const auto item = it != nullptr ? *it : Item {};
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, item] (int r)
            {
                auto& studio = owner.studio;
                auto& song = studio.project();
                if (r == 1)
                    locate (item);
                else if (r == 2)
                    rename (item.pattern);
                else if (r == 4)
                    studio.splitPatternByChannel (item.pattern);
                else if (r >= 100 && r < 108)
                {
                    if (auto* p = song.findPattern (item.pattern))
                    {
                        studio.checkpoint();
                        p->colour = model::paletteColour (r - 100);
                        studio.changed();
                    }
                }
                else if (r == 3)
                {
                    auto before = song;
                    const auto removed = model::arrangements::removeUnusedPatterns (song, studio.selectedPattern());
                    if (removed.empty())
                    {
                        studio.setMessage ("Every pattern is placed in an arrangement: nothing to delete");
                        return;
                    }
                    studio.checkpointFrom (std::move (before));
                    studio.changed();
                    studio.setMessage ("Deleted " + juce::String (static_cast<int> (removed.size()))
                                       + (removed.size() == 1 ? " unused pattern" : " unused patterns") + " (Undo brings them back)");
                }
            });
        }

        void rename (model::Id patternId) { askToRenamePattern (owner.studio, patternId); }

        ArrangementView& owner;
        ui::Segmented filter { { { "All", {}, "Patterns and audio" }, { "Patterns", {}, "Patterns only" }, { "Audio", {}, "Audio clips only" } } };
        std::vector<Item> items;
        int scroll = 0, hover = -1;
        bool dragStarted = false;
        static constexpr int headerHeight = 32;
        static constexpr int rowHeight = 24;
    };

    ArrangementView::ArrangementView (Studio& s) : studio (s)
    {
        picker = std::make_unique<Picker> (*this);
        addChildComponent (*picker);
        songMap = std::make_unique<SongMapStrip> (*this);
        addChildComponent (*songMap);
        ruler = std::make_unique<Ruler> (*this);
        headers = std::make_unique<Headers> (*this);
        lanes = std::make_unique<Lanes> (*this);
        addAndMakeVisible (*ruler);
        addAndMakeVisible (*headers);
        addAndMakeVisible (*lanes);
        {
            auto lane = std::make_unique<VideoLane> (studio, [this] (double beat) { return beatToX (beat); },
                                                     [this] (double x) { return xToBeat (x); });
            lane->onReplace = [this] { if (onReplaceVideo) onReplaceVideo(); };
            lane->onTogglePlayer = [this] { if (onToggleVideoPlayer) onToggleVideoPlayer(); };
            videoLane = std::move (lane);
            addChildComponent (*videoLane);
        }
        {
            auto lane = std::make_unique<ChordLane> (studio, [this] (double beat) { return beatToX (beat); },
                                                     [this] (double x) { return xToBeat (x); },
                                                     [this] { return gridStep(); });
            lane->onOpenChords = [this] { if (onOpenChords) onOpenChords(); };
            chordLane = std::move (lane);
            addChildComponent (*chordLane);
        }
        {
            auto lane = std::make_unique<LyricsLane> (studio, [this] (double beat) { return beatToX (beat); },
                                                      [this] (double x) { return xToBeat (x); },
                                                      [this] { return gridStep(); });
            lyricsLane = std::move (lane);
            addChildComponent (*lyricsLane);
        }
        lyricsButton.setLabel ("Lyrics");
        lyricsButton.setClickingTogglesState (true);
        lyricsButton.onClick = [this] { LyricsLane::setShown (studio, lyricsButton.getToggleState()); };
        addAndMakeVisible (lyricsButton);
        chordsButton.setLabel ("Chords");
        chordsButton.setClickingTogglesState (true);
        chordsButton.onClick = [this] { chords::setLaneShown (studio, chordsButton.getToggleState()); };
        addAndMakeVisible (chordsButton);

        arrangementLabel = juce::String::fromUTF8 (studio.project().arrangementName.c_str());
        arrangementButton.setLabel (arrangementLabel);
        arrangementButton.onClick = [this] { showArrangementMenu(); };
        pickerButton.setClickingTogglesState (false);
        pickerButton.onClick = [this] { togglePicker(); };
        for (auto* b : { &arrangementButton, &pickerButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }
        addTrackButton.setLabel ("Track");
        addTrackButton.onClick = [this] { addTrack(); };
        addTrackButton.setTooltip ("Add a track: audio, an instrument (General MIDI, built-in, plugin or from the rack), MIDI, bus or folder");
        {
            int i = 0;
            for (auto* b : { &smartButton, &rangeButton, &splitButton, &penButton, &eraserButton })
            {
                b->setClickingTogglesState (true);
                b->setRadioGroupId (4711);
                b->onClick = [this, i] { setTool (static_cast<Tool> (i)); };
                ++i;
            }
            smartButton.setToggleState (true, juce::dontSendNotification);
        }
        rippleButton.setClickingTogglesState (true);
        rippleButton.onClick = [this] { setRipple (rippleButton.getToggleState()); };
        automationButton.setLabel ("Automation");
        automationButton.onClick = [this] { showAutomationMenu(); };
        zoomInButton.onClick = [this] { zoomBy (1.25, viewStart + visibleBeats() * 0.5); };
        zoomOutButton.onClick = [this] { zoomBy (0.8, viewStart + visibleBeats() * 0.5); };
        followButton.setClickingTogglesState (true);
        followButton.setToggleState (true, juce::dontSendNotification);
        for (auto* b : { &addTrackButton, &automationButton, &smartButton, &rangeButton, &splitButton, &penButton, &eraserButton, &rippleButton,
                         &zoomInButton, &zoomOutButton, &followButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }

        fillSnapMenu (snapBox);
        snapBox.setSelectedId (menuFromSnap (snap), juce::dontSendNotification);
        snapBox.onChange = [this] { snap = snapFromMenu (snapBox.getSelectedId()); };
        snapBox.setTooltip ("Grid snap. Hold Shift while dragging to move freely.");
        addAndMakeVisible (snapBox);

        for (auto* sb : { &hScroll, &vScroll })
        {
            sb->setAutoHide (false);
            sb->addListener (this);
            addAndMakeVisible (*sb);
        }

        studio.addListener (this);
        headers->rebuild();
        startTimerHz (40);
    }

    ArrangementView::~ArrangementView()
    {
        studio.removeListener (this);
    }

    void ArrangementView::addTrack()
    {
        showAddTrackMenu (&addTrackButton, 0.0);
    }

    void ArrangementView::fillAddTrackMenu (juce::PopupMenu& m, int firstId)
    {
        juce::PopupMenu instruments;
        instrumentpicker::addItems (instruments, studio, firstId + 100, true);
        m.addItem (firstId + 0, "Audio track");
        m.addSubMenu ("Instrument track", instruments);
        m.addItem (firstId + 4, "Record track (armed, takes always land here)");
        m.addSeparator();
        m.addItem (firstId + 1, "Empty MIDI track");
        m.addItem (firstId + 2, "Bus");
        m.addItem (firstId + 3, "Folder");
    }

    bool ArrangementView::handleAddTrackChoice (int r, int firstId, double atBeat)
    {
        if (r >= firstId && r <= firstId + 3)
        {
            addTrackOfKind (static_cast<model::TrackKind> (r - firstId));
            return true;
        }
        if (r == firstId + 4)
        {
            addRecordTrack();
            return true;
        }
        const auto spec = instrumentpicker::specFor (r, studio, firstId + 100, true);
        if (spec.isEmpty())
            return false;
        juce::Component::SafePointer<ArrangementView> safe (this);
        instrumentpicker::resolve (spec, [safe, atBeat] (const juce::String& resolved)
        {
            if (safe != nullptr)
                safe->addInstrumentTrack (resolved, atBeat);
        });
        return true;
    }

    void ArrangementView::showAddTrackMenu (juce::Component* target, double atBeat)
    {
        constexpr int firstId = 1;
        juce::PopupMenu m;
        fillAddTrackMenu (m, firstId);
        auto options = juce::PopupMenu::Options();
        if (target != nullptr)
            options = options.withTargetComponent (target);
        juce::Component::SafePointer<ArrangementView> safe (this);
        m.showMenuAsync (options, [safe, atBeat] (int r)
        {
            if (safe != nullptr && r != 0)
                (void) safe->handleAddTrackChoice (r, firstId, atBeat);
        });
    }

    model::Id ArrangementView::addInstrumentTrack (const juce::String& spec, double atBeat)
    {
        auto& song = studio.project();
        studio.checkpoint();
        const auto instrument = instrumentpicker::addFromSpec (studio, spec);
        if (instrument == model::invalidId)
        {
            studio.setMessage ("Could not add that instrument");
            return model::invalidId;
        }
        const auto id = model::routing::addInstrumentTrack (song, instrument, std::max (0.0, atBeat));
        placeAfterSelection (id);
        studio.changed();
        studio.selectTrack (id);
        studio.selectInstrument (instrument);
        if (const auto* t = song.findTrack (id); t != nullptr && ! t->clips.empty())
        {
            studio.selectPattern (t->clips.front().patternId);
            studio.selectClip (t->clips.front().id);
        }
        if (const auto* inst = song.findInstrument (instrument))
            studio.setMessage ("Added the " + juce::String::fromUTF8 (inst->name.c_str())
                               + " track. Double-click its clip to write notes; drag the clip's edge to make it longer.");
        return id;
    }

    void ArrangementView::placeAfterSelection (model::Id id)
    {
        auto& song = studio.project();
        const auto* added = song.findTrack (id);
        if (added == nullptr)
            return;
        const auto kind = added->kind;
        if (const auto sel = song.trackIndex (studio.selectedTrack()); sel >= 0 && song.tracks[static_cast<size_t> (sel)].id != id)
        {
            const auto& selected = song.tracks[static_cast<size_t> (sel)];
            song.findTrack (id)->folder = selected.kind == model::TrackKind::folder && ! selected.collapsed && kind != model::TrackKind::folder
                                              ? selected.id : selected.folder;
            song.moveTrackBlock (id, song.blockEnd (sel));
        }
    }

    bool ArrangementView::splitAtPlayhead()
    {
        auto& song = studio.project();
        const auto beat = studio.playhead();
        const auto before = song;
        bool split = false;
        if (studio.selectedClip() != model::invalidId)
        {
            const auto selected = studio.selectedClip();
            // Clips linked by a track group that links edits are cut at the same beat (ADR-0090).
            const auto linked = model::groups::withLinkedEdits (song, { selected });
            model::Id selectedRight = model::invalidId;
            for (const auto id : linked)
                if (const auto right = song.splitClip (id, beat); right != model::invalidId)
                {
                    split = true;
                    if (id == selected)
                        selectedRight = right;
                }
            if (split)
            {
                studio.checkpointFrom (before);
                if (selectedRight != model::invalidId)
                    studio.selectClip (selectedRight);
            }
        }
        else if (studio.selectedTrack() != model::invalidId)
        {
            int cuts = 0;
            for (const auto id : model::groups::linkedEditTracks (song, studio.selectedTrack()))
                cuts += song.splitTrackAt (id, beat);
            if (cuts > 0)
            {
                split = true;
                studio.checkpointFrom (before);
            }
        }
        if (! split)
            studio.setMessage ("Nothing to split: put the playhead inside the selected clip");
        return split;
    }

    void ArrangementView::dropTrackAtRow (model::Id trackId, int gap)
    {
        auto& song = studio.project();
        const auto from = song.trackIndex (trackId);
        if (from < 0)
            return;
        const auto& rows = shownTracks();
        const auto target = gap < static_cast<int> (rows.size()) ? rows[static_cast<size_t> (gap)] : static_cast<int> (song.tracks.size());
        const auto end = song.blockEnd (from);

        // The folder it lands in: under an open folder's own row it goes in; otherwise it
        // joins the folder of the row above (a collapsed folder above: at that folder's level).
        model::Id folder = model::invalidId;
        if (gap > 0)
        {
            const auto& above = song.tracks[static_cast<size_t> (rows[static_cast<size_t> (gap - 1)])];
            folder = above.kind == model::TrackKind::folder && ! above.collapsed ? above.id : above.folder;
            if (above.id == trackId || song.isInside (above, trackId))
                folder = song.findTrack (trackId)->folder;   // dropped on its own block: level unchanged
        }

        if (target >= from && target <= end)   // stays where it is: only the folder may change
        {
            if (folder != song.findTrack (trackId)->folder)
            {
                studio.checkpoint();
                song.findTrack (trackId)->folder = folder;
                studio.changed();
            }
            return;
        }

        studio.checkpoint();
        auto* t = song.findTrack (trackId);
        t->folder = folder;
        const auto blockLength = end - from;
        auto at = target;
        if (gap > 0)
        {
            const auto aboveIndex = rows[static_cast<size_t> (gap - 1)];
            const auto& above = song.tracks[static_cast<size_t> (aboveIndex)];
            if (above.kind == model::TrackKind::folder && above.collapsed)
                at = song.blockEnd (aboveIndex);
        }
        if (at > from)
            at -= blockLength;
        song.moveTrackBlock (trackId, at);
        studio.changed();
    }

    void ArrangementView::pickTrack (model::Id id, bool add)
    {
        if (! add)
            pickedTracks = { id };
        else if (const auto it = std::find (pickedTracks.begin(), pickedTracks.end(), id); it != pickedTracks.end())
            pickedTracks.erase (it);
        else
        {
            // The first Ctrl-click keeps the track selected before it.
            if (pickedTracks.empty() && studio.selectedTrack() != model::invalidId && studio.selectedTrack() != id)
                pickedTracks.push_back (studio.selectedTrack());
            pickedTracks.push_back (id);
        }
        headers->repaint();
        for (auto* c : headers->getChildren())
            c->repaint();
    }

    bool ArrangementView::isTrackPicked (model::Id id) const
    {
        return pickedTracks.size() > 1 && std::find (pickedTracks.begin(), pickedTracks.end(), id) != pickedTracks.end();
    }

    std::vector<model::Id> ArrangementView::tracksToGroup() const
    {
        const auto& song = studio.project();
        std::vector<model::Id> out;
        const auto add = [&out, &song] (model::Id id)
        {
            const auto* t = song.findTrack (id);
            if (t != nullptr && (t->kind == model::TrackKind::audio || t->kind == model::TrackKind::midi)
                && std::find (out.begin(), out.end(), id) == out.end())
                out.push_back (id);
        };
        if (pickedTracks.size() > 1)
            for (const auto id : pickedTracks)
                add (id);
        else
        {
            add (studio.selectedTrack());
            for (const auto clip : clipSelection)
                for (const auto& t : song.tracks)
                    if (std::any_of (t.clips.begin(), t.clips.end(), [clip] (const model::Clip& c) { return c.id == clip; }))
                        add (t.id);
        }
        return out;
    }

    void ArrangementView::groupTracks()
    {
        GroupDialog::show (studio, tracksToGroup());
        pickedTracks.clear();
        headers->repaint();
    }

    void ArrangementView::ungroupTracks()
    {
        const auto& song = studio.project();
        const auto groupId = model::groups::groupOf (song, studio.selectedTrack());
        const auto* group = model::groups::find (song, groupId);
        if (group == nullptr)
        {
            studio.setMessage ("Select a track in a group to ungroup it.");
            return;
        }
        const auto name = juce::String::fromUTF8 (group->name.c_str());
        auto apply = [this, groupId, name] (bool removeBus)
        {
            studio.checkpoint();
            (void) model::groups::ungroup (studio.project(), groupId, removeBus);
            studio.changed();
            studio.setMessage ("Ungrouped " + name + (removeBus ? ": its bus and its effects are gone, the tracks play where it played."
                                                                : ": its bus stays as a plain bus."));
        };
        if (group->bus <= 0)
        {
            apply (false);
            return;
        }
        // The bus may carry effects: ask before deleting it.
        juce::Component::SafePointer<ArrangementView> safe (this);
        juce::PopupMenu ask;
        ask.addSectionHeader ("Ungroup " + name);
        ask.addItem (1, "Ungroup and delete the bus (its effects go too)");
        ask.addItem (2, "Ungroup and keep the bus");
        ask.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addTrackButton), [safe, apply] (int r)
        {
            if (safe != nullptr && r > 0)
                apply (r == 1);
        });
    }

    void ArrangementView::addRecordTrack()
    {
        auto& song = studio.project();
        studio.checkpoint();
        for (auto& t : song.tracks)
            t.armed = false;   // one armed track at a time
        const auto id = model::routing::addRecordTrack (song);
        placeAfterSelection (id);
        studio.changed();
        studio.selectTrack (id);
        studio.setMessage ("Record track added, armed and hearing its input while armed. Sound is recorded onto it whichever track is selected.");
    }

    void ArrangementView::addTrackOfKind (model::TrackKind kind)
    {
        auto& song = studio.project();
        studio.checkpoint();
        int busChannel = -1;
        if (kind == model::TrackKind::bus)
        {
            if (static_cast<int> (song.mixer.size()) >= model::Project::maxMixerChannels)
            {
                studio.setMessage ("The mixer is full, so there is no room for another bus");
                return;
            }
            model::MixerChannel bus;
            bus.name = "Bus " + std::to_string (song.mixer.size());
            song.mixer.push_back (bus);
            busChannel = static_cast<int> (song.mixer.size()) - 1;
        }
        int count = 1;
        for (const auto& t : song.tracks)
            count += t.kind == kind ? 1 : 0;
        static const char* names[] { "Audio ", "MIDI ", "Bus ", "Folder " };
        const auto name = kind == model::TrackKind::bus ? song.mixer.back().name : names[static_cast<int> (kind)] + std::to_string (count);
        const auto id = song.addTrack (name, kind);
        auto* t = song.findTrack (id);
        if (busChannel >= 0)
            t->mixerChannel = busChannel;
        else if (kind == model::TrackKind::audio)
            (void) model::routing::giveTrackChannel (song, id);   // its own mixer strip (ADR-0056)

        placeAfterSelection (id);   // after the selected track, in its folder (folders go at its level)
        studio.changed();
        studio.selectTrack (id);
    }

    void ArrangementView::removeSelectedTrack()
    {
        auto& song = studio.project();
        const auto id = studio.selectedTrack();
        if (song.trackIndex (id) < 0)
        {
            studio.setMessage ("Select a track to remove");
            return;
        }
        const auto name = juce::String::fromUTF8 (song.findTrack (id)->name.c_str());
        studio.checkpoint();
        const auto removed = model::routing::removeTrack (song, id);   // and what only it used (ADR-0056)
        studio.changed();
        juce::StringArray also;
        if (! removed.instruments.empty())
        {
            juce::StringArray names;
            for (const auto& n : removed.instruments)
                names.add (juce::String::fromUTF8 (n.c_str()));
            also.add ((names.size() == 1 ? "instrument " : "instruments ") + names.joinIntoString (", "));
        }
        if (removed.channels > 0)
            also.add (juce::String (removed.channels) + (removed.channels == 1 ? " mixer channel" : " mixer channels"));
        studio.setMessage ("Removed " + name + (also.isEmpty() ? juce::String() : " with its " + also.joinIntoString ("; "))
                           + ". Ctrl+Z brings it back");
    }

    void ArrangementView::moveTrack (model::Id trackId, int newIndex)
    {
        auto& song = studio.project();
        const auto from = song.trackIndex (trackId);
        const auto to = std::clamp (newIndex, 0, static_cast<int> (song.tracks.size()) - 1);
        if (from < 0 || from == to)
            return;
        studio.checkpoint();
        song.moveTrack (trackId, to);
    }

    double ArrangementView::visibleBeats() const noexcept
    {
        return lanes != nullptr ? lanes->getWidth() / pxPerBeat : 64.0;
    }

    double ArrangementView::songLengthForScrolling() const noexcept
    {
        const auto& song = studio.project();
        return std::max ({ song.contentEndBeat() + song.beatsPerBar() * 8.0, song.loopEndBeat + 16.0, viewStart + visibleBeats(), 128.0 });
    }

    int ArrangementView::rowCount() const noexcept
    {
        const auto& song = studio.project();
        return shownTrackCount() + static_cast<int> (song.automation.size());
    }

    const std::vector<int>& ArrangementView::laneOwnerRows() const
    {
        const auto& song = studio.project();
        if (laneOwnersDirty || laneOwnerCache.size() != song.automation.size())
        {
            laneOwnerCache = model::laneOwners (song);
            for (auto& owner : laneOwnerCache)
                if (owner >= 0)
                {
                    const auto& t = song.tracks[static_cast<size_t> (owner)];
                    if (t.lanesHidden || ! song.isTrackShown (t))
                        owner = -2;   // folded away with its track
                }
            laneOwnersDirty = false;
        }
        return laneOwnerCache;
    }

    int ArrangementView::underHeight (int trackIndex) const
    {
        const auto& owners = laneOwnerRows();
        int total = takeLaneCount (trackIndex) * takeLaneHeight;
        for (size_t i = 0; i < owners.size(); ++i)
            if (owners[i] == trackIndex)
                total += laneHeight (static_cast<int> (i));
        return total;
    }

    int ArrangementView::takeLaneCount (int trackIndex) const noexcept
    {
        const auto& tracks = studio.project().tracks;
        if (trackIndex < 0 || trackIndex >= static_cast<int> (tracks.size()) || ! studio.takeLanesShown (tracks[static_cast<size_t> (trackIndex)]))
            return 0;
        size_t most = 0;
        for (const auto& g : tracks[static_cast<size_t> (trackIndex)].takeGroups)
            most = std::max (most, g.takes.size());
        return static_cast<int> (most);
    }

    ArrangementView::TakeRow ArrangementView::takeRowAtY (int y) const noexcept
    {
        for (const auto index : shownTracks())
            if (const auto count = takeLaneCount (index); count > 0)
            {
                const auto top = trackRowY (index) + trackHeightAt (index);
                if (y >= top && y < top + count * takeLaneHeight)
                    return { index, (y - top) / takeLaneHeight };
            }
        return {};
    }

    int ArrangementView::laneHeight (int laneIndex) const noexcept
    {
        const auto& lanes = studio.project().automation;
        if (laneIndex < 0 || laneIndex >= static_cast<int> (lanes.size()))
            return size::trackHeight;
        if (const auto& owners = laneOwnerRows(); laneIndex < static_cast<int> (owners.size()) && owners[static_cast<size_t> (laneIndex)] == -2)
            return 0;
        return model::laneRowHeight (lanes[static_cast<size_t> (laneIndex)]);
    }

    void ArrangementView::setLaneHeight (model::Id laneId, int height, bool checkpoint)
    {
        const auto* lane = studio.project().findLane (laneId);
        if (lane == nullptr)
            return;
        const auto pixels = std::clamp (height, model::laneHeightMin, model::laneHeightMax);
        if (pixels == model::laneRowHeight (*lane))
            return;
        if (checkpoint)
            studio.checkpoint();
        auto& l = *studio.project().findLane (laneId);
        // The nearest of the three set heights goes along, for versions that only know those.
        l.rows = std::clamp (juce::roundToInt (static_cast<double> (pixels) / model::trackHeightNormal), 1, 3);
        l.height = pixels == model::trackHeightNormal * l.rows ? 0 : pixels;
        studio.changed();
    }

    int ArrangementView::contentHeight() const noexcept
    {
        int y = shownTracksHeight();
        const auto& owners = laneOwnerRows();
        for (size_t i = 0; i < owners.size(); ++i)
            if (owners[i] < 0)
                y += laneHeight (static_cast<int> (i));
        return y;
    }

    int ArrangementView::laneRowY (int laneIndex) const noexcept
    {
        // Under its track (ADR-0091), after the track's earlier lanes; the rest below the tracks.
        const auto& owners = laneOwnerRows();
        const auto owner = laneIndex >= 0 && laneIndex < static_cast<int> (owners.size()) ? owners[static_cast<size_t> (laneIndex)] : -1;
        int y = owner >= 0 ? trackRowY (owner) + scrollY + trackHeightAt (owner) + takeLaneCount (owner) * takeLaneHeight : shownTracksHeight();
        for (int i = 0; i < laneIndex && i < static_cast<int> (owners.size()); ++i)
            if (owners[static_cast<size_t> (i)] == owner || (owner < 0 && owners[static_cast<size_t> (i)] < 0))
                y += laneHeight (i);
        return y - scrollY;
    }

    int ArrangementView::laneAtY (int y) const noexcept
    {
        const auto lanes = static_cast<int> (studio.project().automation.size());
        for (int i = 0; i < lanes; ++i)
        {
            const auto top = laneRowY (i);
            if (y >= top && y < top + laneHeight (i))
                return i;
        }
        return -1;
    }

    void ArrangementView::addAutomationLane (model::AutomationTarget target, int channel, model::Id effectId, std::string param, std::string label, int sendTarget)
    {
        auto& song = studio.project();
        if (const auto* existing = song.findLaneFor (target, channel, effectId, param, sendTarget))
        {
            // Already automated: scroll its row into view.
            for (size_t i = 0; i < song.automation.size(); ++i)
                if (song.automation[i].id == existing->id)
                    vScroll.setCurrentRangeStart (std::max (0, laneRowY (static_cast<int> (i)) + scrollY - size::trackHeight));
            return;
        }
        if (song.automation.size() >= model::Project::maxAutomationLanes)
        {
            studio.setMessage ("This song already has the maximum of " + juce::String (static_cast<int> (model::Project::maxAutomationLanes)) + " automation lanes");
            return;
        }
        studio.checkpoint();
        const auto paramId = param;
        const auto laneId = song.addAutomationLane (target, channel, effectId, std::move (param), sendTarget);
        if (auto* lane = song.findLane (laneId); lane != nullptr && automation::isPluginLane (*lane))
        {
            // Plugins live in the engine: keep the name and the value the lane starts from.
            lane->label = label;
            if (auto* plugin = studio.player().effectPlugin (effectId))
            {
                const auto index = engine::ProjectPlayer::pluginParameterIndex (*plugin, paramId);
                if (auto* fx = song.findEffect (effectId); fx != nullptr && index >= 0)
                    fx->params[paramId] = plugin->parameterValue (index);
            }
        }
        vScroll.setCurrentRangeStart (std::max (0, laneRowY (static_cast<int> (song.automation.size()) - 1) + scrollY - size::trackHeight));
    }

    void ArrangementView::showAutomationMenu()
    {
        auto menu = automation::targetsMenu (studio.project(), [this] (model::AutomationTarget t, int ch, model::Id fx, std::string param, std::string label, int sendTarget)
        {
            addAutomationLane (t, ch, fx, std::move (param), std::move (label), sendTarget);
        },
        [this] (model::Id effectId)
        {
            std::vector<std::pair<std::string, std::string>> list;
            if (auto* plugin = studio.player().effectPlugin (effectId))
                for (const auto& p : plugin->parameters())
                    list.emplace_back (p.id, p.name);
            return list;
        });
        auto clips = automation::targetsMenu (studio.project(), [this] (model::AutomationTarget t, int ch, model::Id fx, std::string param, std::string label, int sendTarget)
        {
            if (const auto clip = studio.addAutomationClip (t, ch, fx, param, label, sendTarget); clip != model::invalidId)
                if (const auto* c = studio.project().findClip (clip))
                {
                    const auto row = studio.project().trackIndex (lanes->ownerTrackOf (clip));
                    if (row >= 0)
                        AutomationClipEditor::open (studio, *lanes, lanes->clipBounds (*c, row).toNearestInt(), clip);
                }
        },
        [this] (model::Id effectId)
        {
            std::vector<std::pair<std::string, std::string>> list;
            if (auto* plugin = studio.player().effectPlugin (effectId))
                for (const auto& p : plugin->parameters())
                    list.emplace_back (p.id, p.name);
            return list;
        });
        menu.addSeparator();
        menu.addSubMenu ("New automation clip for", clips);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&automationButton));
    }

    const std::vector<int>& ArrangementView::shownTracks() const noexcept
    {
        const auto& song = studio.project();
        std::vector<model::Id> key;
        key.reserve (song.tracks.size() * 3);
        for (const auto& t : song.tracks)
        {
            key.push_back (t.id);
            key.push_back (t.folder);
            key.push_back (t.collapsed ? 1 : 0);
        }
        if (key != shownRowsKey)
        {
            shownRowsKey = std::move (key);
            shownRows.clear();
            for (size_t i = 0; i < song.tracks.size(); ++i)
                if (song.isTrackShown (song.tracks[i]))
                    shownRows.push_back (static_cast<int> (i));
        }
        return shownRows;
    }

    int ArrangementView::shownTrackCount() const noexcept
    {
        return static_cast<int> (shownTracks().size());
    }

    bool ArrangementView::isTrackRowShown (int trackIndex) const noexcept
    {
        const auto& rows = shownTracks();
        return std::binary_search (rows.begin(), rows.end(), trackIndex);
    }

    int ArrangementView::trackRowY (int trackIndex) const noexcept
    {
        const auto& rows = shownTracks();
        // The last shown row at or before the track: itself, or the folder that hides it.
        const auto it = std::upper_bound (rows.begin(), rows.end(), trackIndex);
        const auto row = it == rows.begin() ? 0 : static_cast<int> (std::distance (rows.begin(), it)) - 1;
        int top = 0;
        for (int r = 0; r < row; ++r)
            top += trackHeightAt (rows[static_cast<size_t> (r)]) + underHeight (rows[static_cast<size_t> (r)]);
        return top - scrollY;
    }

    int ArrangementView::trackAtY (int y) const noexcept
    {
        auto at = y + scrollY;
        if (at < 0)
            return -1;
        for (const auto index : shownTracks())
        {
            const auto h = trackHeightAt (index);
            if (at < h)
                return index;
            at -= h;
            const auto under = underHeight (index);   // its automation lanes (ADR-0091)
            if (at < under)
                return -1;
            at -= under;
        }
        return -1;
    }

    int ArrangementView::trackHeightAt (int trackIndex) const noexcept
    {
        const auto& tracks = studio.project().tracks;
        if (trackIndex < 0 || trackIndex >= static_cast<int> (tracks.size()))
            return model::trackHeightNormal;
        return model::trackRowHeight (tracks[static_cast<size_t> (trackIndex)]);
    }

    int ArrangementView::shownTracksHeight() const noexcept
    {
        int total = 0;
        for (const auto index : shownTracks())
            total += trackHeightAt (index) + underHeight (index);
        return total;
    }

    void ArrangementView::setTrackHeight (int trackIndex, int height, bool checkpoint)
    {
        auto& tracks = studio.project().tracks;
        if (trackIndex < 0 || trackIndex >= static_cast<int> (tracks.size()))
            return;
        const auto value = height <= 0 || height == model::trackHeightNormal
                               ? 0 : std::clamp (height, model::trackHeightMin, model::trackHeightMax);
        if (tracks[static_cast<size_t> (trackIndex)].height == value)
            return;
        if (checkpoint)
            studio.checkpoint();
        tracks[static_cast<size_t> (trackIndex)].height = value;
        studio.changed();
    }

    bool ArrangementView::groupSelection()
    {
        auto before = studio.project();
        const auto group = model::arrangements::group (studio.project(), clipSelection);
        if (group == model::invalidId)
        {
            studio.setMessage ("Select two or more clips to group them");
            return true;
        }
        studio.checkpointFrom (std::move (before));
        studio.changed();
        studio.setMessage ("Grouped " + juce::String (static_cast<int> (clipSelection.size())) + " clips: they select, move and delete together (Alt+G ungroups)");
        return true;
    }

    bool ArrangementView::ungroupSelection()
    {
        auto before = studio.project();
        const auto freed = model::arrangements::ungroup (studio.project(), clipSelection);
        if (freed == 0)
        {
            studio.setMessage ("The selected clips are not in a group");
            return true;
        }
        studio.checkpointFrom (std::move (before));
        studio.changed();
        studio.setMessage ("Ungrouped " + juce::String (freed) + " clips");
        return true;
    }

    void ArrangementView::consolidateSelection (bool fromSongStart)
    {
        auto clips = clipSelection;
        if (clips.empty() && studio.selectedClip() != model::invalidId)
            clips.push_back (studio.selectedClip());
        if (clips.empty())
        {
            studio.setMessage ("Select the clips to consolidate");
            return;
        }
        const auto result = studio.consolidate (clips, fromSongStart);
        if (result.failed())
            studio.setMessage ("Consolidate: " + juce::String::fromUTF8 (result.message().c_str()));
    }

    void ArrangementView::mergeMidiSelection()
    {
        auto clips = clipSelection;
        if (clips.empty() && studio.selectedClip() != model::invalidId)
            clips.push_back (studio.selectedClip());
        if (clips.size() < 2)
        {
            studio.setMessage ("Select at least two editable MIDI pattern clips to merge.");
            return;
        }
        juce::Component::SafePointer<ArrangementView> safe (this);
        MidiMergeDialog::show (studio, std::move (clips), [safe] (const model::ClipMergeResult& res, bool openPianoRoll)
        {
            if (safe == nullptr)
                return;
            if (! res.clipIds.empty())
                safe->setSelection (res.clipIds);
            if (openPianoRoll && ! res.patternIds.empty() && safe->onOpenPattern)
                safe->onOpenPattern (res.patternIds.front());
        });
    }

    void ArrangementView::togglePicker()
    {
        pickerShown = ! pickerShown;
        if (picker != nullptr)
        {
            picker->setVisible (pickerShown);
            if (pickerShown)
                picker->refresh();
        }
        pickerButton.setToggleState (pickerShown, juce::dontSendNotification);
        resized();
    }

    void ArrangementView::showArrangementMenu()
    {
        const auto& song = studio.project();
        const auto names = model::arrangements::names (song);
        juce::PopupMenu m;
        m.addSectionHeader ("Arrangements");
        for (size_t i = 0; i < names.size(); ++i)
            m.addItem (1000 + static_cast<int> (i), juce::String::fromUTF8 (names[i].c_str()), true, static_cast<int> (i) == song.arrangementIndex);
        m.addSeparator();
        const bool room = names.size() < model::Project::maxArrangements;
        m.addItem (1, "New arrangement (same tracks, no clips)", room);
        m.addItem (2, "Clone this arrangement", room);
        m.addItem (3, "Rename...");
        m.addItem (4, "Delete this arrangement", names.size() > 1);
        {
            juce::PopupMenu mergeWith;
            for (size_t i = 0; i < names.size(); ++i)
                if (static_cast<int> (i) != song.arrangementIndex)
                    mergeWith.addItem (2000 + static_cast<int> (i), juce::String::fromUTF8 (names[i].c_str()) + "...",
                                       model::arrangements::mergeLength (song, static_cast<int> (i)) > 0.0);
            m.addSubMenu ("Merge with", mergeWith, names.size() > 1);
        }
        juce::Component::SafePointer<ArrangementView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&arrangementButton), [safe] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& st = safe->studio;
            const int current = st.project().arrangementIndex;
            if (r >= 2000)
                safe->showMergeDialog (r - 2000);
            else if (r >= 1000)
                st.switchArrangement (r - 1000);
            else if (r == 1)
                st.addArrangement (model::arrangements::uniqueName (st.project(), "Arrangement"), false);
            else if (r == 2)
                st.addArrangement (model::arrangements::uniqueName (st.project(), st.project().arrangementName), true);
            else if (r == 4)
                st.removeArrangement (current);
            else if (r == 3)
            {
                auto* box = new juce::AlertWindow ("Rename arrangement", {}, juce::MessageBoxIconType::NoIcon, safe.getComponent());
                box->addTextEditor ("name", juce::String::fromUTF8 (st.project().arrangementName.c_str()));
                box->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                box->enterModalState (true, juce::ModalCallbackFunction::create ([safe, box, current] (int answer)
                {
                    if (answer == 1 && safe != nullptr)
                    {
                        const auto name = box->getTextEditorContents ("name").trim().substring (0, 64);
                        if (name.isNotEmpty())
                            safe->studio.renameArrangement (current, name.toStdString());
                    }
                }), true);
            }
        });
    }

    void ArrangementView::showMergeDialog (int source)
    {
        const auto& song = studio.project();
        const auto names = model::arrangements::names (song);
        if (source < 0 || source >= static_cast<int> (names.size()))
            return;
        const auto sourceName = juce::String::fromUTF8 (names[static_cast<size_t> (source)].c_str());
        const auto bars = model::arrangements::mergeLength (song, source) / std::max (1.0e-6, song.beatsPerBar());
        auto* box = new juce::AlertWindow ("Merge " + sourceName,
                                           sourceName + " (" + juce::String (juce::roundToInt (bars)) + (juce::roundToInt (bars) == 1 ? " bar" : " bars")
                                               + ") is copied into " + juce::String::fromUTF8 (song.arrangementName.c_str())
                                               + ". It stays as it is. Tracks with the same name receive its clips; the rest arrive as new tracks.",
                                           juce::MessageBoxIconType::NoIcon, this);
        box->addComboBox ("at", { "At the end", "At the playhead", "At the song start" }, "Position");
        box->addComboBox ("mode", { "Insert: later clips move right", "Blend: on top of what is there", "Replace: clear that span first" }, "Mode");
        box->getComboBoxComponent ("at")->setSelectedItemIndex (0, juce::dontSendNotification);
        box->getComboBoxComponent ("mode")->setSelectedItemIndex (0, juce::dontSendNotification);
        box->addButton ("Merge", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<ArrangementView> safe (this);
        box->enterModalState (true, juce::ModalCallbackFunction::create ([safe, box, source] (int answer)
        {
            if (answer != 1 || safe == nullptr)
                return;
            const auto at = box->getComboBoxComponent ("at")->getSelectedItemIndex();
            const auto mode = box->getComboBoxComponent ("mode")->getSelectedItemIndex();
            safe->studio.mergeArrangement (source, at == 1, at == 0, mode);
        }), true);
    }

    void ArrangementView::zoomBy (double factor, double anchorBeat)
    {
        const auto anchorX = beatToX (anchorBeat);
        pxPerBeat = juce::jlimit (3.0, 240.0, pxPerBeat * factor);
        viewStart = std::max (0.0, anchorBeat - anchorX / pxPerBeat);
        updateScrollBars();
        repaint();
    }

    void ArrangementView::showRegion (model::Id trackId, double fromBeat, double toBeat)
    {
        const auto& tracks = studio.project().tracks;
        const auto it = std::find_if (tracks.begin(), tracks.end(), [trackId] (const model::Track& t) { return t.id == trackId; });
        if (it != tracks.end())
            scrollY = std::max (0, trackRowY (static_cast<int> (std::distance (tracks.begin(), it))) + scrollY);
        const auto width = static_cast<double> (std::max (1, lanes->getWidth()));
        if (toBeat > fromBeat)
            pxPerBeat = juce::jlimit (3.0, 240.0, width / (toBeat - fromBeat));
        viewStart = std::max (0.0, fromBeat);
        updateScrollBars();
        headers->layout();
        headers->repaint();
        lanes->repaint();
        if (songMap != nullptr) songMap->repaint();
        ruler->repaint();
        repaint();
    }

    // Edit tools and selection (ADR-0030) ---------------------------------------------------------
    void ArrangementView::setTool (Tool t)
    {
        tool = t;
        ui::IconButton* buttons[] { &smartButton, &rangeButton, &splitButton, &penButton, &eraserButton };
        for (int i = 0; i < 5; ++i)
            buttons[i]->setToggleState (i == static_cast<int> (t), juce::dontSendNotification);
        if (t != Tool::range)
            clearRange();
        static const char* names[] { "Smart tool", "Range tool", "Razor tool", "Pen tool", "Eraser tool",
                                     "Mute tool: click a clip to silence it, again to hear it", "Zoom tool: click zooms in, right-click zooms out" };
        studio.setMessage (names[static_cast<int> (t)]);
        lanes->repaint();
    }

    void ArrangementView::setRipple (bool on)
    {
        ripple = on;
        rippleButton.setToggleState (on, juce::dontSendNotification);
        studio.setMessage (on ? "Ripple editing on: deleting pulls later clips earlier" : "Ripple editing off");
    }

    bool ArrangementView::isClipSelected (model::Id id) const noexcept
    {
        return std::find (clipSelection.begin(), clipSelection.end(), id) != clipSelection.end();
    }

    void ArrangementView::setSelection (std::vector<model::Id> ids)
    {
        // A clip in a group brings the whole group (ADR-0072), keeping the clicked clip last.
        for (const auto id : model::arrangements::withGroups (studio.project(), ids))
            if (std::find (ids.begin(), ids.end(), id) == ids.end())
                ids.insert (ids.begin(), id);
        clipSelection = std::move (ids);
        if (! clipSelection.empty() && ! isClipSelected (studio.selectedClip()))
            studio.selectClip (clipSelection.back());
        lanes->repaint();
    }

    void ArrangementView::toggleInSelection (model::Id id)
    {
        const auto members = model::arrangements::withGroups (studio.project(), { id });   // a group toggles together
        const bool remove = isClipSelected (id);
        for (const auto m : members)
        {
            clipSelection.erase (std::remove (clipSelection.begin(), clipSelection.end(), m), clipSelection.end());
            if (! remove && m != id)
                clipSelection.push_back (m);
        }
        if (! remove)
            clipSelection.push_back (id);
        studio.selectClip (clipSelection.empty() ? model::invalidId : clipSelection.back());
        lanes->repaint();
    }

    double ArrangementView::gridStep() const noexcept
    {
        return snapBeats (snap == Snap::off ? Snap::sixteenth : snap, studio.project().beatsPerBar());
    }

    void ArrangementView::selectAllClips()
    {
        clearRange();
        setSelection (model::editing::allClips (studio.project()));
    }

    void ArrangementView::selectClipsAfterPlayhead()
    {
        clearRange();
        setSelection (model::editing::clipsFrom (studio.project(), studio.playhead()));
        studio.setMessage (juce::String (static_cast<int> (clipSelection.size())) + " clips after the playhead selected");
    }

    void ArrangementView::clearRange()
    {
        if (! range.tracks.empty() || range.toBeat > range.fromBeat)
        {
            range = {};
            if (lanes != nullptr) lanes->repaint();
            if (ruler != nullptr) ruler->repaint();
            if (videoLane != nullptr) videoLane->repaint();
            if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
        }
    }

    bool ArrangementView::splitRangeEdges()
    {
        if (! range.valid())
            return false;
        const auto before = studio.project();
        if (model::editing::splitAtEdges (studio.project(), range) == 0)
            return false;
        studio.checkpointFrom (before);
        studio.changed();
        return true;
    }

    bool ArrangementView::rangeToLoop (bool punch)
    {
        if (! range.valid())
            return false;
        auto& song = studio.project();
        studio.checkpoint();
        song.loopStartBeat = range.fromBeat;
        song.loopEndBeat = range.toBeat;
        song.loopEnabled = ! punch;   // Loop and Punch exclude each other (ADR-0034)
        studio.changed();
        if (punch != studio.punchEnabled())
            studio.togglePunch();
        return true;
    }

    bool ArrangementView::deleteSelection (std::optional<bool> rippleOverride)
    {
        auto& song = studio.project();
        const auto doRipple = rippleOverride.value_or (ripple);
        if (range.valid())
        {
            const auto before = song;
            if (model::editing::erase (song, range, doRipple) > 0 || doRipple)
                studio.checkpointFrom (before);
            studio.changed();
            studio.selectClip (model::invalidId);
            clipSelection.clear();
            return true;
        }
        auto ids = clipSelection;
        if (ids.empty() && studio.selectedClip() != model::invalidId)
            ids.push_back (studio.selectedClip());
        ids = model::arrangements::withGroups (song, ids);   // a group is deleted together
        if (ids.empty())
            return false;
        studio.checkpoint();
        model::editing::removeClips (song, ids, doRipple);
        studio.changed();
        studio.selectClip (model::invalidId);
        clipSelection.clear();
        return true;
    }

    bool ArrangementView::copySelection()
    {
        const auto& song = studio.project();
        if (range.valid())
        {
            board = model::editing::copy (song, range);
            boardIsRange = true;
            studio.setMessage ("Copied the range (" + juce::String (range.length() / song.beatsPerBar(), 2) + " bars)");
            return true;
        }
        auto ids = clipSelection;
        if (ids.empty() && studio.selectedClip() != model::invalidId)
            ids.push_back (studio.selectedClip());
        board = model::editing::copyClips (song, ids);
        boardIsRange = false;
        if (board.empty())
            return false;
        studio.copyClip (studio.selectedClip());   // keeps the single-clip paste of other views working
        studio.setMessage ("Copied " + juce::String (static_cast<int> (ids.size())) + (ids.size() == 1 ? " clip" : " clips"));
        return true;
    }

    bool ArrangementView::cutSelection()
    {
        return copySelection() && deleteSelection();
    }

    bool ArrangementView::pasteAtPlayhead()
    {
        auto& song = studio.project();
        if (board.empty())
        {
            auto track = studio.selectedTrack();
            if (track == model::invalidId && ! song.tracks.empty())
                track = song.tracks.front().id;
            return studio.pasteClip (track, studio.playhead()) != model::invalidId;
        }
        // Destination rows: the range's tracks for a range paste, else from the selected track down.
        std::vector<model::Id> rows;
        if (boardIsRange && range.valid())
            rows = range.tracks;
        else
        {
            auto first = song.trackIndex (studio.selectedTrack());
            if (first < 0)
                first = 0;
            for (size_t i = static_cast<size_t> (first); i < song.tracks.size() && rows.size() < board.rows.size(); ++i)
                rows.push_back (song.tracks[i].id);
        }
        if (rows.empty())
            return false;
        const auto at = boardIsRange && range.valid() ? studio.playhead() : studio.playhead();
        const auto before = song;
        const auto added = model::editing::paste (song, board, rows, at, boardIsRange);
        if (added.empty() && ! boardIsRange)
            return false;
        model::arrangements::regroupCopies (song, added);
        studio.checkpointFrom (before);
        studio.changed();
        setSelection (added);
        return true;
    }

    bool ArrangementView::duplicateSelection()
    {
        auto ids = clipSelection;
        if (ids.empty() && studio.selectedClip() != model::invalidId)
            ids.push_back (studio.selectedClip());
        if (ids.empty())
            return false;
        studio.checkpoint();
        const auto added = model::editing::duplicate (studio.project(), ids);
        model::arrangements::regroupCopies (studio.project(), added);
        studio.changed();
        setSelection (added);
        return ! added.empty();
    }

    bool ArrangementView::nudge (int direction, bool fine)
    {
        const auto step = gridStep() * (fine ? 0.25 : 1.0) * (direction < 0 ? -1.0 : 1.0);
        auto ids = clipSelection;
        if (ids.empty() && studio.selectedClip() != model::invalidId)
            ids.push_back (studio.selectedClip());
        if (! ids.empty())
        {
            const auto before = studio.project();
            if (std::abs (model::editing::nudge (studio.project(), ids, step)) > 1.0e-12)
                studio.checkpointFrom (before);
            studio.changed();
            return true;
        }
        if (range.valid())
        {
            const auto shift = std::max (step, -range.fromBeat);
            range.fromBeat += shift;
            range.toBeat += shift;
            lanes->repaint();
            ruler->repaint();
        videoLane->repaint();
        if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
            videoLane->repaint();
            if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
            return true;
        }
        return false;
    }

    void ArrangementView::paint (juce::Graphics& g)
    {
        auto top = getLocalBounds().removeFromTop (headerBarHeight);
        drawPanelHeader (g, top, "Arrangement");

        auto body = getLocalBounds().withTrimmedTop (headerBarHeight);
        if (pickerShown)
            body.removeFromLeft (pickerWidth);
        const auto leftX = body.getX();

        if (songMapShown)
        {
            auto mapCorner = body.removeFromTop (songMapHeight).removeFromLeft (size::trackHeaderWidth);
            g.setColour (colour::panel);
            g.fillRect (mapCorner);
            g.setColour (colour::hairline);
            g.fillRect (mapCorner.removeFromBottom (1));
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("SONG MAP", mapCorner.reduced (space::md, 0), juce::Justification::centredLeft);
        }

        // Corner above the track headers, left of the ruler.
        auto corner = body.removeFromTop (rulerTotalHeight).removeFromLeft (size::trackHeaderWidth);
        g.setColour (colour::raised);
        g.fillRect (corner);
        g.setColour (colour::hairline);
        g.fillRect (corner.removeFromBottom (1));
        g.fillRect (leftX + size::trackHeaderWidth - 1, headerBarHeight, 1, getHeight());
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText (juce::String (static_cast<int> (studio.project().tracks.size())) + " TRACKS",
                    corner.withTrimmedBottom (tempoStripHeight).reduced (space::md, 0), juce::Justification::centredLeft);
        g.setFont (font (type::caption));
        g.drawText ("TEMPO", corner.removeFromBottom (tempoStripHeight).reduced (space::md, 0), juce::Justification::centredLeft);
    }

    void ArrangementView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (120);
        pickerButton.setBounds (bar.removeFromLeft (28));
        bar.removeFromLeft (space::xs);
        arrangementButton.setBounds (bar.removeFromLeft (juce::jlimit (96, 180, 40 + juce::GlyphArrangement::getStringWidthInt (font (type::label), arrangementLabel))));
        snapBox.setBounds (bar.removeFromRight (118));
        bar.removeFromRight (space::sm);
        zoomInButton.setBounds (bar.removeFromRight (28));
        zoomOutButton.setBounds (bar.removeFromRight (28));
        followButton.setBounds (bar.removeFromRight (28));
        bar.removeFromRight (space::sm);
        addTrackButton.setBounds (bar.removeFromRight (78));
        automationButton.setBounds (bar.removeFromRight (112));
        chordsButton.setBounds (bar.removeFromRight (88));
        lyricsButton.setBounds (bar.removeFromRight (84));
        bar.removeFromRight (space::sm);
        rippleButton.setBounds (bar.removeFromRight (28));
        bar.removeFromRight (space::sm);
        for (auto* b : { &eraserButton, &penButton, &splitButton, &rangeButton, &smartButton })
            b->setBounds (bar.removeFromRight (28));

        picker->setVisible (pickerShown);
        if (pickerShown)
            picker->setBounds (r.removeFromLeft (pickerWidth));

        songMapShown = ! model::arrangements::songSections (studio.project()).empty();
        songMap->setVisible (songMapShown);
        if (songMapShown)
        {
            auto mapRow = r.removeFromTop (songMapHeight);
            mapRow.removeFromLeft (size::trackHeaderWidth);
            mapRow.removeFromRight (10);
            songMap->setBounds (mapRow);
        }

        auto rulerRow = r.removeFromTop (rulerTotalHeight);
        rulerRow.removeFromLeft (size::trackHeaderWidth);
        rulerRow.removeFromRight (10);
        ruler->setBounds (rulerRow);

        chordLaneShown = studio.project().chordLaneShown;
        chordsButton.setToggleState (chordLaneShown, juce::dontSendNotification);
        chordLane->setVisible (chordLaneShown);
        if (chordLaneShown)
            chordLane->setBounds (r.removeFromTop (ChordLane::laneHeight).withTrimmedRight (10));
        lyricsLaneShown = studio.project().lyricsLaneShown;
        lyricsButton.setToggleState (lyricsLaneShown, juce::dontSendNotification);
        lyricsLane->setVisible (lyricsLaneShown);
        if (lyricsLaneShown)
            lyricsLane->setBounds (r.removeFromTop (LyricsLane::laneHeight).withTrimmedRight (10));

        const auto& video = studio.project().video;
        videoLaneShown = video && video->laneShown;
        videoLane->setVisible (videoLaneShown);
        if (videoLaneShown)
            videoLane->setBounds (r.removeFromTop (VideoLane::laneHeight).withTrimmedRight (10));

        hScroll.setBounds (r.removeFromBottom (10).withTrimmedLeft (size::trackHeaderWidth).withTrimmedRight (10));
        vScroll.setBounds (r.removeFromRight (10));
        headers->setBounds (r.removeFromLeft (size::trackHeaderWidth - 1));
        r.removeFromLeft (1);
        lanes->setBounds (r);
        updateScrollBars();
    }

    void ArrangementView::updateScrollBars()
    {
        hScroll.setRangeLimits (0.0, songLengthForScrolling(), juce::dontSendNotification);
        hScroll.setCurrentRange (viewStart, visibleBeats(), juce::dontSendNotification);

        const auto contentHeight = static_cast<double> (this->contentHeight() + 80);
        vScroll.setRangeLimits (0.0, std::max (contentHeight, static_cast<double> (lanes->getHeight())), juce::dontSendNotification);
        vScroll.setCurrentRange (scrollY, lanes->getHeight(), juce::dontSendNotification);
        scrollY = static_cast<int> (vScroll.getCurrentRangeStart());
    }

    void ArrangementView::scrollBarMoved (juce::ScrollBar* bar, double start)
    {
        if (bar == &hScroll)
            viewStart = std::max (0.0, start);
        else
            scrollY = static_cast<int> (start);
        headers->layout();
        headers->repaint();
        lanes->repaint();
        if (songMap != nullptr) songMap->repaint();
        ruler->repaint();
        videoLane->repaint();
        if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
    }

    void ArrangementView::projectChanged()
    {
        laneOwnersDirty = true;   // routing, clips or lanes may have moved (ADR-0091)
        {
            const auto& song = studio.project();
            clipSelection.erase (std::remove_if (clipSelection.begin(), clipSelection.end(),
                                                 [&song] (model::Id id) { return const_cast<model::Project&> (song).findClip (id) == nullptr; }),
                                 clipSelection.end());
            range.tracks.erase (std::remove_if (range.tracks.begin(), range.tracks.end(),
                                                [&song] (model::Id id) { return song.trackIndex (id) < 0; }),
                                range.tracks.end());
        }
        shownContentHeight = contentHeight();
        headers->rebuild();
        if (const auto label = juce::String::fromUTF8 (studio.project().arrangementName.c_str()); label != arrangementLabel)
        {
            arrangementLabel = label;
            arrangementButton.setLabel (label);
            resized();
        }
        if (pickerShown && picker != nullptr)
            picker->refresh();
        if (const auto& video = studio.project().video; (video && video->laneShown) != videoLaneShown
                                                         || studio.project().chordLaneShown != chordLaneShown
                                                         || studio.project().lyricsLaneShown != lyricsLaneShown
                                                         || (! model::arrangements::songSections (studio.project()).empty()) != songMapShown)
            resized();   // the video, chord, lyrics, or song map strip came or went
        updateScrollBars();
        repaint();
        lanes->repaint();
        if (songMap != nullptr) songMap->repaint();
        ruler->repaint();
        videoLane->repaint();
        if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
    }

    void ArrangementView::selectionChanged()
    {
        // Another view (or undo) picked a clip: it becomes the whole selection.
        const auto primary = studio.selectedClip();
        if (primary == model::invalidId)
            clipSelection.clear();
        else if (! isClipSelected (primary))
            clipSelection = { primary };
        headers->rebuild();
        lanes->repaint();
    }

    void ArrangementView::transportChanged()
    {
        if (songMap != nullptr) songMap->repaint();
        ruler->repaint();
        videoLane->repaint();
        if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
        if (const auto height = contentHeight(); height != shownContentHeight)
        {
            shownContentHeight = height;   // choosing Lanes to record in shows the take lanes (ADR-0218)
            headers->rebuild();
            updateScrollBars();
        }
        lanes->repaint();
    }

    void ArrangementView::timerCallback()
    {
        const auto beat = studio.playhead();
        if (studio.isPlaying() && followButton.getToggleState())
        {
            const auto visible = visibleBeats();
            if (beat < viewStart || beat > viewStart + visible * 0.92)
            {
                viewStart = std::max (0.0, beat - visible * 0.08);
                updateScrollBars();
                repaint();
                lanes->repaint();
                if (songMap != nullptr) songMap->repaint();
                ruler->repaint();
                videoLane->repaint();
                if (chordLane != nullptr) chordLane->repaint(); if (lyricsLane != nullptr) lyricsLane->repaint();
                lastPlayheadX = beatToX (beat);
                return;
            }
        }

        if (studio.isRecording())
        {
            for (const auto id : { studio.livePreview().trackId, studio.livePreview().noteTrackId })
                if (const auto row = studio.project().trackIndex (id); row >= 0 && isTrackRowShown (row))
                    lanes->repaint (0, trackRowY (row), lanes->getWidth(), trackHeightAt (row));
        }

        const auto x = beatToX (beat);
        if (std::abs (x - lastPlayheadX) < 0.5)
            return;
        for (auto px : { lastPlayheadX, x })
        {
            const auto ix = static_cast<int> (px);
            lanes->repaint (ix - 2, 0, 5, lanes->getHeight());
            ruler->repaint (ix - 6, 0, 13, ruler->getHeight());
        }
        if (songMap != nullptr && songMapShown)
            songMap->repaint();
        lastPlayheadX = x;
        if (! studio.project().automation.empty())
            headers->repaintLaneHeaders();
    }

    // Drag and drop --------------------------------------------------------------------
    bool ArrangementView::isInterestedInDragSource (const SourceDetails& d)
    {
        const auto kind = drag::kindOf (d.description);
        return kind == "pattern" || kind == "audio" || kind == "midi";
    }

    void ArrangementView::itemDragMove (const SourceDetails& d)
    {
        const auto p = d.localPosition - lanes->getPosition();
        dropHighlightTrack = trackAtY (p.y);
        dropHighlightBeat = snapDown (xToBeat (p.x), snap == Snap::off ? Snap::beat : snap, studio.project().beatsPerBar());
        lanes->repaint();
    }

    void ArrangementView::itemDragExit (const SourceDetails&)
    {
        dropHighlightTrack = -1;
        dropHighlightBeat = -1.0;
        lanes->repaint();
    }

    void ArrangementView::itemDropped (const SourceDetails& d)
    {
        itemDragExit (d);
        dropAt (drag::kindOf (d.description), drag::payloadOf (d.description), d.localPosition);
    }

    bool ArrangementView::isInterestedInFileDrag (const juce::StringArray& files)
    {
        for (const auto& f : files)
            if (isAudioFile (juce::File (f)) || juce::File (f).hasFileExtension ("mid;midi"))
                return true;
        return false;
    }

    void ArrangementView::fileDragMove (const juce::StringArray&, int x, int y)
    {
        const auto p = juce::Point<int> (x, y) - lanes->getPosition();
        dropHighlightTrack = trackAtY (p.y);
        dropHighlightBeat = snapDown (xToBeat (p.x), snap == Snap::off ? Snap::beat : snap, studio.project().beatsPerBar());
        lanes->repaint();
    }

    void ArrangementView::fileDragExit (const juce::StringArray&)
    {
        dropHighlightTrack = -1;
        dropHighlightBeat = -1.0;
        lanes->repaint();
    }

    void ArrangementView::filesDropped (const juce::StringArray& files, int x, int y)
    {
        fileDragExit (files);
        int offsetRows = 0;
        for (const auto& f : files)
        {
            if (isAudioFile (juce::File (f)))
                dropAt ("audio", f, { x, y + (offsetRows++) * size::trackHeight });
            else if (juce::File (f).hasFileExtension ("mid;midi"))
                dropAt ("midi", f, { x, y });
        }
    }

    void ArrangementView::dropAt (const juce::String& kind, const juce::String& payload, juce::Point<int> posInThis)
    {
        auto& song = studio.project();
        const auto p = posInThis - lanes->getPosition();
        const auto beat = std::max (0.0, snapDown (xToBeat (p.x), snap == Snap::off ? Snap::beat : snap, song.beatsPerBar()));

        auto row = trackAtY (p.y);
        if (kind == "midi")   // asks for each part's sound, then imports as its own undo step
        {
            const auto target = row >= 0 ? song.tracks[static_cast<size_t> (row)].id : model::invalidId;
            if (onImportMidi)
                onImportMidi (juce::File (payload), snapDown (beat, Snap::bar, song.beatsPerBar()), target);
            else
                (void) studio.importMidi (juce::File (payload), snapDown (beat, Snap::bar, song.beatsPerBar()));
            return;
        }

        if (row >= 0 && ! song.tracks[static_cast<size_t> (row)].holdsClips())
        {
            studio.setMessage ("Folders and bus tracks hold no clips: drop on an audio or MIDI track, or below the tracks");
            return;
        }
        studio.checkpoint();
        if (row < 0)
        {
            const auto added = song.addTrack (kind == "audio" ? model::routing::trackNameForFile (juce::File (payload).getFileNameWithoutExtension().toStdString())
                                                              : "MIDI " + std::to_string (song.tracks.size() + 1),
                                              kind == "audio" ? model::TrackKind::audio : model::TrackKind::midi);
            (void) model::routing::giveTrackChannel (song, added);   // audio tracks get their own strip
            row = static_cast<int> (song.tracks.size()) - 1;
        }
        const auto trackId = song.tracks[static_cast<size_t> (row)].id;

        if (kind == "pattern")
        {
            const auto id = static_cast<model::Id> (payload.getLargeIntValue());
            studio.selectClip (song.addPatternClip (trackId, id, beat));
        }
        else if (kind == "audio")
        {
            const auto path = payload.toStdString();
            const auto asset = studio.player().loadAudio (path);
            if (asset == nullptr)
            {
                studio.setMessage ("Cannot read audio file: " + juce::File (payload).getFileName());
                return;
            }
            const auto lengthBeats = song.beatsForSeconds (beat, asset->lengthSeconds());
            // A track still called "Audio 8" (or similar) takes the file's name; a name the user chose stays (ADR-0061).
            (void) model::routing::nameTrackAfterFile (song, trackId, juce::File (payload).getFileNameWithoutExtension().toStdString());
            const auto clipId = song.addAudioClip (trackId, path, beat, lengthBeats);
            // Loops from the browser extend by their edge: ACID-tagged files, or "loop" in the name.
            if (auto* clip = song.findClip (clipId); clip != nullptr
                && (asset->loopHint || juce::File (payload).getFileNameWithoutExtension().containsIgnoreCase ("loop")))
                clip->loop = true;
            studio.selectClip (clipId);
            studio.setMessage ("Added " + juce::File (payload).getFileName() + " (" + juce::String (asset->lengthSeconds(), 1) + " s)");
            studio.audioImported (clipId, asset);
        }
        studio.selectTrack (trackId);
    }
}
