#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/Effects.h>

#include <array>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    class MrAutoPitchView;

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
        /** Opens (or reactivates) the foreground Note Editor layer inside an open Mr Vocal PitchTune
            Live window for `effectId` so it stays in the same peer above Live. Returns false if no
            Live window is open for `effectId` (caller should fall back to standalone clip-only mode). */
        [[nodiscard]] static bool openVocalPitchEditorInLiveWindow (model::Id effectId, model::Id clipId);
        /** Returns the live MrAutoPitchView hosted in an open EffectWindow for `effectId`, or nullptr. */
        [[nodiscard]] static MrAutoPitchView* findOpenAutoPitchView (model::Id effectId);
        /** Temporarily demotes/restores topmost flags on open EffectWindows while a standalone
            clip-only PitchTune Note Editor window is active (never sets global topmost on the editor). */
        static void setTopmostSuppressedForStandaloneEditor (bool suppress);

        /** A setting as the editor shows it ("90 Hz", "-2.5 dB", "45%"). */
        static juce::String formatValue (const dsp::ParamSpec&, double);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;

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
        /** The low-pass filter's live output spectrum (ADR-0208); null for other effects. */
        [[nodiscard]] const ui::LiveSpectrum* filterLiveSpectrum() const noexcept;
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



        // Mr Space Reverb v5.1 helpers (active only when fxType == dsp::EffectType::spaceReverb; no-op for other effects)
        struct SpaceReverbInsertTelemetry
        {
            bool available = false;
            float inL = 0.0f;
            float inR = 0.0f;
            float outL = 0.0f;
            float outR = 0.0f;
        };
        struct SpaceReverbTapInfo
        {
            float timeMs = 0.0f;
            float gain = 0.0f;
            float gainDb = -60.0f;
            bool isRight = false;
        };
        void setSpaceReverbViewMode (int modeIndex);
        [[nodiscard]] int spaceReverbViewMode() const noexcept;
        void setSpaceReverbInsertTelemetry (std::optional<SpaceReverbInsertTelemetry> telemetry);
        [[nodiscard]] bool spaceReverbMetersVisible() const noexcept;
        [[nodiscard]] bool spaceReverbTimerRunning() const noexcept { return isTimerRunning(); }
        [[nodiscard]] juce::Rectangle<float> spaceReverbGraphBoundsLogical() const noexcept;
        [[nodiscard]] bool commitSpaceReverbValueText (const char* paramId, const juce::String& text);
        void showSpaceReverbHelp();
        [[nodiscard]] static float spaceReverbTimeSpanMs (float preDelayMs, float decaySec) noexcept;
        [[nodiscard]] static std::vector<SpaceReverbTapInfo> spaceReverbEarlyTaps (int typeIndex);
        [[nodiscard]] static juce::String formatSpaceReverbParamValue (const char* paramId, double value);
        [[nodiscard]] static std::optional<float> parseSpaceReverbParamText (const char* paramId, const juce::String& text);
        [[nodiscard]] static float spaceReverbMeterFillFraction (float peakLinear) noexcept;
        [[nodiscard]] static juce::String formatSpaceReverbPeakDb (float peakLinear);



        // Mr Delay v5.1 helpers (active only when fxType == dsp::EffectType::delay; no-op for other effects)
        struct DelayRepeatTap
        {
            int index = 0;            // 0 = dry, 1..16 = wet repeat
            int side = 0;             // 0 = both (L & R), -1 = Left only, +1 = Right only
            double timeMs = 0.0;
            double gain = 0.0;
            double gainDb = -120.0;
        };
        struct DelayToneResponsePoint
        {
            double singlePassDb = 0.0;
            double threePassDb = 0.0;
            double sixPassDb = 0.0;
            double effectiveCutoffHz = 6000.0;
            bool clampedToNyquistMargin = false;
        };
        void setDelayToneCompareMode (bool show136);
        [[nodiscard]] bool delayToneCompareMode() const noexcept;
        void setDelaySyncMode (bool syncOn);
        void setDelayPingPongMode (bool pingPongOn);
        [[nodiscard]] bool commitDelayValueText (int paramIndex, const juce::String& text);
        void beginDelayRepeatDrag (bool fine = false);
        void updateDelayRepeatDragDeltaPx (float deltaLogicalPx, bool fine = false);
        void endDelayRepeatDrag (bool cancel);
        [[nodiscard]] bool isDelayRepeatDragging() const noexcept;
        void beginDelayToneDrag (bool fine = false);
        void updateDelayToneDragNormX (float normX, bool fine = false);
        void endDelayToneDrag (bool cancel);
        [[nodiscard]] bool isDelayToneDragging() const noexcept;
        void setDelayHoverRepeatIndex (std::optional<int> tapIndex);
        [[nodiscard]] std::optional<int> delayHoverRepeatIndex() const noexcept;
        void setDelayHoverToneHz (std::optional<double> freqHz);
        [[nodiscard]] std::optional<double> delayHoverToneHz() const noexcept;
        void setDelayPreviewSampleRate (std::optional<double> sampleRateHz);
        [[nodiscard]] double delayEffectiveSampleRate() const noexcept;
        void setDelayPreviewBpm (std::optional<double> bpm);
        [[nodiscard]] double delayEffectiveBpm() const noexcept;
        void setDelayPreviewOutputPeaks (std::optional<std::pair<float, float>> peaksLr);
        [[nodiscard]] bool delayHasPreviewOutputPeaks() const noexcept;
        [[nodiscard]] bool delayTimerRunning() const noexcept { return isTimerRunning(); }
        void showDelayHelp();
        [[nodiscard]] static std::unique_ptr<juce::Component> createDelayHelpContent (int width, int height);
        [[nodiscard]] static double computeDelayIntervalMs (double beats, double freeMs, bool sync, double bpm) noexcept;
        [[nodiscard]] static double computeDelayRulerSpanMs (double intervalMs, double lockedSpanMs = 0.0) noexcept;
        [[nodiscard]] static std::vector<DelayRepeatTap> computeDelayRepeats (double intervalMs,
                                                                              double feedback,
                                                                              double mix,
                                                                              bool pingPong,
                                                                              bool bypassed,
                                                                              double rulerSpanMs);
        /** How loud sound that went in `ageMs` ago is when it next comes back on that side (0 left, 1 right):
            equal to each repeat's own gain at that repeat, evenly falling in dB between them (ADR-0209). */
        [[nodiscard]] static double delayTrailGain (double ageMs, double intervalMs, double feedback, double mix,
                                                    bool pingPong, bool bypassed, int side) noexcept;
        [[nodiscard]] const ui::LiveSpectrum* delayLiveSpectrum() const noexcept;
        /** The levels behind the delay, space reverb, chorus, phaser and soft clipper pictures, or null. */
        [[nodiscard]] const ui::LiveLevels* liveLevelsShown() const noexcept;
        [[nodiscard]] std::optional<double> chorusLiveSweep() const noexcept;
        [[nodiscard]] static DelayToneResponsePoint computeDelayToneResponse (double freqHz,
                                                                              double cutoffHz,
                                                                              double sampleRate) noexcept;
        [[nodiscard]] static double delayToneHzToNormX (double hz) noexcept;
        [[nodiscard]] static double delayToneNormXToHz (double normX) noexcept;
        [[nodiscard]] static juce::String formatDelayBeatDivision (double beats);
        [[nodiscard]] static juce::String formatDelayMs (double ms);
        [[nodiscard]] static juce::String formatDelayToneHz (double hz);
        [[nodiscard]] static juce::String formatDelayParamValue (int paramIndex, double value);



        // Mr Chorus v5.1 helpers (active only when fxType == dsp::EffectType::chorus; no-op for other effects)
        void setChorusViewMode (int modeIndex);
        [[nodiscard]] int chorusViewMode() const noexcept;
        void setChorusPhaseCycles (double cycles);
        [[nodiscard]] double chorusPhaseCycles() const noexcept;
        [[nodiscard]] bool commitChorusValueText (int paramIndex, const juce::String& text);
        void setChorusInsertTelemetry (float peakLinearL, float peakLinearR, bool available = true);
        void clearChorusInsertTelemetry();
        [[nodiscard]] bool chorusHasInsertTelemetry() const noexcept;
        void setChorusPreviewSampleRate (std::optional<double> sampleRateHz);
        [[nodiscard]] double chorusEffectiveSampleRate() const noexcept;
        void openChorusHelp();
        [[nodiscard]] std::unique_ptr<juce::Component> createChorusHelpContent (int width, int height) const;
        [[nodiscard]] static double chorusDryCoeff (double mix) noexcept;
        [[nodiscard]] static double chorusEffectCoeff (double mix) noexcept;
        [[nodiscard]] static double chorusMixFromDryCoeff (double dryCoeff) noexcept;
        [[nodiscard]] static double chorusMixFromEffectCoeff (double effectCoeff) noexcept;
        [[nodiscard]] static double chorusNominalDelayMs (double delayMs, double depthMs, int channel, double cycles) noexcept;
        [[nodiscard]] static double chorusResponseMagnitudeDb (double freqHz,
                                                               double delayMs,
                                                               double depthMs,
                                                               double mix,
                                                               int channel,
                                                               double cycles,
                                                               double sampleRate,
                                                               bool active = true) noexcept;
        [[nodiscard]] static juce::String formatChorusLevelDb (double coeff);
        [[nodiscard]] static juce::String formatChorusParamValue (int paramIndex, double value);



        // Mr Phaser v5.1 helpers (active only when fxType == dsp::EffectType::phaser; no-op for other effects)
        struct PhaserTransferPoint
        {
            double responseDb = 0.0;
            double unwrappedPhaseDeg = 0.0;
            double sweepFreqHz = 700.0;
        };
        void setPhaserViewMode (int modeIndex);
        [[nodiscard]] int phaserViewMode() const noexcept;
        void setPhaserInspectPhase (double phaseCycles);
        [[nodiscard]] double phaserInspectPhase() const noexcept;
        void setPhaserPreviewSampleRate (std::optional<double> sampleRateHz);
        [[nodiscard]] double phaserEffectiveSampleRate() const noexcept;
        void setPhaserLivePhaseTelemetry (std::optional<double> livePhaseCycles);
        [[nodiscard]] bool phaserHasLivePhaseTelemetry() const noexcept;
        void setPhaserInsertTelemetry (std::optional<float> peakLeftLinear,
                                       std::optional<float> peakRightLinear,
                                       std::optional<float> holdLeftLinear = std::nullopt,
                                       std::optional<float> holdRightLinear = std::nullopt);
        void clearPhaserInsertTelemetry();
        [[nodiscard]] bool phaserHasInsertTelemetry() const noexcept;
        void setPhaserAnimationFrozen (bool frozen);
        [[nodiscard]] bool phaserAnimationFrozen() const noexcept;
        [[nodiscard]] bool commitPhaserValueText (int paramIndex, const juce::String& text);
        void beginPhaserGraphDrag (float normX, bool fine = false);
        void updatePhaserGraphDrag (float normX);
        void endPhaserGraphDrag (bool cancel);
        [[nodiscard]] bool isPhaserGraphDragging() const noexcept;
        void setPhaserHoverFreqHz (std::optional<double> freqHz);
        [[nodiscard]] std::optional<double> phaserHoverFreqHz() const noexcept;
        [[nodiscard]] bool openPhaserHelpDialog();
        void closePhaserHelpDialog();
        [[nodiscard]] bool isPhaserHelpDialogOpen() const noexcept;
        [[nodiscard]] bool isPhaserTimerRunning() const noexcept { return isTimerRunning(); }
        [[nodiscard]] static double phaserSweepHz (double centreHz,
                                                   double depth,
                                                   double phaseCycles,
                                                   int channel,
                                                   double sampleRate) noexcept;
        [[nodiscard]] static PhaserTransferPoint computePhaserPoint (double freqHz,
                                                                     double centreHz,
                                                                     double depth,
                                                                     double feedback,
                                                                     double mix,
                                                                     double phaseCycles,
                                                                     int channel,
                                                                     double sampleRate) noexcept;
        [[nodiscard]] static double phaserScaleDb (double feedback, double mix) noexcept;
        [[nodiscard]] static double phaserNormXToHz (double normX) noexcept;
        [[nodiscard]] static double phaserHzToNormX (double hz) noexcept;
        [[nodiscard]] static juce::String formatPhaserFrequency (double hz);
        [[nodiscard]] static juce::String formatPhaserParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatPhaserMixBreakdown (double mix);
        [[nodiscard]] static juce::String formatPhaserCycleDuration (double rateHz, bool bypassed);



        // Mr Saturator v5.1 helpers (active only when fxType == dsp::EffectType::saturator; no-op for other effects)
        struct SaturatorInsertTelemetry
        {
            std::vector<float> preSpectrumDb;
            std::vector<float> postSpectrumDb;
            std::array<float, 2> inPeakLinear  { 0.0f, 0.0f };
            std::array<float, 2> outPeakLinear { 0.0f, 0.0f };
            double sampleRate = 48000.0;
            bool valid = false;
        };
        void setSaturatorViewMode (int modeIndex);
        [[nodiscard]] int saturatorViewMode() const noexcept;
        void setSaturatorFrozen (bool frozen);
        [[nodiscard]] bool isSaturatorFrozen() const noexcept;
        void setSaturatorOversample (bool os4x);
        [[nodiscard]] bool commitSaturatorValueText (int paramIndex, const juce::String& text);
        void beginSaturatorGraphDrag (float normX, bool fine = false);
        void updateSaturatorGraphDrag (float normX);
        void endSaturatorGraphDrag (bool cancel);
        [[nodiscard]] bool isSaturatorGraphDragging() const noexcept;
        void setSaturatorHelpOpen (bool open);
        [[nodiscard]] bool isSaturatorHelpOpen() const noexcept;
        void setSaturatorInsertTelemetry (const SaturatorInsertTelemetry& telemetry);
        void setSaturatorInsertAudioBuffers (const float* inL, const float* inR,
                                             const float* outL, const float* outR,
                                             int numSamples, double sampleRate, int latencySamples = 0);
        void clearSaturatorInsertTelemetry();
        [[nodiscard]] bool saturatorHasTelemetry() const noexcept;
        [[nodiscard]] bool saturatorMetersVisible() const noexcept;
        [[nodiscard]] bool saturatorTimerRunning() const noexcept;
        [[nodiscard]] static float saturatorTransferOutput (float inputNorm, float driveDb) noexcept;
        [[nodiscard]] static float saturatorDriveHandleXNorm (float driveDb) noexcept;
        [[nodiscard]] static float saturatorXNormToDriveDb (float absXNorm) noexcept;
        [[nodiscard]] static double saturatorNormXToFreqHz (double normX, double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static double saturatorFreqHzToNormX (double freqHz, double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static SaturatorInsertTelemetry analyzeSaturatorStereoTelemetry (
            const float* inL, const float* inR,
            const float* outL, const float* outR,
            int numSamples, double sampleRate, int latencySamples = 0);
        [[nodiscard]] static juce::String formatSaturatorParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatSaturatorPeakDb (float peakLinear);

        // Mr Soft clipper v5.1 helpers (ADR-0210; no-op for other effects)
        struct SoftClipperSettings
        {
            float driveDb = 0.0f, ceilingDb = -0.3f, softness = 0.5f, outputDb = 0.0f, mix = 1.0f;
        };
        void setSoftClipperViewMode (int modeIndex);   ///< 0 Curve, 1 Peaks
        [[nodiscard]] int softClipperViewMode() const noexcept;
        [[nodiscard]] bool commitSoftClipperValueText (int paramIndex, const juce::String& text);
        void setSoftClipperHelpOpen (bool open);
        [[nodiscard]] bool isSoftClipperHelpOpen() const noexcept;
        [[nodiscard]] float softClipperClippedDb() const noexcept;
        /** Level after the shaper alone, for a level already driven. The same curve as the engine's. */
        [[nodiscard]] static float softClipperShapedDb (float drivenDb, const SoftClipperSettings& s) noexcept;
        /** Level out of the whole effect, and the same with the shaper left out. */
        [[nodiscard]] static float softClipperOutputDb (float inputDb, const SoftClipperSettings& s) noexcept;
        [[nodiscard]] static float softClipperUnclippedDb (float inputDb, const SoftClipperSettings& s) noexcept;


        // Mr Pitch Shifter v5.1 helpers (active only when fxType == dsp::EffectType::pitchShift; no-op for other effects)
        struct PitchShiftInsertTelemetry
        {
            std::vector<std::optional<float>> sourceMidiHistory;
            std::vector<float> inputSpectrumDb;
            std::vector<float> outputSpectrumDb;
            double sampleRate = 48000.0;
            double durationSec = 8.0;
            double cursorSec = 0.0;
            bool silence = false;
            bool valid = false;
        };
        void setPitchShiftViewMode (int modeIndex);
        [[nodiscard]] int pitchShiftViewMode() const noexcept;
        void setPitchShiftHeld (bool held);
        [[nodiscard]] bool isPitchShiftHeld() const noexcept;
        void applyPitchShiftIntervalShortcut (int semitones);
        void resetPitchShiftPad();
        void beginPitchShiftPadDrag (float normX, float normY);
        void updatePitchShiftPadDrag (float normX, float normY);
        void endPitchShiftPadDrag (bool cancel);
        [[nodiscard]] bool isPitchShiftPadDragging() const noexcept;
        [[nodiscard]] bool commitPitchShiftValueText (int paramIndex, const juce::String& text);
        [[nodiscard]] bool commitPitchShiftPadText (const juce::String& text);
        void setPitchShiftHelpOpen (bool open);
        [[nodiscard]] bool isPitchShiftHelpOpen() const noexcept;
        void setPitchShiftInsertTelemetry (const PitchShiftInsertTelemetry& telemetry);
        void setPitchShiftInsertAudioBuffers (const float* inL, const float* inR,
                                              const float* outL, const float* outR,
                                              int numSamples, double sampleRate, double cursorSec = 0.0);
        void clearPitchShiftInsertTelemetry();
        [[nodiscard]] bool pitchShiftHasTelemetry() const noexcept;
        [[nodiscard]] bool pitchShiftTimerRunning() const noexcept;
        [[nodiscard]] static double pitchShiftCombinedSemitones (float semitones, float fineCents) noexcept;
        [[nodiscard]] static double pitchShiftFrequencyRatio (float semitones, float fineCents) noexcept;
        [[nodiscard]] static juce::String pitchShiftIntervalName (float semitones, float fineCents);
        [[nodiscard]] static juce::String formatPitchShiftParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatPitchShiftSignedShift (float semitones, float fineCents);
        [[nodiscard]] static juce::String formatPitchShiftRatio (float semitones, float fineCents);
        [[nodiscard]] static std::optional<float> pitchShiftEstimateMidiNote (const float* mono,
                                                                              int numSamples,
                                                                              int centerIndex,
                                                                              double sampleRate) noexcept;
        [[nodiscard]] static PitchShiftInsertTelemetry analyzePitchShiftStereoTelemetry (
            const float* inL, const float* inR,
            const float* outL, const float* outR,
            int numSamples, double sampleRate, double cursorSec = 0.0);


        // Mr De-esser v5.1 helpers (active only when fxType == dsp::EffectType::deEsser; no-op for other effects)
        struct DeEsserInsertTelemetry
        {
            std::array<float, 281> spectrumDb {};
            float gainReductionDb = 0.0f;
            std::array<float, 6> bandReductionDb { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            std::array<float, 3> toneEqDb { 0.0f, 0.0f, 0.0f };
            std::uint32_t repairCount = 0;
            double sampleRate = 48000.0;
            bool hasAudio = false;
            bool live = false;
        };
        void setDeEsserMode (int modeIndex);
        [[nodiscard]] int deEsserMode() const noexcept;
        void setDeEsserMonitorMode (int monitorIndex);
        [[nodiscard]] int deEsserMonitorMode() const noexcept;
        void setDeEsserSelectedBand (int bandIndex);
        [[nodiscard]] int deEsserSelectedBand() const noexcept;
        void setDeEsserHelpOpen (bool open);
        [[nodiscard]] bool isDeEsserHelpOpen() const noexcept;
        void setDeEsserBandsOpen (bool open);
        [[nodiscard]] bool isDeEsserBandsOpen() const noexcept;
        void setDeEsserBandEditOpen (bool open);
        [[nodiscard]] bool isDeEsserBandEditOpen() const noexcept;
        [[nodiscard]] bool commitDeEsserValueText (int paramIndex, const juce::String& text);
        [[nodiscard]] bool runDeEsserLearnFromBuffers (const float* inL, const float* inR, int numSamples, double sampleRate);
        void deEsserResetToInit();
        void setDeEsserInsertTelemetry (const DeEsserInsertTelemetry& telemetry);
        void setDeEsserInsertAudioBuffers (const float* inL, const float* inR,
                                           int numSamples, double sampleRate,
                                           float gainReductionDb,
                                           const std::array<float, 6>& bandReductionDb,
                                           const std::array<float, 3>& toneEqDb,
                                           std::uint32_t repairCount,
                                           bool live = true);
        void clearDeEsserInsertTelemetry();
        [[nodiscard]] bool deEsserHasTelemetry() const noexcept;
        [[nodiscard]] bool deEsserTimerRunning() const noexcept;
        [[nodiscard]] static juce::String formatDeEsserParamValue (int paramIndex, double value);


    private:
        struct Cell;
        struct GatePresenter;
        struct FilterPresenter;
        struct FetPresenter;
        struct OptoPresenter;
        struct TransientShaperPresenter;
        struct SpaceReverbPresenter;
        struct DelayPresenter;
        struct ChorusPresenter;
        struct PhaserPresenter;
        struct SaturatorPresenter;
        struct SoftClipperPresenter;
        struct PitchShiftPresenter;
        struct DeEsserPresenter;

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
        std::unique_ptr<SpaceReverbPresenter> spaceReverbPresenter;
        std::unique_ptr<DelayPresenter> delayPresenter;
        std::unique_ptr<ChorusPresenter> chorusPresenter;
        std::unique_ptr<PhaserPresenter> phaserPresenter;
        std::unique_ptr<SaturatorPresenter> saturatorPresenter;
        std::unique_ptr<SoftClipperPresenter> softClipperPresenter;
        std::unique_ptr<PitchShiftPresenter> pitchShiftPresenter;
        std::unique_ptr<DeEsserPresenter> deEsserPresenter;

        float reductionDb = 0.0f;
        bool hasReduction = false;
        bool hasValidReduction = false;
        float uiScale = 1.0f;
        int baseWidth = standardWidth, baseHeight = standardHeight;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectEditor)
    };
}
