#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/Effects.h>

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Mr Limiter v5.1 native JUCE editor:
        960x508 unified layout using PluginChrome and pure semantic Look tokens:
          - Upper display card (16, 77, 928x248):
              * History / Curve view switcher, honest trace legend (Reduction in GR-only History mode;
                Transfer / Unity / Ceiling in Curve mode), Freeze display-only toggle, and 2/4/8 s window picker.
              * Left plot (28, 125, 669x188):
                  - History: expanded honest observed gain-reduction trace (0 dB at top falling downward),
                    bounded timestamped ring buffer at 30 Hz (240+ samples covering 8 s), gap-aware across
                    seek/bypass/stop discontinuities, pointer + keyboard Left/Right inspection probe.
                  - Curve: static response output = min(ceiling, input + gain) over -48..+12 dB with
                    unity diagonal, dashed ceiling guide, and knee handle marker (independent of Release).
              * Right Meter panel (709, 89, 223x224): current signed GR in dB, 37-segment horizontal
                bar growing right-to-left over 0 to -24 dB, deepest observed window reduction, current
                ceiling readout, actual processor reported latency, and honest source/window caption.
          - Lower control deck (16, 335, 928x121): 3 equal rotary zones for Ceiling (ceiling),
            Input (gain), and Release (release) with side-by-side face-radius-37 dials, editable value
            readouts, and range labels.
        Isolated strictly to EffectType::limiter; other dynamics editors and DSP stay untouched. */
    class MrLimiterView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrLimiterView (Studio&, model::Id effectId);
        ~MrLimiterView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        enum class ViewMode { history = 0, curve = 1, spectrum = 2 };

        struct HistorySample
        {
            double timeSec = 0.0;
            float reductionDb = 0.0f;    // <= 0 dB
            bool valid = true;           // false marks discontinuity (seek, bypass, stop)
        };

        // Pure static transfer & formatting helpers
        [[nodiscard]] static double evaluateStaticTransferDb (double inputDb, double ceilingDb, double gainDb) noexcept;
        [[nodiscard]] static juce::String formatParamReadout (int paramIndex, double value);
        [[nodiscard]] static juce::String formatSignedDb (double db);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        // Exposed for tests & host verification
        void setViewMode (ViewMode mode);
        [[nodiscard]] ViewMode viewMode() const noexcept { return activeView; }
        void setWindowSeconds (int seconds); // 2, 4, or 8
        [[nodiscard]] int windowSeconds() const noexcept { return spanSeconds; }
        void setFrozen (bool freeze);
        [[nodiscard]] bool isFrozen() const noexcept { return frozen; }
        void clearHistory();
        void pushObservedReductionSample (double timeSec, float reductionDb, bool valid = true);
        [[nodiscard]] float observedWindowMaxReductionDb() const noexcept;
        [[nodiscard]] float currentSmoothedReductionDb() const noexcept { return reductionDb; }
        [[nodiscard]] int historySampleCount() const noexcept { return static_cast<int> (liveHistory.size()); }
        [[nodiscard]] int reportedLatencySamples() const noexcept { return cachedLatencySamples; }
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void setInspectNormX (float normX); // [0..1], <0 clears inspection probe
        [[nodiscard]] float inspectNormX() const noexcept { return probeNormX; }

        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        /** The Spectrum tab's live levels (ADR-0208). */
        [[nodiscard]] const ui::LiveSpectrum& liveInputSpectrum() const noexcept { return inputSpectrum; }
        [[nodiscard]] const ui::LiveSpectrum& liveOutputSpectrum() const noexcept { return outputSpectrum; }

    private:
        struct KnobLookAndFeel;
        struct ViewTabButton;
        struct PillActionButton;
        struct ValueReadoutButton;
        struct LimiterPlotCanvas;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] float readEffectiveParam (int paramIndex) const;
        void writeParam (int paramIndex, float value, bool checkpoint);
        void wireKnob (ui::Knob& knob, int paramIndex);
        void openNumericCallout (int paramIndex, juce::Component& target);

        [[nodiscard]] juce::Colour ceilingColour() const noexcept;
        [[nodiscard]] juce::Colour inputColour() const noexcept;
        [[nodiscard]] juce::Colour outputColour() const noexcept;
        [[nodiscard]] juce::Colour reductionColour() const noexcept;

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<LimiterPlotCanvas> plotCanvas;

        std::unique_ptr<ViewTabButton> historyTabBtn;
        std::unique_ptr<ViewTabButton> curveTabBtn;
        std::unique_ptr<ViewTabButton> spectrumTabBtn;
        ui::LiveSpectrum inputSpectrum { ui::LiveSpectrum::Side::input }, outputSpectrum;
        std::unique_ptr<PillActionButton> freezeBtn;
        std::unique_ptr<PillActionButton> spanBtn;

        // Exact 3 registered parameters in stored order: 0=ceiling, 1=gain, 2=release
        std::array<ui::Knob, 3> knobs {{
            ui::Knob { -12.0,  0.0,  -1.0, ui::colour::accent },
            ui::Knob {   0.0, 24.0,   0.0, ui::colour::accent },
            ui::Knob {   1.0, 500.0, 60.0, ui::colour::accent }
        }};
        std::array<std::unique_ptr<ValueReadoutButton>, 3> readouts;

        ViewMode activeView = ViewMode::history;
        int spanSeconds = 4;
        bool frozen = false;
        bool bypassed = false;
        bool refreshing = false;

        void recordReduction (double timeSec, float grDb, bool valid);

        // Bounded timestamped GR-only history (at 30 Hz, 8 s = 240 samples; keep 320 cap)
        static constexpr size_t kMaxHistorySamples = 320;
        std::deque<HistorySample> liveHistory;
        std::deque<HistorySample> frozenHistory;
        double clockSec = 0.0;
        double lastTimerMs = 0.0;
        double lastTransportBeat = -1.0;
        bool wasPlaying = false;
        bool externalTelemetryInjected = false;
        float reductionDb = 0.0f;
        float frozenReductionDb = 0.0f;
        int cachedLatencySamples = 87;
        float probeNormX = -1.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrLimiterView)
    };
}
