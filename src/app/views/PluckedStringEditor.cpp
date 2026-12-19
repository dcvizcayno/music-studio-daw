#include "PluckedStringEditor.h"
#include "InstrumentBrand.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace pl = dsp::plucked;

    namespace
    {
        void setupSlider (juce::Slider& s, double lo, double hi, double step, double skewMid = 0.0)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
            s.setRange (lo, hi, step);
            if (skewMid > lo && skewMid < hi)
                s.setSkewFactorFromMidPoint (skewMid);
        }
    }

    PluckedStringEditor::PluckedStringEditor (Studio& s, model::Id id)
        : studio (s), instrumentId (id)
    {
        setOpaque (true);
        setSize (defaultWidth, defaultHeight);

        const auto& allPresets = pl::presets();
        for (size_t i = 0; i < allPresets.size(); ++i)
        {
            presetBtns[i].setButtonText (allPresets[i].name);
            presetBtns[i].setClickingTogglesState (false);
            presetBtns[i].onClick = [this, pid = allPresets[i].id] { applyPreset (pid); };
            addAndMakeVisible (presetBtns[i]);
        }

        strumBtn.setTooltip ("Audition an open E-major guitar chord on this " + juce::String (instrumentBrand::pluck) + " instrument");
        strumBtn.onClick = [this]
        {
            static constexpr std::array<int, 6> eMaj { 40, 47, 52, 56, 59, 64 };
            for (size_t i = 0; i < eMaj.size(); ++i)
            {
                const int key = eMaj[i];
                juce::Timer::callAfterDelay (static_cast<int> (i) * 18, [safe = juce::Component::SafePointer<PluckedStringEditor> (this), key]
                {
                    if (safe != nullptr)
                        safe->studio.player().previewNote (safe->instrumentId, key, 0.85f, true);
                });
                juce::Timer::callAfterDelay (static_cast<int> (i) * 18 + 650, [safe = juce::Component::SafePointer<PluckedStringEditor> (this), key]
                {
                    if (safe != nullptr)
                        safe->studio.player().previewNote (safe->instrumentId, key, 0.0f, false);
                });
            }
        };
        addAndMakeVisible (strumBtn);

        fretboardBtn.setTooltip ("Open the Guitar Fretboard dock connected to this " + juce::String (instrumentBrand::pluck) + " instrument");
        fretboardBtn.onClick = [this]
        {
            studio.selectInstrument (instrumentId);
            if (onOpenFretboard)
                onOpenFretboard();
        };
        addAndMakeVisible (fretboardBtn);

        setupSlider (posSlider, 5.0, 50.0, 1.0);
        posSlider.setTextValueSuffix (" %");
        posSlider.onDragStart = [this] { studio.checkpoint(); };
        posSlider.onValueChange = [this]
        {
            if (! refreshing)
                editSettings ([v = static_cast<float> (posSlider.getValue()) * 0.01f] (model::PluckedSettings& ps) { ps.excitationPosition = v; }, false);
        };
        addAndMakeVisible (posSlider);

        setupSlider (dampSlider, 0.0, 100.0, 1.0);
        dampSlider.setTextValueSuffix (" %");
        dampSlider.onDragStart = [this] { studio.checkpoint(); };
        dampSlider.onValueChange = [this]
        {
            if (! refreshing)
                editSettings ([v = static_cast<float> (dampSlider.getValue()) * 0.01f] (model::PluckedSettings& ps) { ps.damping = v; }, false);
        };
        addAndMakeVisible (dampSlider);

        setupSlider (velSlider, 0.0, 100.0, 1.0);
        velSlider.setTextValueSuffix (" %");
        velSlider.onDragStart = [this] { studio.checkpoint(); };
        velSlider.onValueChange = [this]
        {
            if (! refreshing)
                editSettings ([v = static_cast<float> (velSlider.getValue()) * 0.01f] (model::PluckedSettings& ps) { ps.velocityResponse = v; }, false);
        };
        addAndMakeVisible (velSlider);

        setupSlider (tuneSlider, -100.0, 100.0, 1.0);
        tuneSlider.setTextValueSuffix (" ct");
        tuneSlider.onDragStart = [this] { studio.checkpoint(); };
        tuneSlider.onValueChange = [this]
        {
            if (! refreshing)
                editSettings ([v = static_cast<float> (tuneSlider.getValue())] (model::PluckedSettings& ps) { ps.tuningCents = v; }, false);
        };
        addAndMakeVisible (tuneSlider);

        setupSlider (relSlider, 15.0, 1500.0, 1.0, 180.0);
        relSlider.setTextValueSuffix (" ms");
        relSlider.onDragStart = [this] { studio.checkpoint(); };
        relSlider.onValueChange = [this]
        {
            if (! refreshing)
                editSettings ([v = static_cast<float> (relSlider.getValue()) * 0.001f] (model::PluckedSettings& ps) { ps.release = v; }, false);
        };
        addAndMakeVisible (relSlider);

        setupSlider (bodySlider, 0.0, 100.0, 1.0);
        bodySlider.setTextValueSuffix (" %");
        bodySlider.onDragStart = [this] { studio.checkpoint(); };
        bodySlider.onValueChange = [this]
        {
            if (! refreshing)
                editSettings ([v = static_cast<float> (bodySlider.getValue()) * 0.01f] (model::PluckedSettings& ps) { ps.bodyResonance = v; }, false);
        };
        addAndMakeVisible (bodySlider);

        studio.addListener (this);
        refresh();
    }

    PluckedStringEditor::~PluckedStringEditor()
    {
        studio.removeListener (this);
    }

    model::Instrument* PluckedStringEditor::target()
    {
        return studio.project().findInstrument (instrumentId);
    }

    const model::Instrument* PluckedStringEditor::target() const
    {
        return studio.project().findInstrument (instrumentId);
    }

    void PluckedStringEditor::editSettings (const std::function<void (model::PluckedSettings&)>& fn, bool checkpoint)
    {
        if (target() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* inst = target())
            fn (inst->plucked);
        studio.changed();
    }

    void PluckedStringEditor::applyPreset (const char* presetId)
    {
        if (target() == nullptr)
            return;
        studio.checkpoint();
        if (auto* inst = target())
        {
            const auto p = pl::presetParams (presetId);
            inst->preset = presetId;
            inst->plucked = { p.excitationPosition, p.damping, p.velocityResponse, p.tuningCents, p.release, p.bodyResonance };
        }
        studio.changed();
    }

    void PluckedStringEditor::projectChanged()
    {
        refresh();
    }

    void PluckedStringEditor::refresh()
    {
        refreshing = true;
        const auto* inst = target();
        const model::PluckedSettings ps = inst != nullptr ? inst->plucked : model::PluckedSettings {};
        posSlider.setValue (ps.excitationPosition * 100.0, juce::dontSendNotification);
        dampSlider.setValue (ps.damping * 100.0, juce::dontSendNotification);
        velSlider.setValue (ps.velocityResponse * 100.0, juce::dontSendNotification);
        tuneSlider.setValue (ps.tuningCents, juce::dontSendNotification);
        relSlider.setValue (ps.release * 1000.0, juce::dontSendNotification);
        bodySlider.setValue (ps.bodyResonance * 100.0, juce::dontSendNotification);

        const auto& allPresets = pl::presets();
        for (size_t i = 0; i < allPresets.size(); ++i)
            presetBtns[i].setToggleState (inst != nullptr && inst->preset == allPresets[i].id, juce::dontSendNotification);

        refreshing = false;
        repaint();
    }

    void PluckedStringEditor::resized()
    {
        auto b = getLocalBounds();
        auto hdr = b.removeFromTop (42).reduced (12, 8);
        fretboardBtn.setBounds (hdr.removeFromRight (112));
        hdr.removeFromRight (8);
        strumBtn.setBounds (hdr.removeFromRight (108));

        auto body = b.reduced (12, 10);
        auto presetRow = body.removeFromTop (24);
        const int pw = (presetRow.getWidth() - 24) / 5;
        for (size_t i = 0; i < presetBtns.size(); ++i)
        {
            presetBtns[i].setBounds (i == 4 ? presetRow : presetRow.removeFromLeft (pw));
            if (i < 4) presetRow.removeFromLeft (6);
        }

        body.removeFromTop (10);
        stringRect = body.removeFromTop (106).toFloat();
        body.removeFromTop (12);

        const int colW = (body.getWidth() - 12) / 2;
        auto leftCol = body.removeFromLeft (colW).reduced (10, 8);
        body.removeFromLeft (12);
        auto rightCol = body.reduced (10, 8);

        auto placeRow = [] (juce::Rectangle<int>& col, juce::Slider& sl)
        {
            auto r = col.removeFromTop (26);
            r.removeFromLeft (78);
            sl.setBounds (r);
            col.removeFromTop (10);
        };

        placeRow (leftCol, posSlider);
        placeRow (leftCol, dampSlider);
        placeRow (leftCol, velSlider);

        placeRow (rightCol, tuneSlider);
        placeRow (rightCol, relSlider);
        placeRow (rightCol, bodySlider);
    }

    void PluckedStringEditor::mouseDown (const juce::MouseEvent& e)
    {
        if (! stringRect.contains (e.position))
            return;
        draggingPluck = true;
        dragCheckpointed = false;
        mouseDrag (e);
    }

    void PluckedStringEditor::mouseDrag (const juce::MouseEvent& e)
    {
        if (! draggingPluck)
            return;
        if (! dragCheckpointed)
        {
            studio.checkpoint();
            dragCheckpointed = true;
        }
        // Left edge = bridge (0.05), right edge = neck/12th fret (0.50).
        const float frac = std::clamp ((e.position.x - stringRect.getX()) / std::max (1.0f, stringRect.getWidth()), 0.0f, 1.0f);
        const float pos = 0.05f + frac * 0.45f;
        editSettings ([pos] (model::PluckedSettings& ps) { ps.excitationPosition = pos; }, false);
    }

    void PluckedStringEditor::mouseUp (const juce::MouseEvent&)
    {
        draggingPluck = false;
        dragCheckpointed = false;
    }

    void PluckedStringEditor::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // Header
        auto header = getLocalBounds().removeFromTop (42);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (header.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));

        const auto* inst = target();
        const juce::String name = inst != nullptr ? juce::String::fromUTF8 (inst->name.c_str()) : juce::String ("No instrument selected");
        g.setColour (colour::text);
        g.setFont (font (14.0f, Weight::semibold));
        g.drawText (juce::String (instrumentBrand::pluck) + "  -  " + name, header.reduced (14, 0).withTrimmedRight (240), juce::Justification::centredLeft, true);

        // Interactive String & Pluck Position Canvas
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (stringRect, 5.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (stringRect, 5.0f, 1.0f);

        const model::PluckedSettings ps = inst != nullptr ? inst->plucked : model::PluckedSettings {};
        const float pluckFrac = std::clamp ((ps.excitationPosition - 0.05f) / 0.45f, 0.0f, 1.0f);
        const float pluckX = stringRect.getX() + 18.0f + pluckFrac * (stringRect.getWidth() - 36.0f);

        // Soundhole acoustic resonance ring centered near the middle
        const float holeR = 32.0f;
        const float holeCx = stringRect.getX() + stringRect.getWidth() * 0.48f;
        const float holeCy = stringRect.getCentreY();
        g.setColour (colour::warning.withAlpha (0.08f + 0.14f * ps.bodyResonance));
        g.fillEllipse (holeCx - holeR, holeCy - holeR, holeR * 2.0f, holeR * 2.0f);
        g.setColour (colour::line);
        g.drawEllipse (holeCx - holeR, holeCy - holeR, holeR * 2.0f, holeR * 2.0f, 1.2f);

        // Bridge saddle bar on left
        g.setColour (colour::textDim);
        g.fillRoundedRectangle (stringRect.getX() + 12.0f, stringRect.getY() + 16.0f, 4.0f, stringRect.getHeight() - 32.0f, 2.0f);

        // 6 modeled strings (EADGBE thickness progression)
        for (int s = 0; s < 6; ++s)
        {
            const float sy = stringRect.getY() + 20.0f + static_cast<float> (s) * ((stringRect.getHeight() - 40.0f) / 5.0f);
            const float thick = 1.0f + static_cast<float> (5 - s) * 0.25f;
            // Draw slightly displaced plucked string triangle peaking at pluckX
            juce::Path strPath;
            strPath.startNewSubPath (stringRect.getX() + 16.0f, sy);
            const float disp = (s == 2 ? -3.0f : (s == 3 ? 2.5f : 0.0f)) * (1.0f - ps.damping * 0.6f);
            strPath.lineTo (pluckX, sy + disp);
            strPath.lineTo (stringRect.getRight() - 12.0f, sy);
            g.setColour (colour::text.withAlpha (0.45f + 0.35f * (1.0f - static_cast<float> (s) / 6.0f)));
            g.strokePath (strPath, juce::PathStrokeType (thick));
        }

        // Draggable pick / excitation marker
        g.setColour (colour::accent);
        g.fillRect (juce::Rectangle<float> (pluckX - 1.0f, stringRect.getY() + 8.0f, 2.0f, stringRect.getHeight() - 16.0f));
        g.fillEllipse (pluckX - 5.0f, stringRect.getCentreY() - 5.0f, 10.0f, 10.0f);

        // Bridge / Neck labels & readout
        g.setColour (colour::textFaint);
        g.setFont (monoFont (9.5f));
        g.drawText ("BRIDGE (bright/twang)", stringRect.reduced (22.0f, 4.0f).removeFromTop (14.0f).toNearestInt(), juce::Justification::centredLeft, false);
        g.drawText ("NECK / 12th (warm/hollow)", stringRect.reduced (14.0f, 4.0f).removeFromTop (14.0f).toNearestInt(), juce::Justification::centredRight, false);
        g.setColour (colour::textDim);
        g.drawText ("16-voice waveguide  |  Pluck " + juce::String (juce::roundToInt (ps.excitationPosition * 100.0f))
                    + "%  |  Release " + juce::String (juce::roundToInt (ps.release * 1000.0f)) + " ms  |  Drag string to move pick",
                    stringRect.reduced (14.0f, 4.0f).removeFromBottom (14.0f).toNearestInt(), juce::Justification::centred, true);

        // Two parameter cards
        auto body = getLocalBounds().withTrimmedTop (42).reduced (12, 10);
        body.removeFromTop (152);
        const int colW = (body.getWidth() - 12) / 2;
        auto leftBox = body.removeFromLeft (colW);
        body.removeFromLeft (12);
        auto rightBox = body;

        for (const auto& box : { leftBox, rightBox })
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (box.toFloat(), 5.0f);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (box.toFloat(), 5.0f, 1.0f);
        }

        g.setColour (colour::textDim);
        g.setFont (font (10.5f, Weight::medium));
        auto lc = leftBox.reduced (10, 8);
        for (const char* lbl : { "Pluck Pos", "Damping", "Velocity" })
        {
            g.drawText (lbl, lc.removeFromTop (26).removeFromLeft (74), juce::Justification::centredLeft, false);
            lc.removeFromTop (10);
        }
        auto rc = rightBox.reduced (10, 8);
        for (const char* lbl : { "Tuning", "Release", "Body" })
        {
            g.drawText (lbl, rc.removeFromTop (26).removeFromLeft (74), juce::Justification::centredLeft, false);
            rc.removeFromTop (10);
        }
    }
}
