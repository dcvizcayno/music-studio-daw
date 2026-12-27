#include "AutomationClipEditor.h"
#include "AutomationUi.h"

#include <ms/model/AutomationClips.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int pad = 16;
        constexpr int headerHeight = 56;
        constexpr int footerHeight = 40;
        constexpr float pointRadius = 4.5f;
        constexpr float hitRadius = 9.0f;
        constexpr int lengthsInBars[] { 1, 2, 4, 8, 16, 32 };

        juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    }

    AutomationClipEditor::AutomationClipEditor (Studio& s, model::Id curve, model::Id clip)
        : studio (s), curveId (curve), clipId (clip)
    {
        title.setFont (font (type::title, Weight::semibold));
        title.setColour (juce::Label::textColourId, colour::text);
        title.setEditable (false, true, false);
        title.setTooltip ("Double-click to rename");
        title.onTextChange = [this]
        {
            const auto name = title.getText().trim().substring (0, 64).toStdString();
            if (auto* c = this->curve(); c != nullptr && ! name.empty() && name != c->name)
            {
                studio.checkpoint();
                c->name = model::autoclips::uniqueName (studio.project(), name);
                studio.changed();
            }
        };
        addAndMakeVisible (title);

        for (const auto bars : lengthsInBars)
            lengthBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);
        lengthBox.setTooltip ("How long the curve is. Points past a shorter length move to its end.");
        lengthBox.onChange = [this]
        {
            auto* c = this->curve();
            const auto bars = lengthBox.getSelectedId();
            if (c == nullptr || bars <= 0)
                return;
            const auto beats = bars * studio.project().beatsPerBar();
            if (std::abs (beats - c->lengthBeats) < 1.0e-9)
                return;
            studio.checkpoint();
            c->lengthBeats = beats;
            for (auto& pt : c->points)
                pt.beat = std::min (pt.beat, beats);
            studio.changed();
        };
        addAndMakeVisible (lengthBox);

        if (const auto* c = this->curve())
            title.setText (text (c->name), juce::dontSendNotification);
        refreshLength();
        studio.addListener (this);
        setSize (640, 300);
    }

    AutomationClipEditor::~AutomationClipEditor()
    {
        studio.removeListener (this);
    }

    void AutomationClipEditor::open (Studio& studio, juce::Component& anchor, juce::Rectangle<int> areaInAnchor, model::Id clipId)
    {
        const auto* clip = studio.project().findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::automation || studio.project().findAutomationClip (clip->automationId) == nullptr)
            return;
        auto* top = anchor.getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::make_unique<AutomationClipEditor> (studio, clip->automationId, clipId),
                                                top->getLocalArea (&anchor, areaInAnchor), top);
    }

    const model::AutomationClip* AutomationClipEditor::curve() const { return studio.project().findAutomationClip (curveId); }
    model::AutomationClip* AutomationClipEditor::curve() { return studio.project().findAutomationClip (curveId); }

    void AutomationClipEditor::refreshLength()
    {
        const auto* c = curve();
        if (c == nullptr)
            return;
        const auto bars = juce::roundToInt (c->lengthBeats / std::max (1.0e-6, studio.project().beatsPerBar()));
        lengthBox.setSelectedId (bars, juce::dontSendNotification);
        if (lengthBox.getSelectedId() == 0)
            lengthBox.setText (juce::String (c->lengthBeats / studio.project().beatsPerBar(), 2) + " bars", juce::dontSendNotification);
    }

    juce::Rectangle<float> AutomationClipEditor::plot() const
    {
        return getLocalBounds().reduced (pad).withTrimmedTop (headerHeight).withTrimmedBottom (footerHeight).toFloat();
    }

    juce::Point<float> AutomationClipEditor::toScreen (const model::AutomationPoint& pt) const
    {
        const auto* c = curve();
        const auto area = plot();
        if (c == nullptr)
            return area.getCentre();
        const auto lane = c->asLane();
        const auto x = area.getX() + static_cast<float> (pt.beat / std::max (1.0e-6, c->lengthBeats)) * area.getWidth();
        const auto y = area.getBottom() - automation::toNorm (studio.project(), lane, pt.value) * area.getHeight();
        return { x, y };
    }

    double AutomationClipEditor::beatAtX (float x) const
    {
        const auto* c = curve();
        const auto area = plot();
        if (c == nullptr || area.getWidth() <= 0.0f)
            return 0.0;
        return juce::jlimit (0.0, c->lengthBeats, static_cast<double> ((x - area.getX()) / area.getWidth()) * c->lengthBeats);
    }

    float AutomationClipEditor::valueAtY (float y) const
    {
        const auto* c = curve();
        const auto area = plot();
        if (c == nullptr || area.getHeight() <= 0.0f)
            return 0.0f;
        const auto norm = juce::jlimit (0.0f, 1.0f, (area.getBottom() - y) / area.getHeight());
        return automation::fromNorm (studio.project(), c->asLane(), norm);
    }

    int AutomationClipEditor::pointAt (juce::Point<float> p) const
    {
        const auto* c = curve();
        if (c == nullptr)
            return -1;
        for (int i = static_cast<int> (c->points.size()) - 1; i >= 0; --i)
            if (toScreen (c->points[static_cast<size_t> (i)]).getDistanceFrom (p) <= hitRadius)
                return i;
        return -1;
    }

    void AutomationClipEditor::resized()
    {
        auto r = getLocalBounds().reduced (pad);
        auto header = r.removeFromTop (headerHeight);
        title.setBounds (header.removeFromTop (24).withTrimmedLeft (-4));
        auto footer = r.removeFromBottom (footerHeight);
        lengthBox.setBounds (footer.removeFromRight (120).withSizeKeepingCentre (120, 28));
    }

    void AutomationClipEditor::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto* c = curve();
        auto r = getLocalBounds().reduced (pad);
        auto header = r.removeFromTop (headerHeight).withTrimmedTop (26);
        if (c == nullptr)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawText ("This curve was removed.", r, juce::Justification::centred);
            return;
        }
        const auto& song = studio.project();
        const auto lane = c->asLane();
        const auto uses = model::autoclips::uses (song, curveId);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        auto what = automation::isPlayable (song, lane) ? automation::name (song, lane) : juce::String ("Its control is gone: it plays nothing");
        what << "   " << uses << (uses == 1 ? " clip plays it" : " clips play it");
        g.drawText (what, header, juce::Justification::centredLeft, true);

        // The plot: bars and beats, then the curve and its points.
        const auto area = plot();
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (area, size::radiusSmall);
        const auto beatsPerBar = std::max (1.0e-6, song.beatsPerBar());
        for (double beat = 0.0; beat <= c->lengthBeats + 1.0e-9; beat += 1.0)
        {
            const auto x = area.getX() + static_cast<float> (beat / c->lengthBeats) * area.getWidth();
            const bool bar = std::fmod (beat + 1.0e-9, beatsPerBar) < 1.0e-6;
            g.setColour (bar ? colour::line : colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), area.getY(), area.getBottom());
        }
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());

        const auto tint = c->colour != 0 ? juce::Colour (c->colour) : colour::accent;
        juce::Path path;
        const auto steps = juce::jmax (2, juce::roundToInt (area.getWidth()));
        for (int i = 0; i <= steps; ++i)
        {
            const auto beat = c->lengthBeats * i / steps;
            const auto x = area.getX() + area.getWidth() * static_cast<float> (i) / static_cast<float> (steps);
            const auto y = area.getBottom() - automation::toNorm (song, lane, c->valueAt (beat)) * area.getHeight();
            if (i == 0) path.startNewSubPath (x, y);
            else path.lineTo (x, y);
        }
        auto fill = path;
        fill.lineTo (area.getRight(), area.getBottom());
        fill.lineTo (area.getX(), area.getBottom());
        fill.closeSubPath();
        g.setColour (tint.withAlpha (0.14f));
        g.fillPath (fill);
        g.setColour (tint);
        g.strokePath (path, juce::PathStrokeType (1.6f));

        for (int i = 0; i < static_cast<int> (c->points.size()); ++i)
        {
            const auto p = toScreen (c->points[static_cast<size_t> (i)]);
            const bool active = i == hoverIndex || i == dragIndex;
            g.setColour (colour::canvas);
            g.fillEllipse (p.x - pointRadius, p.y - pointRadius, pointRadius * 2.0f, pointRadius * 2.0f);
            g.setColour (active ? colour::text : tint);
            g.drawEllipse (p.x - pointRadius, p.y - pointRadius, pointRadius * 2.0f, pointRadius * 2.0f, active ? 2.0f : 1.5f);
        }

        for (size_t i = 0; i + 1 < c->points.size(); ++i)
            if (const auto h = automation::tensionHandle (song, lane, i, toScreen (c->points[i]), toScreen (c->points[i + 1]), area))
            {
                g.setColour (colour::canvas);
                g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (*h));
                g.setColour (tint);
                g.drawEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (*h), 1.2f);
            }

        // The value under the pointer or being dragged.
        const auto shown = dragIndex >= 0 ? dragIndex : hoverIndex;
        if (shown >= 0 && shown < static_cast<int> (c->points.size()))
        {
            const auto& pt = c->points[static_cast<size_t> (shown)];
            const auto label = automation::valueText (song, lane, pt.value) + "  at beat " + juce::String (pt.beat + 1.0, 2);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (label, area.reduced (8.0f).removeFromTop (16.0f), juce::Justification::topRight, false);
        }

        auto footer = getLocalBounds().reduced (pad).removeFromBottom (footerHeight);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText ("Click to add a point, drag to move it (Shift: no snap), drag a small ring to bend, right-click for shapes",
                    footer.withTrimmedRight (132), juce::Justification::centredLeft, true);
    }

    void AutomationClipEditor::mouseMove (const juce::MouseEvent& e)
    {
        const auto i = pointAt (e.position);
        if (i != hoverIndex)
        {
            hoverIndex = i;
            repaint();
        }
    }

    void AutomationClipEditor::mouseExit (const juce::MouseEvent&)
    {
        hoverIndex = -1;
        repaint();
    }

    void AutomationClipEditor::mouseDown (const juce::MouseEvent& e)
    {
        auto* c = curve();
        if (c == nullptr || ! plot().expanded (hitRadius).contains (e.position))
            return;
        dragged = false;
        dragIndex = pointAt (e.position);
        bendIndex = -1;
        if (e.mods.isPopupMenu())
        {
            // On a point, or anywhere on the segment that follows one.
            auto index = dragIndex;
            if (index < 0)
                for (int i = 0; i + 1 < static_cast<int> (c->points.size()); ++i)
                    if (const auto b = beatAtX (e.position.x); b >= c->points[static_cast<size_t> (i)].beat && b < c->points[static_cast<size_t> (i) + 1].beat)
                        index = i;
            if (index >= 0)
                showPointMenu (index);
            dragIndex = -1;
            return;
        }
        if (dragIndex < 0)
        {
            const auto lane = c->asLane();
            for (size_t i = 0; i + 1 < c->points.size(); ++i)
                if (const auto h = automation::tensionHandle (studio.project(), lane, i, toScreen (c->points[i]), toScreen (c->points[i + 1]), plot());
                    h && h->getDistanceFrom (e.position) <= hitRadius)
                {
                    bendIndex = static_cast<int> (i);
                    bendStart = c->points[i].curve;
                    return;
                }
        }
        if (dragIndex < 0 && c->points.size() < model::AutomationClip::maxPoints)
        {
            // A new point on the curve's grid.
            auto beat = beatAtX (e.position.x);
            if (! e.mods.isShiftDown())
                beat = juce::jlimit (0.0, c->lengthBeats, std::round (beat * 4.0) / 4.0);
            studio.checkpoint();
            model::AutomationPoint pt { beat, valueAtY (e.position.y), 0.0f };
            auto at = std::upper_bound (c->points.begin(), c->points.end(), beat,
                                        [] (double b, const model::AutomationPoint& p) { return b < p.beat; });
            dragIndex = static_cast<int> (at - c->points.begin());
            c->points.insert (at, pt);
            dragged = true;
            studio.changed();
        }
        repaint();
    }

    void AutomationClipEditor::mouseDrag (const juce::MouseEvent& e)
    {
        auto* c = curve();
        if (c != nullptr && bendIndex >= 0 && bendIndex + 1 < static_cast<int> (c->points.size()))
        {
            if (! dragged)
            {
                if (e.getDistanceFromDragStart() < 2)
                    return;
                studio.checkpoint();
                dragged = true;
            }
            auto& a = c->points[static_cast<size_t> (bendIndex)];
            const auto up = static_cast<float> (-e.getDistanceFromDragStartY()) / plot().getHeight();
            a.curve = automation::draggedTension (a, c->points[static_cast<size_t> (bendIndex) + 1], bendStart, up);
            studio.changed();
            return;
        }
        if (c == nullptr || dragIndex < 0 || dragIndex >= static_cast<int> (c->points.size()))
            return;
        if (! dragged)
        {
            if (e.getDistanceFromDragStart() < 2)
                return;
            studio.checkpoint();
            dragged = true;
        }
        const auto i = static_cast<size_t> (dragIndex);
        auto beat = beatAtX (e.position.x);
        if (! e.mods.isShiftDown())
            beat = std::round (beat * 4.0) / 4.0;
        // A point stays between its neighbours.
        const auto lo = i > 0 ? c->points[i - 1].beat : 0.0;
        const auto hi = i + 1 < c->points.size() ? c->points[i + 1].beat : c->lengthBeats;
        c->points[i].beat = juce::jlimit (lo, hi, beat);
        c->points[i].value = valueAtY (e.position.y);
        studio.changed();
    }

    void AutomationClipEditor::mouseUp (const juce::MouseEvent&)
    {
        dragIndex = bendIndex = -1;
        dragged = false;
        repaint();
    }

    void AutomationClipEditor::mouseDoubleClick (const juce::MouseEvent& e)
    {
        auto* c = curve();
        const auto i = pointAt (e.position);
        if (c == nullptr || i < 0 || c->points.size() <= 1)
            return;   // a curve keeps at least one point
        studio.checkpoint();
        c->points.erase (c->points.begin() + i);
        hoverIndex = dragIndex = -1;
        studio.changed();
    }

    void AutomationClipEditor::showPointMenu (int index)
    {
        const auto* c = curve();
        if (c == nullptr)
            return;
        const bool last = index + 1 >= static_cast<int> (c->points.size());
        juce::PopupMenu m;
        m.addSectionHeader ("Shape to the next point");
        automation::addShapeItems (m, c->points[static_cast<size_t> (index)].shape, 10, ! last);
        m.addItem (1, "Reset tension", ! last && std::abs (c->points[static_cast<size_t> (index)].curve) > 1.0e-4f);
        m.addSeparator();
        m.addItem (4, "Remove point", c->points.size() > 1);
        juce::Component::SafePointer<AutomationClipEditor> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe, index] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto* cv = safe->curve();
            if (cv == nullptr || index >= static_cast<int> (cv->points.size()))
                return;
            safe->studio.checkpoint();
            if (r == 4)
                cv->points.erase (cv->points.begin() + index);
            else if (r == 1)
                cv->points[static_cast<size_t> (index)].curve = 0.0f;
            else
                cv->points[static_cast<size_t> (index)].shape = static_cast<model::AutomationShape> (r - 10);
            safe->studio.changed();
        });
    }
}
