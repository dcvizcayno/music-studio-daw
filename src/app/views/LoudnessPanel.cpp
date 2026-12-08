#include "LoudnessPanel.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int pad = 16;
        constexpr int rowHeight = 22;

        std::vector<Segmented::Item> targetItems()
        {
            std::vector<Segmented::Item> items;
            for (const auto& t : LoudnessPanel::targets())
                items.push_back ({ juce::String (t.label), {}, juce::String (t.purpose) });
            return items;
        }

        juce::String lufsText (float v, const char* unit)
        {
            return v <= dsp::LoudnessReading::silence + 0.1f ? juce::String ("--") : juce::String (v, 1) + " " + unit;
        }
    }

    const std::array<LoudnessPanel::Target, 3>& LoudnessPanel::targets()
    {
        static const std::array<Target, 3> list { {
            { -14.0f, "-14 LUFS", "Streaming (Spotify, YouTube, Tidal)" },
            { -16.0f, "-16 LUFS", "Apple Music and podcasts" },
            { -23.0f, "-23 LUFS", "Broadcast (EBU R 128)" },
        } };
        return list;
    }

    juce::String LoudnessPanel::distanceText (float integrated, float target)
    {
        if (integrated <= dsp::LoudnessReading::silence + 0.1f)
            return "Play to measure";
        const auto d = integrated - target;
        if (std::abs (d) < 0.05f)
            return "On target";
        return juce::String (std::abs (d), 1) + (d > 0.0f ? " LU above target" : " LU below target");
    }

    LoudnessPanel::LoudnessPanel (Studio& s) : studio (s), targetChoice (targetItems())
    {
        int selected = 0;
        for (size_t i = 0; i < targets().size(); ++i)
            if (std::abs (targets()[i].lufs - studio.loudnessTarget()) < 0.05f)
                selected = static_cast<int> (i);
        targetChoice.setSelected (selected);
        targetChoice.onChange = [this] (int i)
        {
            studio.setLoudnessTarget (targets()[static_cast<size_t> (std::clamp (i, 0, 2))].lufs);
            repaint();
        };
        addAndMakeVisible (targetChoice);

        resetButton.setTooltip ("Start a fresh measurement now (playing from a stop also does this)");
        resetButton.onClick = [this]
        {
            studio.player().resetLoudness();
            studio.setMessage ("Loudness reading restarted");
        };
        addAndMakeVisible (resetButton);

        setSize (300, 352);
        startTimerHz (10);
    }

    void LoudnessPanel::open (Studio& studio, juce::Component& anchor, juce::Rectangle<int> areaInAnchor)
    {
        auto* top = anchor.getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::make_unique<LoudnessPanel> (studio), top->getLocalArea (&anchor, areaInAnchor), top);
    }

    void LoudnessPanel::resized()
    {
        auto r = getLocalBounds().reduced (pad);
        auto bottom = r.removeFromBottom (size::controlHeight);
        resetButton.setBounds (bottom.removeFromRight (80));
        r.removeFromBottom (space::sm);
        targetChoice.setBounds (r.removeFromBottom (size::controlHeight));
    }

    void LoudnessPanel::paint (juce::Graphics& g)
    {
        if (findParentComponentOfClass<juce::CallOutBox>() == nullptr)
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), size::radius);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), size::radius, 1.0f);
        }
        const auto reading = studio.player().loudnessReading();
        const auto target = studio.loudnessTarget();

        auto r = getLocalBounds().reduced (pad);
        g.setColour (colour::text);
        g.setFont (displayFont (type::display));
        g.drawText ("Loudness", r.removeFromTop (26), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawText ("Master, EBU R 128. Each playback starts a fresh reading.", r.removeFromTop (18), juce::Justification::centredLeft, true);
        r.removeFromTop (space::sm);

        // The integrated reading and its distance to the target.
        auto hero = r.removeFromTop (40);
        g.setColour (colour::text);
        g.setFont (monoFont (28.0f));
        g.drawText (lufsText (reading.integrated, ""), hero.removeFromLeft (120), juce::Justification::centredLeft);
        const auto measured = reading.integrated > dsp::LoudnessReading::silence + 0.1f;
        const auto onTarget = measured && std::abs (reading.integrated - target) <= 1.0f;
        g.setColour (! measured ? colour::textFaint : onTarget ? colour::success : colour::warning);
        g.setFont (font (type::label, Weight::medium));
        g.drawText (distanceText (reading.integrated, target), hero, juce::Justification::centredRight, true);
        r.removeFromTop (space::sm);

        auto row = [&] (const juce::String& label, const juce::String& value, juce::Colour valueColour, const juce::String& note = {})
        {
            auto line = r.removeFromTop (rowHeight);
            g.setColour (colour::hairline);
            g.fillRect (line.removeFromBottom (1));
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText (label, line, juce::Justification::centredLeft);
            if (note.isNotEmpty())
            {
                g.setColour (valueColour);
                g.setFont (font (type::caption, Weight::medium));
                g.drawText (note, line.withTrimmedLeft (90).withTrimmedRight (90), juce::Justification::centredRight, true);
            }
            g.setColour (valueColour);
            g.setFont (monoFont (type::label));
            g.drawText (value, line, juce::Justification::centredRight);
        };
        row ("Momentary", lufsText (reading.momentary, "LUFS"), colour::text);
        row ("Short-term", lufsText (reading.shortTerm, "LUFS"), colour::text);
        row ("Integrated", lufsText (reading.integrated, "LUFS"), colour::text);
        row ("Range", measured && reading.range > 0.0f ? juce::String (reading.range, 1) + " LU" : juce::String ("--"), colour::text);
        const auto overPeak = reading.truePeakDb >= truePeakLimit;
        row ("True peak", reading.truePeakDb <= -69.9f ? juce::String ("--") : juce::String (reading.truePeakDb, 1) + " dBTP",
             reading.truePeakDb > 0.0f ? colour::danger : overPeak ? colour::warning : colour::text,
             overPeak ? juce::String ("Over -1 dBTP") : juce::String());

        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::medium));
        g.drawText ("TARGET", targetChoice.getBounds().translated (0, -20).withHeight (16), juce::Justification::centredLeft);
        g.setFont (font (type::caption));
        const auto& t = targets()[static_cast<size_t> (std::clamp (targetChoice.getSelected(), 0, 2))];
        g.setColour (colour::textDim);
        g.drawText (t.purpose, getLocalBounds().reduced (pad).removeFromBottom (size::controlHeight).withTrimmedRight (88),
                    juce::Justification::centredLeft, true);
    }
}
