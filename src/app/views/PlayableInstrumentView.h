#pragma once

#include "../PlayableInstrument.h"
#include "ViewUtils.h"

#include <atomic>
#include <memory>

namespace ms::app
{
    /** F09 · Create a Playable Instrument (ADR-0161): interactive 2D key & velocity zone mapping
        editor (multiple velocity layers, round-robin alternate takes, per-zone root keys, optional
        release-trigger samples), automatic background capture of permitted rack instruments with
        live disk estimate/progress/cancel, and portable .msinstrument package save/load. */
    class PlayableInstrumentView final : public juce::Component,
                                         private Studio::Listener,
                                         private juce::Timer
    {
    public:
        PlayableInstrumentView (Studio&, model::Id instrumentId);
        ~PlayableInstrumentView() override;

        static constexpr int defaultWidth = 840;
        static constexpr int defaultHeight = 540;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct CaptureThread;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Instrument* targetInstrument();
        [[nodiscard]] const model::Instrument* targetInstrument() const;
        [[nodiscard]] playableInstrument::AutoSampleConfig currentConfig() const;
        void updateEstimateLabel();
        void syncZoneInspector();
        void applyZoneEdit (const std::function<void (model::SamplerZone&)>& fn);
        void addZoneFromFile();
        void removeSelectedZone();
        void savePortablePackage();
        void loadPortablePackage();
        void startAutoCapture();
        void cancelAutoCapture();

        Studio& studio;
        model::Id instrumentId = model::invalidId;
        int selectedZone = -1;
        juce::Rectangle<int> mapBounds;
        juce::Rectangle<int> releaseStripBounds;

        juce::TextButton loadPkgBtn { "Load .msinstrument..." };
        juce::TextButton savePkgBtn { "Save .msinstrument..." };

        // Zone inspector controls
        juce::TextButton addZoneBtn { "+ Add Zone..." };
        juce::TextButton removeZoneBtn { "Remove" };
        juce::ComboBox rootKeyBox, lowKeyBox, highKeyBox;
        juce::Slider lowVelSlider  { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
        juce::Slider highVelSlider { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
        juce::ComboBox rrGroupBox;
        ui::PillToggle releaseToggle { "Release", ui::colour::success };
        juce::Slider gainSlider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };

        // Auto-sample controls
        juce::ComboBox sourceInstBox;
        juce::ComboBox capLowKeyBox, capHighKeyBox, capStepBox, capVelLayersBox, capRrBox;
        ui::PillToggle capReleaseToggle { "Capture Release", ui::colour::success };
        juce::TextButton captureBtn { "Auto-Sample New Instrument" };
        juce::TextButton cancelCaptureBtn { "Cancel" };
        juce::String estimateText;
        juce::String captureStatusText;
        double captureProgress = 0.0;

        std::unique_ptr<juce::FileChooser> chooser;
        std::unique_ptr<CaptureThread> captureThread;
        std::atomic<bool> captureCancel { false };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlayableInstrumentView)
    };
}
