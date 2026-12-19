#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrInstrumentEngine.h>
#include <ms/model/MrInstruments.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Unified v5.1 native editor for all 65 Mr Instruments (ADR-0207).
        Provides Play (family illustration, 8 named unfocused hover-wheel macros, 37-key keyboard
        or 16-pad kit view), Edit (Source/Tuning, AHDSR, 22-mode Post-Filter, Echo/Space/Dynamics,
        Arp + 1-undo Send to Piano Roll, Section Locks, Analysis), A/B comparison, Quality selector,
        all 14 registered Looks, and zero hidden analysis overhead when closed/hidden. */
    class MrInstrumentEditor final : public juce::Component,
                                     private Studio::Listener,
                                     private juce::Timer
    {
    public:
        MrInstrumentEditor (Studio&, model::Id instrumentId);
        ~MrInstrumentEditor() override;

        static constexpr int defaultWidth = 960;
        static constexpr int defaultHeight = 560;
        static constexpr int minWidth = 720;
        static constexpr int minHeight = 440;

        enum class ViewMode { play, edit };
        enum class EditPage { source, filterFx, generator, analysis };

        void paint (juce::Graphics&) override;
        void resized() override;
        void visibilityChanged() override;
        void focusLost (FocusChangeType) override;
        void lookAndFeelChanged() override { repaint(); }
        bool keyPressed (const juce::KeyPress&) override;

        // Interactive & QA test hooks (I04, I05, I11, I12, I13)
        void setViewMode (ViewMode m);
        [[nodiscard]] ViewMode viewMode() const noexcept { return mode; }
        void setEditPage (EditPage p);
        [[nodiscard]] EditPage editPage() const noexcept { return page; }

        void selectPresetIndex (int index);
        void stepPreset (int delta);
        void toggleAB (bool useBankB);
        void copyAB (bool aToB);
        void setActiveState (bool on);
        void setSectionLock (bool pitch, bool filter, bool envelopes, bool fx);
        void setQuality (model::instruments::QualityMode q);

        /** Sends an original phrase / arp sequence to the active pattern in 1 atomic undo step (I11). */
        bool sendGeneratorPatternToPianoRoll();

        /** Direct macro access for focused QA tests (rim/center/label/readout hover-wheel, Shift-fine, reset). */
        [[nodiscard]] juce::Component* macroControl (int index) const;
        [[nodiscard]] bool isAnalysisTimerRunning() const noexcept { return isTimerRunning(); }
        [[nodiscard]] float macroValue (int index) const;
        [[nodiscard]] juce::String macroLabelText (int index) const;

        std::function<void()> onOpenFretboard;

    private:
        class MacroControl;
        class KeyboardStrip;

        void projectChanged() override;
        void timerCallback() override;
        void updateTelemetrySubscription();
        void refresh();
        [[nodiscard]] model::Instrument* target();
        [[nodiscard]] const model::Instrument* target() const;
        [[nodiscard]] model::instruments::MrInstrumentState currentState() const;
        void commitState (const std::function<void (model::instruments::MrInstrumentState&)>& edit, bool checkpoint);
        void releasePreviewNotes() noexcept;
        void drawFamilyIllustration (juce::Graphics&, juce::Rectangle<float> area, const model::instruments::LeadDefinition*) const;
        void drawAnalysisPanel (juce::Graphics&, juce::Rectangle<float> area) const;

        Studio& studio;
        model::Id instrumentId = model::invalidId;

        ViewMode mode = ViewMode::play;
        EditPage page = EditPage::source;
        bool refreshing = false;
        int previewOctave = 4;
        int heldPreviewNote = -1;
        std::vector<model::instruments::PatchPreset> familyPresets;
        dsp::mrinstruments::Telemetry lastTelemetry {};

        // Header controls
        juce::ComboBox presetBox;
        juce::TextButton prevPresetBtn { "<" };
        juce::TextButton nextPresetBtn { ">" };
        juce::TextButton playTabBtn { "Play" };
        juce::TextButton editTabBtn { "Edit" };
        juce::TextButton bankABtn { "A" };
        juce::TextButton bankBBtn { "B" };
        juce::TextButton copyABBtn { "A->B" };
        juce::ComboBox qualityBox;
        juce::ToggleButton activeBtn { "Active" };
        juce::TextButton auditionBtn { "Audition" };

        // Play view: 8 named rotary macros + 37-key keyboard / 16-pad strip
        std::array<std::unique_ptr<MacroControl>, model::instruments::macroCount> macroControls;
        std::unique_ptr<KeyboardStrip> keyboardStrip;
        juce::TextButton octDownBtn { "-Oct" };
        juce::TextButton octUpBtn { "+Oct" };

        // Edit view: page selectors, section locks, and native parameter controls
        juce::TextButton srcPageBtn { "Source & Env" };
        juce::TextButton fxPageBtn { "Filter & FX" };
        juce::TextButton genPageBtn { "Generator" };
        juce::TextButton anaPageBtn { "Analysis" };

        juce::ToggleButton lockPitchBtn { "Lock Pitch" };
        juce::ToggleButton lockFilterBtn { "Lock Filter" };
        juce::ToggleButton lockEnvBtn { "Lock Env" };
        juce::ToggleButton lockFxBtn { "Lock FX" };

        // Source & Envelope controls
        juce::Slider transposeSlider, tuneSlider, cutoffSlider, resSlider, envAmtSlider;
        juce::Slider ampASlider, ampDSlider, ampSSlider, ampRSlider;

        // Post-Filter (22 modes) & FX controls
        juce::ToggleButton postFilterOnBtn { "Post-Filter" };
        juce::ComboBox postFilterModeBox;
        juce::Slider postFilterCutoffSlider, postFilterResSlider, postFilterGainSlider;

        juce::ToggleButton echoOnBtn { "Echo" };
        juce::ComboBox echoModeBox;
        juce::Slider echoTimeSlider, echoFbSlider, echoMixSlider;

        juce::ToggleButton spaceOnBtn { "Space" };
        juce::Slider spaceDecaySlider, spaceSizeSlider, spaceMixSlider;

        juce::ToggleButton dynOnBtn { "Dynamics" };
        juce::ComboBox dynModeBox;
        juce::Slider dynDriveSlider, dynMixSlider, outputTrimSlider;

        // Generator controls
        juce::ToggleButton arpOnBtn { "Arpeggiator" };
        juce::ComboBox arpDirBox, arpDivBox;
        juce::Slider arpGateSlider, arpSwingSlider, arpOctSlider;
        juce::TextButton sendToPianoRollBtn { "Send Pattern to Piano Roll" };

        // Layout regions
        juce::Rectangle<float> illustrationArea;
        juce::Rectangle<float> analysisArea;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrInstrumentEditor)
    };
}
