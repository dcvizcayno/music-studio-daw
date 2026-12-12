#include "KeyPanel.h"
#include "ChordEditing.h"

#include <ms/model/Scales.h>

namespace ms::app
{
    using namespace ui;
    namespace h = model::harmony;
    namespace sc = model::scale;

    namespace
    {
        constexpr int pad = 16;
        constexpr float innerShare = 0.62f;   // inner ring's outer radius / wheel radius
        constexpr float holeShare = 0.32f;    // centre hole / wheel radius

        juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        juce::String signatureText (sc::SongKey k)
        {
            const auto f = sc::keySignatureFifths (k);
            if (f == 0) return "No sharps or flats";
            const auto n = std::abs (f);
            return juce::String (n) + (f > 0 ? (n == 1 ? " sharp" : " sharps") : (n == 1 ? " flat" : " flats"));
        }

        /** The relative minor of the major key on an outer segment. */
        int minorTonicAtSegment (int segment) noexcept { return (KeyPanel::tonicAtSegment (segment) + 9) % 12; }

        juce::String barText (const model::Project& p, double beat)
        {
            return "bar " + juce::String (static_cast<int> (std::floor (beat / p.beatsPerBar() + 1.0e-9)) + 1);
        }
    }

    KeyPanel::KeyPanel (Studio& s, double b)
        : studio (s), beat (std::max (0.0, b)),
          keepSwitch ({ { "Keep the shape", {}, "Chords keep their numbers, so they move to the new key" },
                        { "Keep the sound", {}, "Chords keep their notes; their numbers are written again in the new key" } }),
          scopeSwitch ({ { "Whole song", {}, "Change the song key (before any key change)" },
                         { "From " + barText (s.project(), std::max (0.0, b)), {}, "Change the key from here to the next key change" } })
    {
        // Start on the chord's bar when there is one past the start; else the song key.
        scopeSwitch.setSelected (beat > 0.0 ? 1 : 0);
        scopeSwitch.setVisible (beat > 0.0);
        scopeSwitch.onChange = [this] (int) { scopeChanged(); };
        addAndMakeVisible (scopeSwitch);
        current = h::keyAt (studio.project(), where());
        chosen = current;
        keepSwitch.setSelected (0);
        addAndMakeVisible (keepSwitch);
        for (auto* btn : { &removeButton, &cancelButton, &applyButton })
            addAndMakeVisible (*btn);
        applyButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        applyButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        removeButton.setTooltip ("This stretch then follows the key before it");
        removeButton.onClick = [this]
        {
            if (const auto* k = h::keyChangeAt (studio.project(), where()); k != nullptr && where() > 0.0)
            {
                const auto id = k->id;
                const auto keep = keepSwitch.getSelected() == 1 ? h::KeepMode::sound : h::KeepMode::shape;
                studio.checkpoint();
                if (h::removeKeyChange (studio.project(), id, keep))
                {
                    chords::finishEdit (studio);
                    studio.setMessage ("Removed the key change at " + barText (studio.project(), beat));
                }
            }
            close();
        };
        cancelButton.onClick = [this] { close(); };
        applyButton.onClick = [this] { apply(); close(); };
        refreshButtons();
        setSize (620, 500);
    }

