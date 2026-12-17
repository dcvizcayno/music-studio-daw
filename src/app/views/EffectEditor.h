#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/Effects.h>

#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Editor for one built-in effect: a knob per parameter, on/off, sidechain key and a
        gain-reduction meter for dynamics. Edits go through Studio, so they undo.
        Shown in its own window that stays above the app (ADR-0088). */
    class EffectEditor final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        EffectEditor (Studio&, model::Id effectId);
        ~EffectEditor() override;

        /** Opens the editor for a built-in effect in its own window, or the plugin window for a
            plugin effect (ADR-0088). Several stay open at once, above the app; an editor already
            open comes to the front. It reopens where it was last, else near `anchor`. */
        static void open (Studio&, model::Id effectId, juce::Component& anchor);
        /** Closes one built-in effect window if open (used when the effect is removed or undone). */
        static void close (model::Id effectId);
        /** Closes every built-in effect window (a new or opened song, quitting). */
        static void closeAll();
        /** Effects whose window is open. */
        [[nodiscard]] static std::vector<model::Id> openEffects();

        /** A setting as the editor shows it ("90 Hz", "-2.5 dB", "45%"). */
        static juce::String formatValue (const dsp::ParamSpec&, double);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        /** Scale callback invoked when resizing 50%..200% via grip or Zoom menu. */
        std::function<void (float)> onScaleRequested;
        [[nodiscard]] float currentScale() const noexcept { return uiScale; }
        static constexpr int standardWidth = PluginChrome::standardWidth;
        static constexpr int standardHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f, maxScale = 2.0f, defaultScale = 1.0f;
        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }

        /** Exposed for tests & header verification: switches active A/B bank (never overwrites). */
        void selectBank (int bankIndex);
        /** Copies active bank into inactive bank (A -> B or B -> A). */
        void copyActiveBankToOther();
        /** Restores ONLY the active bank to the currently loaded preset (preserves other bank & outer bypass + native Undo). */
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        /** Opens/closes the bounded scrollable Controls Drawer listing all 1..N parameters. */
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] int visiblePrimaryControlCount() const noexcept { return cells.size(); }
        [[nodiscard]] juce::String currentPresetLabel() const;

        // Mr Gate v5.1 helpers (active only when fxType == dsp::EffectType::gate; no-op for other effects)
        void setGateViewMode (int modeIndex);
        [[nodiscard]] int gateViewMode() const noexcept;
        [[nodiscard]] bool commitGateValueText (int paramIndex, const juce::String& text);
        void beginGateGraphDrag();
        void updateGateGraphDrag (float normX, float normY);
        void endGateGraphDrag (bool cancel);
        [[nodiscard]] bool isGateGraphDragging() const noexcept;
        void pushGateHistorySample (std::optional<float> grDb);
        void clearGateHistory();
        [[nodiscard]] int gateHistoryValidCount() const noexcept;
        [[nodiscard]] int gateHistoryCapacity() const noexcept;
        void setGatePreviewMeterDb (std::optional<float> grDb);
        void setGatePreviewHistory (const std::vector<std::optional<float>>& samples);
        [[nodiscard]] static float gateMeterFillFraction (float reductionDb) noexcept;
        [[nodiscard]] static float gateTransferOutputDb (float inputDb, float thresholdDb, float rangeDb) noexcept;
        [[nodiscard]] static juce::String formatGateGainReduction (float reductionDb, bool bypassed, bool hasTelemetry);
        [[nodiscard]] static juce::String formatGateParamValue (int paramIndex, double value);

        // Mr Low-pass filter v5.1 helpers (active only when fxType == dsp::EffectType::filter; no-op for other effects)
        struct FilterResponsePoint
        {
            double wetDb = 0.0;
            double outDb = 0.0;
            double effectiveCutoffHz = 20000.0;
        };
        void setFilterViewMode (int modeIndex);
        [[nodiscard]] int filterViewMode() const noexcept;
        void setFilterSlope (bool steep24);
        [[nodiscard]] bool commitFilterValueText (int paramIndex, const juce::String& text);
        void setFilterHoverProbeHz (std::optional<double> freqHz);
        [[nodiscard]] std::optional<double> filterHoverProbeHz() const noexcept;
        void beginFilterGraphDrag (float normX, float normY, bool fine = false);
        void updateFilterGraphDrag (float normX, float normY);
        void endFilterGraphDrag (bool cancel);
        [[nodiscard]] bool isFilterGraphDragging() const noexcept;
        void setFilterPreviewSampleRate (std::optional<double> sampleRateHz);
        [[nodiscard]] double filterEffectiveSampleRate() const noexcept;
        [[nodiscard]] static FilterResponsePoint computeFilterResponse (double freqHz,
                                                                        double cutoffHz,
                                                                        double resonance,
                                                                        bool steep24,
                                                                        double mix,
                                                                        double sampleRate) noexcept;
        [[nodiscard]] static double filterNormXToHz (double normX) noexcept;
        [[nodiscard]] static double filterHzToNormX (double hz) noexcept;
        [[nodiscard]] static juce::String formatFilterFrequency (double hz);
        [[nodiscard]] static juce::String formatFilterGainDb (double db);
        [[nodiscard]] static juce::String formatFilterParamValue (int paramIndex, double value);

        // Mr FET v5.1 helpers (active only when fxType == dsp::EffectType::fetCompressor; no-op for other effects)
        void setFetViewMode (int modeIndex);
        [[nodiscard]] int fetViewMode() const noexcept;
        [[nodiscard]] bool commitFetValueText (int paramIndex, const juce::String& text);
        void setFetToggleParam (int paramIndex, bool on);
        void pushFetHistorySample (std::optional<float> rawGrDb, std::optional<double> timestampSec = std::nullopt);
        void clearFetHistory();
        [[nodiscard]] int fetHistoryValidCount() const noexcept;
        [[nodiscard]] int fetHistoryCapacity() const noexcept;
        [[nodiscard]] float fetHistorySpanDb() const noexcept;
        void setFetPreviewState (std::optional<float> needleDb,
                                 const std::vector<std::pair<float, float>>& rawAndNeedleTrace,
                                 bool hasTelemetry = true);
        void clearFetPreviewState();
        [[nodiscard]] float fetCurrentNeedleDb() const noexcept;
        [[nodiscard]] bool fetHasTelemetry() const noexcept;
        [[nodiscard]] static float fetNeedleAngleRadians (float grDb) noexcept;
        [[nodiscard]] static float fetDetectorLawDb (float keyDb, float ratio, bool all, bool compress, bool bypassed) noexcept;
        [[nodiscard]] static juce::String formatFetGainReduction (float grDb, bool bypassed, bool compress, bool hasTelemetry);
        [[nodiscard]] static juce::String formatFetParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatFetTimingCaption (int paramIndex, float dialValue);


        // Mr Opto v5.1 helpers (active only when fxType == dsp::EffectType::optoLeveler; no-op for other effects)
        void setOptoViewMode (int modeIndex);
        [[nodiscard]] int optoViewMode() const noexcept;
        void setOptoLimitMode (bool limitOn);
        [[nodiscard]] bool commitOptoValueText (int paramIndex, const juce::String& text);
        void pushOptoHistorySample (std::optional<float> rawGrDb, std::optional<float> needleGrDb);
        void clearOptoHistory();
        [[nodiscard]] int optoHistoryValidCount() const noexcept;
        [[nodiscard]] int optoHistoryCapacity() const noexcept;
        void setOptoPreviewMeter (std::optional<float> rawGrDb, std::optional<float> needleGrDb = std::nullopt);
        void setOptoPreviewHistory (const std::vector<std::optional<float>>& rawSamples,
                                    const std::vector<std::optional<float>>& needleSamples);
        void clearOptoPreview();
        [[nodiscard]] float optoDisplayedGrDb() const noexcept;
        [[nodiscard]] static float optoNeedleAngleDeg (float grDb) noexcept;
        [[nodiscard]] static juce::Point<float> optoMeterArcPoint (float angleDeg, float radiusScale = 1.0f) noexcept;
        [[nodiscard]] static float optoStaticReductionDb (float detectorDb, float peakReduction, bool limitMode) noexcept;
        [[nodiscard]] static juce::String optoFormatGrDb (float grDb);
        [[nodiscard]] static juce::String optoFormatParamValue (int paramIndex, double value);
        [[nodiscard]] static std::optional<float> optoParseParamText (int paramIndex, const juce::String& text);



        // Mr Transient Shaper v5.1 helpers (active only when fxType == dsp::EffectType::transientShaper; no-op for other effects)
        enum class TransientDisplaySource
        {
            modelDrumLoop = 0,
            modelSnareHit = 1,
            modelSilence = 2,
            measured = 3,
            unavailable = 4
        };
        struct TransientBin
        {
            float low = 0.0f;
            float high = 0.0f;
            float envIn = 0.0f;
            float envOut = 0.0f;
            float wetGainDb = 0.0f;
        };
        struct TransientModelResult
        {
            std::vector<TransientBin> bins;
            float peakLinear = 0.0f;
            float peakDb = -std::numeric_limits<float>::infinity();
            bool valid = true;
        };
        void setTransientViewMode (int modeIndex);
        [[nodiscard]] int transientViewMode() const noexcept;
        [[nodiscard]] bool transientIsModelMode() const noexcept;
        [[nodiscard]] bool commitTransientValueText (const char* paramId, const juce::String& text);
        void setTransientHoverBin (std::optional<int> binIndex);
        [[nodiscard]] std::optional<int> transientHoverBin() const noexcept;
        void setTransientPreviewSource (TransientDisplaySource src);
        [[nodiscard]] TransientDisplaySource transientDisplaySource() const noexcept;
        void setTransientMeasuredBins (const std::vector<TransientBin>& bins, float peakLinear, bool valid);
        void clearTransientMeasuredBins();
        [[nodiscard]] static TransientModelResult computeTransientModel (float attack,
                                                                         float sustain,
                                                                         float outputDb,
                                                                         float mix,
                                                                         bool active,
                                                                         TransientDisplaySource source = TransientDisplaySource::modelDrumLoop);
        [[nodiscard]] static juce::String formatTransientParamValue (const char* paramId, double value);
        [[nodiscard]] static juce::String formatTransientPeakDb (float peakLinear, bool valid);


    private:
        struct Cell;
        struct GatePresenter;
        struct FilterPresenter;
        struct FetPresenter;
        struct OptoPresenter;
        struct TransientShaperPresenter;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        model::Effect* effect();
        int channel() const;
        float readParam (const char* id, float fallback) const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void paintVisualizationDeck (juce::Graphics& g, juce::Rectangle<float> deck, float scale) const;
        void paintEqVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintFilterVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintDynamicsVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintAnalogVuVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintReverbVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintDelayVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintModulationVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintSaturatorVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintPitchVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;

        Studio& studio;
        model::Id effectId;
        dsp::EffectType fxType;
        std::unique_ptr<PluginChrome> chrome;
        juce::OwnedArray<Cell> cells;
        std::unique_ptr<GatePresenter> gatePresenter;
        std::unique_ptr<FilterPresenter> filterPresenter;
        std::unique_ptr<FetPresenter> fetPresenter;
        std::unique_ptr<OptoPresenter> optoPresenter;
        std::unique_ptr<TransientShaperPresenter> transientPresenter;

        float reductionDb = 0.0f;
        bool hasReduction = false;
        bool hasValidReduction = false;
        float uiScale = 1.0f;
        int baseWidth = standardWidth, baseHeight = standardHeight;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectEditor)
    };
}
