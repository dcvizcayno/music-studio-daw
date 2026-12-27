#include "LaunchView.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int footerHeight = 24;
        constexpr int nameWidth = 168;
        constexpr int sceneRowHeight = 26;
        constexpr int rowHeight = 34;
        constexpr int stopSize = 18;

        juce::String clipName (const model::Project& song, const model::Clip& c)
        {
            if (c.kind == model::ClipKind::pattern)
                if (const auto* p = song.findPattern (c.patternId))
                    return juce::String::fromUTF8 (p->name.c_str());
            if (c.kind == model::ClipKind::audio)
                return juce::File (juce::String::fromUTF8 (c.audioFile.c_str())).getFileNameWithoutExtension();
            return "Clip";
        }

        juce::String barsText (double beats, double beatsPerBar)
        {
            const auto bars = beats / beatsPerBar;
            if (std::abs (bars - std::round (bars)) < 1.0e-6)
            {
                const auto n = static_cast<int> (std::round (bars));
                return juce::String (n) + (n == 1 ? " bar" : " bars");
            }
            return juce::String (beats, 2) + " beats";
        }
    }

    LaunchView::LaunchView (Studio& s) : studio (s)
    {
        setWantsKeyboardFocus (true);

        syncBox.addItem ("Next bar", 1);
        syncBox.addItem ("Next beat", 2);
        syncBox.addItem ("At once", 3);
        syncBox.setTooltip ("Launch timing: when a slot starts or stops after you press it");
        syncBox.onChange = [this]
        {
            const auto id = syncBox.getSelectedId();
            studio.setLaunchSync (id == 2 ? model::LaunchQuantize::beat : id == 3 ? model::LaunchQuantize::off : model::LaunchQuantize::bar);
        };
        addAndMakeVisible (syncBox);

        padsButton.setLabel ("Pads");
        padsButton.onClick = [this] { if (onShowPads) onShowPads(); };
        addAndMakeVisible (padsButton);

        stopAllButton.setLabel ("Stop all");
        stopAllButton.onClick = [this] { studio.stopAllLaunches(); };
        addAndMakeVisible (stopAllButton);

        optionsButton.onClick = [this] { showOptionsMenu(); };
        addAndMakeVisible (optionsButton);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    LaunchView::~LaunchView()
    {
        studio.removeListener (this);
    }

    void LaunchView::refresh()
    {
        const auto sync = studio.project().launchSync;
        syncBox.setSelectedId (sync == model::LaunchQuantize::beat ? 2 : sync == model::LaunchQuantize::off ? 3 : 1, juce::dontSendNotification);
        optionsButton.setToggleState (! studio.project().keepPerformance, juce::dontSendNotification);
    }

    void LaunchView::timerCallback()
    {
        if (! isShowing())
            return;
        if (++blinkCounter >= 8)
        {
            blinkCounter = 0;
            blink = ! blink;
        }
        refresh();
        repaint();
    }

    std::vector<model::Id> LaunchView::rows() const
    {
        std::vector<model::Id> out;
        for (const auto& t : studio.project().tracks)
            if (t.holdsClips())
                out.push_back (t.id);
        return out;
    }

    juce::Rectangle<int> LaunchView::gridArea() const
    {
        return getLocalBounds().withTrimmedTop (headerBarHeight).withTrimmedBottom (footerHeight).reduced (space::lg, space::sm);
    }

    int LaunchView::visibleRows() const
    {
        return std::max (1, (gridArea().getHeight() - sceneRowHeight - space::xs) / rowHeight);
    }

    juce::Rectangle<int> LaunchView::cellBounds (int row, int slot) const
    {
        const auto area = gridArea();
        const auto cellW = (area.getWidth() - nameWidth - space::xs * (model::launch::slotCount - 1)) / model::launch::slotCount;
        const auto x = slot < 0 ? area.getX() : area.getX() + nameWidth + slot * (cellW + space::xs);
        const auto w = slot < 0 ? nameWidth - space::sm : cellW;
        if (row < 0)
            return { x, area.getY(), w, sceneRowHeight };
        const auto shown = row - firstRow;
        return { x, area.getY() + sceneRowHeight + space::xs + shown * rowHeight, w, rowHeight - space::xs };
    }

    bool LaunchView::hit (juce::Point<int> p, int& row, int& slot) const
    {
        const auto count = static_cast<int> (rows().size());
        const auto last = std::min (count, firstRow + visibleRows());
        for (int s = -1; s < model::launch::slotCount; ++s)
        {
            if (s >= 0 && cellBounds (-1, s).contains (p))
            {
                row = -1;
                slot = s;
                return true;
            }
            for (int r = firstRow; r < last; ++r)
                if (cellBounds (r, s).contains (p))
                {
                    row = r;
                    slot = s;
                    return true;
                }
        }
        return false;
    }

    void LaunchView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);   // drawn over the looper pads
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        const auto& song = studio.project();
        const auto ids = rows();
        const auto& session = studio.launchSession();

        // Scene buttons over the slot columns.
        for (int s = 0; s < model::launch::slotCount; ++s)
        {
            const auto r = cellBounds (-1, s).toFloat();
            const bool hover = hoverRow == -1 && hoverSlot == s;
            g.setColour (hover ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r, size::radius);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            auto inner = r.reduced (static_cast<float> (space::sm), 0.0f).toNearestInt();
            const auto icon = icons::play();
            const auto iconBox = inner.removeFromLeft (10).toFloat().withSizeKeepingCentre (8.0f, 8.0f);
            g.fillPath (icon, icon.getTransformToScaleToFit (iconBox, true));
            inner.removeFromLeft (space::xs);
            g.drawText ("Scene " + juce::String (s + 1), inner, juce::Justification::centredLeft, true);
        }
        {
            auto corner = cellBounds (-1, -1);
            g.setFont (font (type::caption));
            g.setColour (colour::textFaint);
            g.drawText (studio.performing() ? "Performing" : "Tracks", corner, juce::Justification::centredLeft, true);
        }

        if (ids.empty())
        {
            g.setFont (font (type::body));
            g.setColour (colour::textDim);
            g.drawText ("No tracks with clips yet. Add a track, then put clips into its slots.", gridArea().withTrimmedTop (sceneRowHeight + space::md),
                        juce::Justification::centredTop, true);
        }

        const auto last = std::min (static_cast<int> (ids.size()), firstRow + visibleRows());
        for (int r = firstRow; r < last; ++r)
        {
            const auto* track = song.findTrack (ids[static_cast<size_t> (r)]);
            if (track == nullptr)
                continue;
            // Track name with its colour and a stop button.
            auto head = cellBounds (r, -1);
            g.setColour (juce::Colour (track->colour));
            g.fillRect (head.removeFromLeft (3).reduced (0, 4));
            head.removeFromLeft (space::sm);
            const bool playing = session.on (track->id) != nullptr;
            auto stopBox = head.removeFromRight (stopSize).withSizeKeepingCentre (stopSize, stopSize).toFloat();
            const bool stopHover = hoverRow == r && hoverSlot == -1;
            g.setColour (stopHover ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (stopBox, 3.0f);
            g.setColour (playing ? colour::text : colour::textFaint);
            g.fillRect (stopBox.withSizeKeepingCentre (6.0f, 6.0f));
            head.removeFromRight (space::xs);
            g.setFont (font (type::label, Weight::medium));
            g.setColour (track->muted ? colour::textFaint : colour::text);
            g.drawText (juce::String::fromUTF8 (track->name.c_str()), head, juce::Justification::centredLeft, true);

            for (int s = 0; s < model::launch::slotCount; ++s)
                paintSlot (g, *track, r, s);
        }

        if (static_cast<int> (ids.size()) > visibleRows())
        {
            g.setFont (font (type::caption));
            g.setColour (colour::textFaint);
            const auto shownTo = std::min (static_cast<int> (ids.size()), firstRow + visibleRows());
            g.drawText ("Tracks " + juce::String (firstRow + 1) + "-" + juce::String (shownTo) + " of " + juce::String (static_cast<int> (ids.size())) + " (scroll)",
                        getLocalBounds().removeFromBottom (footerHeight).reduced (space::lg, 0), juce::Justification::centredRight, true);
        }

        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::lg, 0);
        g.setFont (font (type::caption));
        g.setColour (colour::textFaint);
        g.drawText (juce::String ("Click a slot to launch it, again to stop. Click an empty slot to put the selected clip there, right-click for more. ")
                        + (song.keepPerformance ? "What you play stays in the arrangement." : "What you play is taken out when you stop."),
                    footer, juce::Justification::centredLeft, true);
    }

    void LaunchView::paintSlot (juce::Graphics& g, const model::Track& track, int row, int slot)
    {
        const auto& song = studio.project();
        const auto r = cellBounds (row, slot).toFloat();
        const auto it = track.launchSlots.find (slot);
        const bool full = it != track.launchSlots.end();
        const auto* playing = studio.launchSession().on (track.id);
        const bool mine = playing != nullptr && playing->slot == slot;
        const auto beat = studio.playhead();
        const bool queued = mine && playing->start > beat + 1.0e-6;
        const bool sounding = mine && ! queued && studio.isPlaying();
        const bool hover = hoverRow == row && hoverSlot == slot;

        g.setColour (hover ? colour::controlHover : full ? colour::raised : colour::panel);
        g.fillRoundedRectangle (r, size::radius);
        if (sounding)
        {
            g.setColour (colour::accentSoft);
            g.fillRoundedRectangle (r, size::radius);
        }
        auto outline = colour::hairline;
        auto thickness = 1.0f;
        if (sounding)               { outline = colour::accent; thickness = 2.0f; }
        else if (queued && blink)   { outline = colour::accent; }
        g.setColour (outline);
        g.drawRoundedRectangle (r.reduced (thickness * 0.5f), size::radius, thickness);

        if (! full)
            return;
        const auto& clip = it->second;
        const auto content = clip.colour != 0 ? juce::Colour (clip.colour) : juce::Colour (track.colour);
        g.setColour (content);
        g.fillRect (r.reduced (0.0f, 6.0f).withWidth (3.0f).translated (4.0f, 0.0f));

        auto inner = r.reduced (static_cast<float> (space::sm) + 4.0f, 3.0f).toNearestInt();
        g.setFont (font (type::label, Weight::medium));
        g.setColour (colour::text);
        g.drawText (clipName (song, clip), inner.removeFromTop (inner.getHeight() / 2 + 1), juce::Justification::bottomLeft, true);
        g.setFont (font (type::caption));
        g.setColour (colour::textDim);
        juce::String detail = barsText (clip.lengthBeats, model::launch::beatsPerBar (song));
        if (queued)
            detail << "  starting";
        g.drawText (detail, inner, juce::Justification::topLeft, true);

        if (sounding && clip.lengthBeats > 0.0)
        {
            const auto progress = std::fmod (beat - playing->start, clip.lengthBeats) / clip.lengthBeats;
            auto bar = r.reduced (size::radius * 0.5f, 0.0f).removeFromBottom (3.0f).translated (0.0f, -2.0f);
            g.setColour (colour::accent);
            g.fillRect (bar.withWidth (bar.getWidth() * static_cast<float> (juce::jlimit (0.0, 1.0, progress))));
        }
    }

    void LaunchView::resized()
    {
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        optionsButton.setBounds (bar.removeFromRight (bar.getHeight()));
        bar.removeFromRight (space::xs);
        stopAllButton.setBounds (bar.removeFromRight (84));
        bar.removeFromRight (space::xs);
        syncBox.setBounds (bar.removeFromRight (104));
        bar.removeFromRight (space::xs);
        padsButton.setBounds (bar.removeFromRight (72));
        firstRow = std::clamp (firstRow, 0, std::max (0, static_cast<int> (rows().size()) - visibleRows()));
    }

    void LaunchView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        int row = 0, slot = 0;
        if (! hit (e.getPosition(), row, slot))
            return;
        if (row < 0)
        {
            studio.launchScene (slot);
            return;
        }
        const auto ids = rows();
        if (row >= static_cast<int> (ids.size()))
            return;
        const auto trackId = ids[static_cast<size_t> (row)];
        if (slot < 0)
        {
            studio.stopLaunchTrack (trackId);
            return;
        }
        if (e.mods.isPopupMenu())
        {
            showSlotMenu (trackId, slot);
            return;
        }
        const auto* track = studio.project().findTrack (trackId);
        if (track == nullptr)
            return;
        if (track->launchSlots.count (slot) > 0)
            studio.launchSlot (trackId, slot);
        else
        {
            model::Track* owner = nullptr;
            const auto selected = studio.selectedClip();
            if (selected != model::invalidId && studio.project().findClip (selected, &owner) != nullptr && owner != nullptr && owner->id == trackId)
                studio.putClipInSlot (selected, slot);
            else
                showSlotMenu (trackId, slot);
        }
        repaint();
    }

    void LaunchView::showSlotMenu (model::Id trackId, int slot)
    {
        const auto* track = studio.project().findTrack (trackId);
        if (track == nullptr)
            return;
        const bool full = track->launchSlots.count (slot) > 0;
        const auto* playing = studio.launchSession().on (trackId);
        model::Track* owner = nullptr;
        const auto selected = studio.selectedClip();
        const auto* clip = selected != model::invalidId ? studio.project().findClip (selected, &owner) : nullptr;
        const bool canPut = clip != nullptr && owner != nullptr && owner->id == trackId && model::launch::canHold (studio.project(), *clip);

        juce::PopupMenu m;
        m.addItem (1, playing != nullptr && playing->slot == slot ? "Stop" : "Launch", full);
        m.addItem (2, "Stop this track", playing != nullptr);
        m.addSeparator();
        m.addItem (3, full ? "Replace with the selected clip" : "Put the selected clip here", canPut);
        m.addItem (4, "Clear slot", full);
        if (! canPut)
        {
            m.addSeparator();
            m.addItem (5, "Select a clip on this track in the arrangement to put it here", false);
        }
        juce::Component::SafePointer<LaunchView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options(), [safe, trackId, slot, selected] (int r)
        {
            if (safe == nullptr)
                return;
            auto& st = safe->studio;
            if (r == 1)      st.launchSlot (trackId, slot);
            else if (r == 2) st.stopLaunchTrack (trackId);
            else if (r == 3) st.putClipInSlot (selected, slot);
            else if (r == 4) st.clearLaunchSlot (trackId, slot);
        });
    }

    void LaunchView::showOptionsMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "Fill empty slots from the arrangement");
        m.addItem (2, "Keep what I play in the arrangement", true, studio.project().keepPerformance);
        juce::Component::SafePointer<LaunchView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&optionsButton), [safe] (int r)
        {
            if (safe == nullptr)
                return;
            if (r == 1)      safe->studio.fillLaunchSlots();
            else if (r == 2) safe->studio.setKeepPerformance (! safe->studio.project().keepPerformance);
        });
    }

    void LaunchView::mouseMove (const juce::MouseEvent& e)
    {
        int row = -2, slot = -2;
        if (! hit (e.getPosition(), row, slot))
            row = slot = -2;
        if (row != hoverRow || slot != hoverSlot)
        {
            hoverRow = row;
            hoverSlot = slot;
            repaint();
        }
    }

    void LaunchView::mouseExit (const juce::MouseEvent&)
    {
        hoverRow = hoverSlot = -2;
        repaint();
    }

    void LaunchView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
    {
        const auto maxFirst = std::max (0, static_cast<int> (rows().size()) - visibleRows());
        const auto step = wheel.deltaY < 0.0f ? 1 : wheel.deltaY > 0.0f ? -1 : 0;
        const auto next = std::clamp (firstRow + step, 0, maxFirst);
        if (next != firstRow)
        {
            firstRow = next;
            repaint();
        }
    }

    bool LaunchView::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            studio.stopAllLaunches();
            return true;
        }
        return false;
    }
}
