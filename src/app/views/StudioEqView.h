#pragma once

#include "ViewUtils.h"

#include <ms/dsp/StudioEq.h>

#include <array>
#include <vector>

namespace ms::app
{
    /** The Studio EQ window (ADR-0107): a large curve to mix by eye. Each band has its own
        colour-filled shape and a numbered node; a dB and Hz grid with a range switch; Amount,
        Match level and Hear the change; and Watch mode, which shows the live input with a three
        second peak hold and labels the spots that stand out from their neighbours (frequency,
        note name, how many dB) with one click to dip them. Drag a node, wheel for width,
        double-click the curve for a new band, double-click a node to remove it, right-click for
        its shape and whether it works on the whole sound, the middle or the sides. Every edit is an
        ordinary effect setting with undo. */
    class StudioEqView final : public juce::Component,
                               public juce::TooltipClient,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        StudioEqView (Studio&, model::Id effectId);
        ~StudioEqView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;
        juce::String getTooltip() override;

        /** A spot that stands out of the input spectrum (Watch mode). */
        struct HotSpot
        {
            double hz = 0.0;
            float levelDb = 0.0f, excessDb = 0.0f;
            bool narrow = false;
            juce::String name;          ///< "Ring", "Build-up", "Harsh" ...
            int dippedBy = -1;          ///< the band already dipping it (its number), -1 none
        };

        // For screenshots and tests.
        void holdSpectrum (const std::vector<float>& mono, double sampleRate);
        void setWatching (bool);
        void selectBand (int slot) { selected = slot; repaint(); }
        void setHover (juce::Point<float> p) { hoverPoint = p; repaint(); }
        void setRange (int index);
        void setPreviewResonanceCurve (const std::vector<float>& curveDb);
        [[nodiscard]] const std::vector<HotSpot>& hotSpots() const { return spots; }
        /** Adds a dip at a hot spot as a new free band; false when every band is in use. */
        bool addDipAt (const HotSpot&);

        /** Default and smallest sizes of the window. */
        static constexpr int defaultWidth = 1180, defaultHeight = 700, minWidth = 1040, minHeight = 560;

    private:
        /** A band the view can show and edit: one of the free bands, or a classic one (the cuts and
            the seven fixed bands of earlier songs, shown only when in use). */
        struct Slot
        {
            enum class Kind { freeBand, classicLowCut, classicHighCut, classicBand } kind = Kind::freeBand;
            int index = 0;
            [[nodiscard]] bool operator== (const Slot&) const = default;
        };

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void rebuildCurves();
        void takeSpectrum (const std::vector<float>& mono, double sampleRate);

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] float value (int index);
        void setValue (int index, float v);
        void edited (bool checkpointFirst);

        [[nodiscard]] juce::Rectangle<float> plotArea() const;
        [[nodiscard]] juce::Rectangle<int> resonanceBarArea() const;
        [[nodiscard]] juce::Rectangle<int> stripArea() const;
        [[nodiscard]] float xFor (double hz) const;
        [[nodiscard]] double hzFor (float x) const;
        [[nodiscard]] float yFor (float db) const;
        [[nodiscard]] float dbFor (float y) const;
        [[nodiscard]] float ySpectrum (float dbfs) const;

        [[nodiscard]] int freqParam (const Slot&) const;
        [[nodiscard]] int gainParam (const Slot&) const;
        [[nodiscard]] int qParam (const Slot&) const;
        [[nodiscard]] juce::Colour slotColour (const Slot&);
        [[nodiscard]] juce::String slotTitle (const Slot&);
        [[nodiscard]] juce::String slotDetail (const Slot&);
        [[nodiscard]] juce::String slotBadge (const Slot&) const;
        [[nodiscard]] juce::Point<float> nodePoint (size_t visibleIndex);
        [[nodiscard]] int nodeAt (juce::Point<float>);
        [[nodiscard]] int cardAt (juce::Point<int>) const;
        [[nodiscard]] int spotAt (juce::Point<float>) const;
        [[nodiscard]] int freeSlotForNewBand();
        int addBand (dsp::studioEq::Shape, double hz, float gainDb, float q);
        void removeBand (const Slot&);
        void showBandMenu (size_t visibleIndex);

        void paintHeader (juce::Graphics&, juce::Rectangle<int>);
        void paintPlot (juce::Graphics&, juce::Rectangle<float>);
        void paintStrip (juce::Graphics&, juce::Rectangle<int>);

        Studio& studio;
        model::Id effectId;
        dsp::studioEq::Settings settings {};

        // Header controls
        ui::PillToggle watchButton { "Watch", ui::colour::accent }, hearButton { "Hear the change", ui::colour::warning },
                       matchButton { "Match level", ui::colour::accent }, linearButton { "Linear phase", ui::colour::accent },
                       resonanceButton { "Resonance", ui::colour::accent };
        // F06 · Adaptive Resonance Control bar (visible when resEnabled is ON)
        juce::ComboBox resLowBox, resHighBox, resSensBox, resCapBox, resAtkBox, resRelBox, resTransBox;
        ui::PillToggle resListenButton { "Listen Removed", ui::colour::warning };
        std::array<float, dsp::studioEq::resCurvePoints> resCurveDb {};
        bool resPreviewOverride = false;
        std::unique_ptr<ui::Segmented> rangeBar;
        juce::Slider amountSlider { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
        juce::TextButton presetsButton { "Presets" };

        std::vector<Slot> visible;                     ///< bands shown, in node order
        std::vector<std::vector<float>> bandCurves;    ///< per visible band, dB at each plot point
        std::vector<float> totalCurve;                 ///< the whole EQ, dB at each plot point
        int selected = -1, dragging = -1;              ///< indexes into `visible`
        bool moved = false;
        juce::Point<float> dragStart;
        float rangeDb = 12.0f;
        juce::Point<float> hoverPoint { -1.0f, -1.0f };

        // Watch mode
        bool watching = false, spectrumLive = false;
        std::vector<float> spectrumDb, holdDb;
        std::vector<double> holdUntil;
        std::vector<HotSpot> spots;
        std::vector<juce::Rectangle<float>> spotBoxes;
        double spectrumRate = 48000.0;
        juce::String status;

        static constexpr int points = 360;   ///< plot points from 20 Hz to 20 kHz
    };
}
