#include "GrooveView.h"

#include "../Export.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace gr = model::grooves;

    GrooveView::GrooveView (Studio& s) : studio (s)
    {
        for (const auto& family : gr::families())
        {
            listRows.push_back ({ juce::String::fromUTF8 (family.c_str()), -1 });
            const auto& all = gr::grooves();
            for (size_t i = 0; i < all.size(); ++i)
                if (family == all[i].family)
                    listRows.push_back ({ {}, static_cast<int> (i) });
        }

        variation.setSelected (0);
        variation.onChange = [this] (int) { refresh(); };
        feel.setSelected (0);
        feel.onChange = [this] (int) { refresh(); };
        humanise.setSliderStyle (juce::Slider::LinearHorizontal);
        humanise.setTextBoxStyle (juce::Slider::TextBoxRight, false, 48, 20);
        humanise.setRange (0.0, 100.0, 1.0);
        humanise.setValue (20.0, juce::dontSendNotification);
        humanise.setTextValueSuffix ("%");
        humanise.setTooltip ("How much hit levels vary, so the groove does not sound machine-made. The same groove gives the same result every time.");
        useSamples.setToggleState (true, juce::dontSendNotification);
        useSamples.setTooltip ("Plays the groove with samples from your sample library where it has the right kind; the rest use the built-in drums");
        useSamples.onClick = [this] { refresh(); };
        putButton.setTooltip ("Writes the groove into the selected pattern (Ctrl+Z undoes it)");
        putButton.onClick = [this] { studio.setMessage (putInPattern()); };
        listenButton.setTooltip ("Plays this groove twice with these settings and your sounds, without changing the song");
        listenButton.onClick = [this]
        {
            if (studio.isPreviewing())
            {
                studio.stopPreview();
                listenButton.setButtonText ("Listen");
            }
            else
                studio.setMessage (listen());
        };
        for (auto* c : { static_cast<juce::Component*> (&variation), static_cast<juce::Component*> (&feel),
                         static_cast<juce::Component*> (&humanise), static_cast<juce::Component*> (&useSamples),
                         static_cast<juce::Component*> (&putButton), static_cast<juce::Component*> (&listenButton) })
            addAndMakeVisible (c);
        setSize (width, height);
        refresh();
    }

    void GrooveView::open (Studio& studio, juce::Component& anchor)
    {
        auto view = std::make_unique<GrooveView> (studio);
        auto* top = anchor.getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::move (view), top->getLocalArea (&anchor, anchor.getLocalBounds()), top);
    }

    const gr::Groove& GrooveView::picked() const
    {
        const auto& all = gr::grooves();
        return all[static_cast<size_t> (std::clamp (pickedIndex, 0, static_cast<int> (all.size()) - 1))];
    }

    gr::Options GrooveView::options() const
    {
        gr::Options o;
        o.variation = static_cast<gr::Variation> (std::clamp (variation.getSelected(), 0, 3));
        o.swung = feel.getSelected() == 1;
        o.humanise = humanise.getValue() / 100.0;
        o.seed = static_cast<std::uint32_t> (pickedIndex + 1);
        if (useSamples.getToggleState())
        {
            const auto* s = &studio;
            o.sampleFor = [s] (gr::Voice v)
            {
                auto& lib = const_cast<Studio*> (s)->browserLibrary();
                return sampleLibrary::sampleForVoice (s->sampleLibrary(), v, [&lib] (const juce::String& path) { return lib.isStarred ("audio:" + path); })
                    .toStdString();
            };
        }
        return o;
    }

    void GrooveView::show (const std::string& id, gr::Variation v)
    {
        const auto& all = gr::grooves();
        for (size_t i = 0; i < all.size(); ++i)
            if (id == all[i].id)
                pickedIndex = static_cast<int> (i);
        variation.setSelected (static_cast<int> (v));
        refresh();
    }

    juce::String GrooveView::putInPattern()
    {
        const auto pattern = studio.selectedPattern();
        if (studio.project().findPattern (pattern) == nullptr)
            return "Pick or make a pattern first.";
        auto before = studio.project();
        const auto& g = picked();
        const auto result = gr::apply (studio.project(), pattern, g, options());
        studio.checkpointFrom (std::move (before));
        studio.changed();
        juce::String line = juce::String::fromUTF8 (g.name) + " (" + gr::variationName (options().variation) + ") is in the pattern";
        if (result.instrumentsAdded > 0)
            line << ", with " << result.instrumentsAdded << (result.instrumentsAdded == 1 ? " new instrument" : " new instruments");
        if (! result.samplesUsed.empty())
            line << " (" << static_cast<int> (result.samplesUsed.size()) << " of your samples)";
        return line + ". Ctrl+Z undoes it.";
    }

    GrooveView::~GrooveView()
    {
        if (auditioning && studio.isPreviewing())
            studio.stopPreview();
    }

    juce::AudioBuffer<float> GrooveView::renderAudition (double sampleRate)
    {
        auto copy = studio.project();
        const auto beats = gr::makeAudition (copy, picked(), options(), 2);
        juce::AudioBuffer<float> out;
        if (beats <= 0.0)
            return out;
        constexpr double tail = 0.6;
        const auto total = static_cast<int> (std::ceil ((copy.secondsAt (beats) + tail) * sampleRate)) + 4096;
        out.setSize (2, total);
        out.clear();
        int written = 0;
        (void) renderSong (copy, 0.0, beats, tail, sampleRate, [&] (juce::AudioBuffer<float>& b, int n)
        {
            const auto take = std::min (n, total - written);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, written, b, std::min (ch, b.getNumChannels() - 1), 0, take);
            written += take;
            return written < total;
        });
        out.setSize (2, written, true);
        return out;
    }

    juce::String GrooveView::listen()
    {
        constexpr double rate = 48000.0;
        const auto audio = renderAudition (rate);
        if (audio.getNumSamples() == 0)
            return "Could not make this groove to play.";
        studio.previewBuffer (audio, rate, 0.0, -3.0f);
        auditioning = true;
        listenButton.setButtonText ("Stop");
        startTimer (200);
        return "Playing " + juce::String::fromUTF8 (picked().name) + " (" + gr::variationName (options().variation)
               + ") twice. The song is not changed.";
    }

    void GrooveView::timerCallback()
    {
        if (! studio.isPreviewing())
        {
            stopTimer();
            auditioning = false;
            listenButton.setButtonText ("Listen");
        }
    }

    juce::String GrooveView::soundsLine() const
    {
        if (! useSamples.getToggleState())
            return "Built-in drums for every part.";
        const auto o = options();
        juce::StringArray mine;
        int builtIn = 0;
        for (const auto& [voice, steps] : gr::render (picked(), o.variation).rows)
        {
            const auto path = o.sampleFor ? juce::String (o.sampleFor (voice)) : juce::String();
            if (path.isEmpty())
                ++builtIn;
            else
                mine.add (juce::String (gr::voiceName (voice)) + ": " + juce::File (path).getFileNameWithoutExtension());
        }
        if (mine.isEmpty())
            return studio.sampleLibrary().empty() ? "Your sample library is empty, so the built-in drums play every part."
                                                  : "No matching samples in your library, so the built-in drums play every part.";
        return mine.joinIntoString (",  ") + (builtIn > 0 ? ". The other parts use the built-in drums." : ".");
    }

    void GrooveView::refresh()
    {
        feel.setEnabled (! gr::isTriplet (picked()));
        resized();
        repaint();
    }

    juce::Rectangle<int> GrooveView::listArea() const
    {
        return getLocalBounds().removeFromLeft (listWidth).reduced (space::md).withTrimmedTop (36);
    }

    void GrooveView::resized()
    {
        auto r = getLocalBounds().withTrimmedLeft (listWidth).reduced (space::lg);
        infoArea = r.removeFromTop (56);
        r.removeFromTop (space::sm);
        auto bottom = r.removeFromBottom (size::controlHeight);
        putButton.setBounds (bottom.removeFromRight (150));
        bottom.removeFromRight (space::sm);
        listenButton.setBounds (bottom.removeFromRight (100));
        useSamples.setBounds (bottom.removeFromLeft (150));
        r.removeFromBottom (space::md);
        soundsArea = r.removeFromBottom (40);
        r.removeFromBottom (space::sm);
        auto controls = r.removeFromBottom (size::controlHeight);
        variation.setBounds (controls.removeFromLeft (250));
        controls.removeFromLeft (space::lg);
        feel.setBounds (controls.removeFromLeft (170));
        controls.removeFromLeft (space::lg);
        humanise.setBounds (controls.removeFromLeft (250).withTrimmedLeft (70));
        r.removeFromBottom (space::md);
        gridArea = r;
    }

    void GrooveView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // ---- List
        auto list = getLocalBounds().removeFromLeft (listWidth);
        g.setColour (colour::canvas.interpolatedWith (colour::panel, 0.5f));
        g.fillRect (list);
        g.setColour (colour::hairline);
        g.fillRect (list.getRight() - 1, 0, 1, getHeight());
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        g.drawText ("Groove library", list.reduced (space::md).removeFromTop (24), juce::Justification::centredLeft);
        auto rows = listArea();
        for (int i = firstRow; i < static_cast<int> (listRows.size()) && rows.getHeight() >= rowHeight; ++i)
        {
            const auto& row = listRows[static_cast<size_t> (i)];
            auto cell = rows.removeFromTop (rowHeight);
            if (row.groove < 0)
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (row.family.toUpperCase(), cell.withTrimmedTop (6), juce::Justification::bottomLeft);
                continue;
            }
            const bool on = row.groove == pickedIndex;
            if (on)
            {
                g.setColour (colour::accentSoft);
                g.fillRoundedRectangle (cell.toFloat(), size::radiusSmall);
            }
            g.setColour (on ? colour::text : colour::textDim);
            g.setFont (font (type::body, on ? Weight::medium : Weight::regular));
            g.drawText (juce::String::fromUTF8 (gr::grooves()[static_cast<size_t> (row.groove)].name), cell.withTrimmedLeft (space::sm), juce::Justification::centredLeft);
        }
        // Where the list is scrolled to.
        {
            const auto area = listArea();
            const auto shown = area.getHeight() / rowHeight;
            const auto total = static_cast<int> (listRows.size());
            if (total > shown)
            {
                const auto h = static_cast<float> (area.getHeight()) * static_cast<float> (shown) / static_cast<float> (total);
                const auto top = static_cast<float> (area.getY()) + static_cast<float> (area.getHeight()) * static_cast<float> (firstRow) / static_cast<float> (total);
                g.setColour (colour::lineStrong);
                g.fillRoundedRectangle (static_cast<float> (list.getRight() - 6), top, 3.0f, h, 1.5f);
            }
        }

        // ---- Picked groove
        const auto& gv = picked();
        auto info = infoArea;
        g.setColour (colour::text);
        g.setFont (font (type::display, Weight::semibold));
        g.drawText (juce::String::fromUTF8 (gv.name), info.removeFromTop (28), juce::Justification::centredLeft);
        const auto bars = gr::lengthOf (gv) / std::max (1, gr::stepsPerBar (gv));
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (juce::String::fromUTF8 (gv.family) + "  ·  " + juce::String (gv.numerator) + "/" + juce::String (gv.denominator) + "  ·  "
                        + juce::String (bars) + (bars == 1 ? " bar" : " bars") + "  ·  " + juce::String (gv.bpmLow) + " to "
                        + juce::String (gv.bpmHigh) + " BPM typical" + (gr::isTriplet (gv) ? "  ·  swings by itself" : ""),
                    info.removeFromTop (16), juce::Justification::centredLeft);
        g.setColour (colour::textFaint);
        g.drawText (juce::String::fromUTF8 (gv.description), info, juce::Justification::centredLeft);

        // ---- Step grid
        const auto grid = gr::render (gv, static_cast<gr::Variation> (std::clamp (variation.getSelected(), 0, 3)));
        auto area = gridArea;
        const int labelWidth = 92;
        const int steps = std::max (1, grid.steps);
        const int rowsShown = std::max (1, static_cast<int> (grid.rows.size()));
        const auto cellH = std::min (32.0f, static_cast<float> (area.getHeight()) / static_cast<float> (rowsShown));
        const auto cellW = static_cast<float> (area.getWidth() - labelWidth) / static_cast<float> (steps);
        const auto perBar = std::max (1, gr::stepsPerBar (gv));
        const auto beat = gv.denominator == 8 ? 6 : 4;
        float y = static_cast<float> (area.getY());
        for (const auto& [voice, lane] : grid.rows)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText (gr::voiceName (voice), juce::Rectangle<float> (static_cast<float> (area.getX()), y, static_cast<float> (labelWidth), cellH),
                        juce::Justification::centredLeft);
            for (int s = 0; s < steps; ++s)
            {
                auto cell = juce::Rectangle<float> (static_cast<float> (area.getX() + labelWidth) + cellW * static_cast<float> (s), y, cellW, cellH)
                                .reduced (cellW > 10.0f ? 1.5f : 0.5f, 2.0f);
                const auto v = s < static_cast<int> (lane.size()) ? lane[static_cast<size_t> (s)] : 0;
                if (v == 0)
                    g.setColour ((s / beat) % 2 == 0 ? colour::control : colour::control.interpolatedWith (colour::panel, 0.5f));
                else
                    g.setColour (colour::accent.withAlpha (v >= 110 ? 1.0f : v >= 90 ? 0.75f : 0.4f));
                g.fillRoundedRectangle (cell, 2.0f);
            }
            y += cellH;
        }
        // Bar lines.
        g.setColour (colour::lineStrong);
        for (int s = perBar; s < steps; s += perBar)
        {
            const auto x = static_cast<float> (area.getX() + labelWidth) + cellW * static_cast<float> (s);
            g.drawLine (x, static_cast<float> (area.getY()), x, y, 1.0f);
        }

        // ---- Labels for the controls and the sounds line
        g.setColour (colour::textFaint);
        g.setFont (font (type::label));
        g.drawText ("Humanise", humanise.getBounds().withX (humanise.getX() - 70).withWidth (66), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.drawFittedText (soundsLine(), soundsArea, juce::Justification::topLeft, 2);
    }

    void GrooveView::mouseDown (const juce::MouseEvent& e)
    {
        auto rows = listArea();
        if (! rows.contains (e.getPosition()))
            return;
        const auto i = firstRow + (e.y - rows.getY()) / rowHeight;
        if (i >= 0 && i < static_cast<int> (listRows.size()) && listRows[static_cast<size_t> (i)].groove >= 0)
        {
            pickedIndex = listRows[static_cast<size_t> (i)].groove;
            refresh();
        }
    }

    void GrooveView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (! listArea().contains (e.getPosition()))
            return;
        const auto shown = listArea().getHeight() / rowHeight;
        const auto maxFirst = std::max (0, static_cast<int> (listRows.size()) - shown);
        firstRow = std::clamp (firstRow + (w.deltaY < 0 ? 3 : -3), 0, maxFirst);
        repaint();
    }
}