    void KeyPanel::open (Studio& studio, juce::Component& anchor, juce::Rectangle<int> areaInAnchor, double beat)
    {
        auto* top = anchor.getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::make_unique<KeyPanel> (studio, beat), top->getLocalArea (&anchor, areaInAnchor), top);
    }

    void KeyPanel::scopeChanged()
    {
        current = h::keyAt (studio.project(), where());
        chosen = current;
        refreshButtons();
        repaint();
    }

    void KeyPanel::refreshButtons()
    {
        const auto& song = studio.project();
        removeButton.setVisible (where() > 0.0 && h::keyChangeAt (song, where()) != nullptr);
        const bool songHasKey = sc::songKeyOf (song).has_value();
        applyButton.setEnabled (! (chosen == current) || (where() <= 0.0 && ! songHasKey));
        keepSwitch.setVisible (! song.chords.empty());
    }

    void KeyPanel::apply()
    {
        const auto keep = keepSwitch.getSelected() == 1 ? h::KeepMode::sound : h::KeepMode::shape;
        studio.checkpoint();
        const auto from = where();
        if (h::setKeyFrom (studio.project(), from, chosen, keep))
        {
            chords::finishEdit (studio);
            const auto label = from <= 0.0 ? juce::String ("Song key") : "Key from " + barText (studio.project(), from);
            studio.setMessage (label + ": " + text (sc::songKeyName (chosen))
                               + (keep == h::KeepMode::sound ? " (chords keep their sound)" : ""));
        }
        else
            studio.setMessage ("The key is already " + text (sc::songKeyName (chosen)) + " there");
        current = h::keyAt (studio.project(), from);
        refreshButtons();
    }

    void KeyPanel::close()
    {
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

    void KeyPanel::resized()
    {
        auto r = getLocalBounds().reduced (pad);
        titleArea = r.removeFromTop (24);
        if (scopeSwitch.isVisible())
            scopeSwitch.setBounds (titleArea.withTrimmedLeft (titleArea.getWidth() - 240));
        r.removeFromTop (space::sm);
        auto footer = r.removeFromBottom (size::controlHeight);
        applyButton.setBounds (footer.removeFromRight (96));
        footer.removeFromRight (space::sm);
        cancelButton.setBounds (footer.removeFromRight (88));
        footer.removeFromRight (space::sm);
        removeButton.setBounds (footer.removeFromRight (128));
        r.removeFromBottom (space::md);
        auto keepRow = r.removeFromBottom (size::controlHeight);
        keepRow.removeFromLeft (150);   // label "Chords after it"
        keepSwitch.setBounds (keepRow.removeFromLeft (std::min (300, keepRow.getWidth())));
        r.removeFromBottom (space::sm);
        previewArea = r.removeFromBottom (20);
        r.removeFromBottom (space::sm);
        const auto side = std::min (r.getHeight(), 250);
        wheelArea = r.removeFromLeft (side).withSizeKeepingCentre (side, side).toFloat();
        r.removeFromLeft (space::lg);
        scaleArea = r;
    }

    int KeyPanel::segmentAt (juce::Point<float> pt) const
    {
        const auto c = wheelArea.getCentre();
        const auto radius = wheelArea.getWidth() * 0.5f;
        const auto d = pt.getDistanceFrom (c);
        if (d > radius || d < radius * holeShare)
            return -1;
        // Angle clockwise from 12 o'clock; each segment is centred on its 30-degree slot.
        auto angle = std::atan2 (pt.x - c.x, c.y - pt.y);
        if (angle < 0.0f) angle += juce::MathConstants<float>::twoPi;
        const auto segment = static_cast<int> (std::floor (angle / (juce::MathConstants<float>::twoPi / 12.0f) + 0.5f)) % 12;
        return d >= radius * innerShare ? segment : 12 + segment;
    }

    int KeyPanel::scaleRowAt (juce::Point<int> pt) const
    {
        auto rows = scaleArea.withTrimmedTop (20);
        if (! rows.contains (pt))
            return -1;
        const auto i = (pt.y - rows.getY()) / scaleRowHeight;
        return i < sc::modeCount ? i : -1;
    }

    void KeyPanel::mouseMove (const juce::MouseEvent& e)
    {
        const auto s = segmentAt (e.position);
        const auto row = scaleRowAt (e.getPosition());
        const auto h2 = s >= 0 ? s : (row >= 0 ? 100 + row : -1);
        if (h2 != hover) { hover = h2; repaint(); }
    }

    void KeyPanel::mouseDown (const juce::MouseEvent& e)
    {
        if (const auto s = segmentAt (e.position); s >= 0)
        {
            const bool inner = s >= 12;
            const auto seg = s % 12;
            // The ring picks the tonic; the scale stays when it has the ring's kind of third.
            auto mode = chosen.mode;
            if (inner != sc::hasMinorThird (mode))
                mode = inner ? sc::Mode::minor : sc::Mode::major;
            choose ({ inner ? minorTonicAtSegment (seg) : tonicAtSegment (seg), mode });
            return;
        }
        if (const auto row = scaleRowAt (e.getPosition()); row >= 0)
            choose ({ chosen.tonic, static_cast<sc::Mode> (row) });
    }

    void KeyPanel::paint (juce::Graphics& g)
    {
        const auto& song = studio.project();
        g.fillAll (colour::raised);

        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        const auto title = where() <= 0.0 ? juce::String ("Song key") : "Key from " + barText (song, where());
        g.drawText (title, titleArea.withWidth (170), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        auto nowArea = titleArea.withTrimmedLeft (170);
        if (scopeSwitch.isVisible())
            nowArea.setRight (scopeSwitch.getX() - space::sm);
        g.drawText ("Now " + text (sc::songKeyName (current)), nowArea, juce::Justification::centredLeft, true);

        // Circle of fifths: majors outside, relative minors inside.
        const auto c = wheelArea.getCentre();
        const auto radius = wheelArea.getWidth() * 0.5f;
        const auto slot = juce::MathConstants<float>::twoPi / 12.0f;
        const bool chosenMinor = sc::hasMinorThird (chosen.mode);
        for (int ring = 0; ring < 2; ++ring)
        {
            const auto outerR = ring == 0 ? radius : radius * innerShare;
            const auto innerR = ring == 0 ? radius * innerShare : radius * holeShare;
            for (int seg = 0; seg < 12; ++seg)
            {
                const auto tonic = ring == 0 ? tonicAtSegment (seg) : minorTonicAtSegment (seg);
                const bool isChosen = chosen.tonic == tonic && (ring == 1) == chosenMinor;
                const bool isCurrent = current.tonic == tonic && (ring == 1) == sc::hasMinorThird (current.mode);
                const bool isHover = hover == seg + ring * 12;
                juce::Path p;
                const auto a0 = static_cast<float> (seg) * slot - slot * 0.5f;
                p.addCentredArc (c.x, c.y, outerR, outerR, 0.0f, a0, a0 + slot, true);
                p.addCentredArc (c.x, c.y, innerR, innerR, 0.0f, a0 + slot, a0, false);
                p.closeSubPath();
                g.setColour (isChosen ? colour::accent : isHover ? colour::controlHover : (ring == 0 ? colour::control : colour::panel));
                g.fillPath (p);
                g.setColour (colour::raised);
                g.strokePath (p, juce::PathStrokeType (1.5f));
                if (isCurrent && ! isChosen)
                {
                    g.setColour (colour::accent);
                    g.strokePath (p, juce::PathStrokeType (2.0f));
                }
                const auto mid = (outerR + innerR) * 0.5f;
                const auto angle = static_cast<float> (seg) * slot;
                const auto lp = juce::Point<float> (c.x + mid * std::sin (angle), c.y - mid * std::cos (angle));
                const auto name = ring == 0 ? text (sc::songKeyText ({ tonic, sc::Mode::major }))
                                            : text (sc::songKeyText ({ tonic, sc::Mode::minor }));
                g.setColour (isChosen ? colour::onAccent : (ring == 0 ? colour::text : colour::textDim));
                g.setFont (font (ring == 0 ? type::body : type::label, ring == 0 ? Weight::semibold : Weight::medium));
                g.drawText (name, juce::Rectangle<float> (44.0f, 18.0f).withCentre (lp), juce::Justification::centred);
            }
        }
        // Centre: the chosen key's signature.
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawFittedText (signatureText (chosen), juce::Rectangle<float> (radius * holeShare * 1.7f, 32.0f).withCentre (c).toNearestInt(),
                          juce::Justification::centred, 2);

        // Scales
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::medium));
        g.drawText ("SCALE ON " + text (sc::songKeyText ({ chosen.tonic, sc::Mode::major })).toUpperCase(),
                    scaleArea.withHeight (16), juce::Justification::centredLeft);
        auto rows = scaleArea.withTrimmedTop (20);
        for (int i = 0; i < sc::modeCount; ++i)
        {
            const auto mode = static_cast<sc::Mode> (i);
            auto row = rows.removeFromTop (scaleRowHeight);
            const bool isChosen = chosen.mode == mode;
            if (isChosen || hover == 100 + i)
            {
                g.setColour (isChosen ? colour::accentSoft : colour::controlHover);
                g.fillRoundedRectangle (row.toFloat().reduced (0.0f, 1.0f), size::radiusSmall);
            }
            if (isChosen)
            {
                g.setColour (colour::accent);
                g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ static_cast<float> (row.getX() + 9), static_cast<float> (row.getCentreY()) }));
            }
            auto t = row.withTrimmedLeft (20);
            g.setColour (colour::text);
            g.setFont (font (type::label, isChosen ? Weight::semibold : Weight::regular));
            g.drawText (text (sc::modeName (mode)), t.removeFromLeft (118), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawFittedText (text (sc::modeMood (mode)), t.reduced (0, 1), juce::Justification::centredLeft, 2, 0.9f);
        }

        // The chosen key's own chords
        juce::String chordsText;
        for (int d = 0; d < 7; ++d)
            chordsText << (d > 0 ? "  " : "") << text (h::chordName (h::diatonic (d), chosen));
        g.setColour (colour::text);
        g.setFont (font (type::label, Weight::medium));
        g.drawText (text (sc::songKeyName (chosen)), previewArea.withWidth (150), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (chordsText, previewArea.withTrimmedLeft (150), juce::Justification::centredLeft, true);

        if (keepSwitch.isVisible())
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText ("Chords after it", keepSwitch.getBounds().withX (pad).withWidth (140), juce::Justification::centredLeft);
        }
    }
}
