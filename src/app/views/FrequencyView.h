#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"

#include <ms/dsp/SingleCycleScope.h>
#include <ms/dsp/StudioEq.h>
#include <ms/model/Frequency.h>

#include <memory>

namespace ms::app
{
    /** Frequency (ADR-0080): the selected channel's live spectrum from 20 Hz to 20 kHz over the
        seven colour bands, its Studio EQ as a curve with a handle per band (drag to move, wheel
        for width, double-click to reset), the range its role usually lives in, and the parts it
        clashes with. A mode of the mixer, like Stage; every edit is an ordinary effect setting. */
    class FrequencyView final : public juce::Component,
                                public juce::TooltipClient,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        explicit FrequencyView (Studio&);
        ~FrequencyView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void visibilityChanged() override;
        juce::String getTooltip() override;

        /** The selected channel (the mixer's current one). */
        std::function<int()> currentChannel;

        /** Shows this spectrum until playback brings a live one (screenshots and tests). */
        void holdSpectrum (const std::vector<float>& mono, double sampleRate);
        /** Single-Cycle Scope controls and deterministic hold hook (ADR-0162). */
        void setScopeVisible (bool visible);
        [[nodiscard]] bool isScopeVisible() const noexcept { return scopeVisible; }
        void setScopeAveraging (bool on);
        void setScopeCompareBeforeAfter (bool on);
        void holdScope (const std::vector<float>& preMono, const std::vector<float>& postMono, double sampleRate);
        [[nodiscard]] const dsp::scope::PairResult& scopeResult() const noexcept { return scopePair; }
        /** Looks for clashes with the selected channel in the background; waitForClashes blocks. */
        void findClashes();
        void waitForClashes();
        /** Shows clashes found elsewhere for a channel (screenshots and tests). */
        void showClashes (int forChannel, std::vector<model::frequency::Clash> list);
        /** The selected Studio EQ handle: -1 none, 0 low cut, 1 high cut, 2.. 8 bands 1 to 7, 9 the dynamic band. */
        void selectHandle (int h) { selected = h; repaint(); }

        /** Plot axes. */
        [[nodiscard]] float xForFrequency (double hz) const;
        [[nodiscard]] double frequencyForX (float x) const;
        [[nodiscard]] float yForGain (float db) const;
        [[nodiscard]] float gainForY (float y) const;

    private:
        struct Job;

        void projectChanged() override;
        void selectionChanged() override;
        void timerCallback() override;
        void refreshButtons();
        void updateSpectrumSource();
        void takeSpectrum (const std::vector<float>& mono, double sampleRate);

        [[nodiscard]] int channel() const;
        [[nodiscard]] const model::Effect* studioEq() const;
        [[nodiscard]] dsp::studioEq::Settings settings() const;
        [[nodiscard]] juce::Point<float> handlePoint (int handle, const dsp::studioEq::Settings&) const;
        [[nodiscard]] int handleAt (juce::Point<float>) const;
        [[nodiscard]] juce::String handleName (int handle) const;
        [[nodiscard]] juce::Rectangle<float> plotArea() const;
        [[nodiscard]] juce::Rectangle<float> scopeArea() const;
        void setParam (int index, float value);
        void paintPlot (juce::Graphics&, juce::Rectangle<float>);
        void paintScope (juce::Graphics&, juce::Rectangle<float>);
        void paintSide (juce::Graphics&, juce::Rectangle<int>);
        void refreshScopeFromHeld();
        void applyClashDip();

        Studio& studio;
        juce::TextButton addButton { "Add Studio EQ" }, bypassButton { "EQ on" }, lowCutButton { "Use low cut" },
                         clashButton { "Find clashes" }, dipButton { "Apply dip" },
                         presetsButton { "Presets" },
                         scopeToggleButton { "Scope" }, scopeAvgButton { "Avg 4x" }, scopeCompareButton { "Before / After" };

        std::vector<float> spectrumDb;     ///< one level per plot point, smoothed
        double spectrumRate = 48000.0;
        bool spectrumLive = false;
        int spectrumFor = -2;              ///< the channel the shown spectrum belongs to

        bool scopeVisible = false;
        bool scopeAveraging = false;
        bool scopeCompareBeforeAfter = true;
        dsp::scope::PairResult scopePair;
        std::vector<float> heldPreMono;
        std::vector<float> heldPostMono;
        double heldScopeRate = 48000.0;

        std::shared_ptr<Job> job;
        std::vector<model::frequency::Clash> clashes;
        int clashesFor = -1;
        juce::String clashStatus;
        bool clashesStale = false;

        int dragging = -1, selected = -1, hover = -1;
        float liveDynamicDb = 0.0f;        ///< where the dynamic band sits now, while playing
        bool moved = false;
        double lastWheel = 0.0;

        static constexpr int sideWidth = 250;
        static constexpr int plotPoints = 240;

        ui::ShowingWatcher showingWatcher { *this, [this] { visibilityChanged(); } };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FrequencyView)
    };
}
