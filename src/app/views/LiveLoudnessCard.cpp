#include "LiveLoudnessCard.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        struct FigureText { const char* label; const char* unit; float share; };
        /** Range needs less room: it is never negative. */
        constexpr std::array<FigureText, LiveLoudnessCard::numFigures> figureTexts { {
            { "Integrated", "LUFS", 0.27f }, { "Short-term", "LUFS", 0.27f }, { "Momentary", "LUFS", 0.27f }, { "Range", "LU", 0.19f } } };

        bool heard (float lufs) { return lufs > dsp::LoudnessReading::silence + 0.1f; }
        juce::String lufsText (float v) { return heard (v) ? juce::String (v, 1) : juce::String ("--"); }

        int widthOf (const juce::Font& f, const juce::String& text) { return juce::GlyphArrangement::getStringWidthInt (f, text); }
    }

    LiveLoudnessCard::LiveLoudnessCard (Studio& s) : studio (s)
    {
        setTitle ("Live loudness");
        setTooltip ("The master's loudness while the song plays (EBU R 128). Integrated is the whole playback so far, short-term the last 3 seconds, "
                    "momentary the last 0.4 seconds, and range how much the loudness varies. Playing from a stop starts a fresh reading.");
        refresh();
    }

    void LiveLoudnessCard::updateTimer()
    {
        if (isShowing())
        {
            refresh();
            startTimerHz (10);
        }
        else
        {
            stopTimer();
        }
    }

    void LiveLoudnessCard::setTarget (float lufs)
    {
        target = lufs;
        refresh();
    }

    void LiveLoudnessCard::refresh()
    {
        const auto r = studio.player().loudnessReading();
        const bool measured = heard (r.integrated);
        std::array<Shown, numFigures> now;

        now[integrated].value = lufsText (r.integrated);
        const auto diff = std::round ((r.integrated - target) * 10.0f) / 10.0f;
        now[integrated].note = ! measured ? "target " + juce::String (target, 1)
                                          : (diff > 0.0f ? "+" : "") + juce::String (diff == 0.0f ? 0.0f : diff, 1) + " LU vs target";
        now[shortTerm] = { lufsText (r.shortTerm), "max " + lufsText (r.maxShortTerm) };
        now[momentary] = { lufsText (r.momentary), "max " + lufsText (r.maxMomentary) };
        // The range needs three seconds of sound; the first full short-term value marks that point.
        now[range].value = heard (r.maxShortTerm) ? juce::String (r.range, 1) : juce::String ("--");

        const auto newState = studio.isPlaying() ? juce::String ("real time") : measured ? juce::String ("last playback") : juce::String ("press play to measure");
        const bool newOnTarget = measured && std::abs (diff) <= 1.0f;
        if (now == figures && newState == state && newOnTarget == onTarget)
            return;
        figures = std::move (now);
        state = newState;
        onTarget = newOnTarget;
        repaint();
    }

    juce::String LiveLoudnessCard::spokenText() const
    {
        juce::StringArray parts;
        for (size_t i = 0; i < figures.size(); ++i)
        {
            const auto& f = figures[i];
            parts.add (juce::String (figureTexts[i].label) + " " + (f.value == "--" ? juce::String ("not measured") : f.value + " " + figureTexts[i].unit)
                       + (f.note.isEmpty() ? juce::String() : ", " + f.note));
        }
        return parts.joinIntoString (". ");
    }

    std::unique_ptr<juce::AccessibilityHandler> LiveLoudnessCard::createAccessibilityHandler()
    {
        struct Value final : juce::AccessibilityTextValueInterface
        {
            explicit Value (LiveLoudnessCard& c) : card (c) {}
            bool isReadOnly() const override { return true; }
            juce::String getCurrentValueAsString() const override { return card.spokenText(); }
            void setValueAsString (const juce::String&) override {}
            LiveLoudnessCard& card;
        };
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::label, juce::AccessibilityActions(),
                                                             juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
    }

    void LiveLoudnessCard::paint (juce::Graphics& g)
    {
        const bool full = getHeight() >= fullHeight;
        drawCard (g, getLocalBounds().toFloat(), colour::line, size::radius);
        auto r = getLocalBounds().reduced (space::md, full ? space::md : 6);
        const auto caption = font (type::caption), captionBold = font (type::caption, Weight::semibold);

        if (full)
        {
            auto head = r.removeFromTop (18);
            g.setColour (colour::text);
            g.setFont (font (type::body, Weight::semibold));
            g.drawText ("Live loudness", head, juce::Justification::centredLeft);
            g.setColour (colour::textFaint);
            g.setFont (caption);
            g.drawText (state, head, juce::Justification::centredRight);
            r.removeFromTop (space::xs);
        }

        // One figure size for all four: the largest that leaves room for the widest reading and its unit.
        const auto total = r.getWidth();
        const auto narrowest = juce::roundToInt (static_cast<float> (total) * figureTexts[integrated].share);
        const auto unitWidth = widthOf (caption, "LUFS") + 6;
        float figureHeight = 24.0f;
        while (figureHeight > 14.0f && widthOf (monoFont (figureHeight), "-88.8") + unitWidth + space::xs > narrowest)
            figureHeight -= 1.0f;
        const bool units = widthOf (monoFont (figureHeight), "-88.8") + unitWidth <= narrowest;

        for (size_t i = 0; i < figures.size(); ++i)
        {
            auto cell = r.removeFromLeft (juce::roundToInt (static_cast<float> (total) * figureTexts[i].share));
            const auto& f = figures[i];
            g.setColour (colour::textFaint);
            g.setFont (captionBold);
            g.drawText (juce::String (figureTexts[i].label).toUpperCase(), cell.removeFromTop (14), juce::Justification::centredLeft, true);

            auto row = cell.removeFromTop (24);
            const auto mono = monoFont (figureHeight);
            g.setColour (colour::text);
            g.setFont (mono);
            g.drawText (f.value, row.removeFromLeft (widthOf (mono, f.value) + 2), juce::Justification::bottomLeft, false);
            if (units)
            {
                g.setColour (colour::textDim);
                g.setFont (caption);
                g.drawText (figureTexts[i].unit, row.withTrimmedLeft (4).withTrimmedBottom (3), juce::Justification::bottomLeft, false);
            }
            if (full && f.note.isNotEmpty())
            {
                g.setColour (i == integrated && onTarget ? colour::success : colour::textDim);
                g.setFont (caption);
                const auto note = widthOf (caption, f.note) <= cell.getWidth() ? f.note : f.note.replace (" vs target", "");
                g.drawText (note, cell, juce::Justification::centredLeft, true);
            }
        }
    }
}
