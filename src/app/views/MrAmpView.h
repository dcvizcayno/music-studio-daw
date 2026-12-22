#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrAmp.h>

#include <array>
#include <atomic>
#include <complex>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Amp (EffectType::mrAmp, ADR-0144 & ADR-0159).
        960x508 logical artboard inside shared PluginChrome header/footer using pure semantic Look tokens:
          - Left upper deck: Combined small-signal pink linear tone + cabinet response curve (20 Hz..20 kHz,
            -18..+18 dB) with 3 vertical draggable handles linked to Bass (115 Hz), Mid (580 Hz), and Treble
            (2.6 kHz), layered with off-audio-thread live stereo FFT spectrum (orange peaks, -90..0 dBFS),
            In/Out tap selection, and Hold.
          - Right upper deck: Amplifier voicing (Clean, Edge, Driven), 4x OS switch, Cabinet bypass switch,
            Built-in / User IR mode selector, 2x2 speaker cabinet cards (1x12 Open, 2x12 Tweed, 4x12 Vintage,
            4x12 Tight), or User IR A/B WAV loaders with relink/missing status, clear, Blend, Trim, and Auto Align.
          - Lower deck: 7 machined v5.1 rotary dials (Input, Drive, Bass, Mid, Treble, Presence, Output) with
            clickable inline numeric editing, Shift precision, keyboard editing, and double-click reset.
          - Footer: PluginChrome Controls - 15 drawer, non-modal in-editor Help overlay bound to mr-amp guide,
            4x/1x latency status, Color family label, Zoom menu, and 50%-200% resize grip. */
    class MrAmpView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        static constexpr int numParams = 15;
        static constexpr int numKnobs = 7;
        static constexpr int responsePoints = 301;
        static constexpr int spectrumBandCount = 281;

        enum class AnalyzerTap { input = 0, output = 1 };

        MrAmpView (Studio&, model::Id effectId);
        ~MrAmpView() override;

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

        // Pure DSP / coordinate / formatting helpers (callable in headless tests)
        [[nodiscard]] static double computeToneStackMagnitudeDb (double freqHz,
                                                                 float bass,
                                                                 float mid,
                                                                 float treble,
                                                                 float presence,
                                                                 double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static double computeBuiltInCabMagnitudeDb (double freqHz,
                                                                  int cabModel,
                                                                  double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static float freqToGraphLogicalX (double freqHz) noexcept;
        [[nodiscard]] static float gainDbToGraphLogicalY (double gainDb) noexcept;
        [[nodiscard]] static float spectrumDbToGraphLogicalY (double dbfs) noexcept;
        [[nodiscard]] static int fftSizeForSampleRate (double sampleRate) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Read-only stereo insert audio tap ingestion (lock-free, allocation-free, audio-thread safe)
        void pushInsertAudioBlock (const float* inL,
                                   const float* inR,
                                   const float* outL,
                                   const float* outR,
                                   int numSamples,
                                   double sampleRate) noexcept;
        void notifyInsertDiscontinuity() noexcept;
        void clearInsertAudioTap() noexcept;
        [[nodiscard]] bool hasLiveInsertTap() const noexcept;
        /** Passes on what the engine recorded since the last tick (ADR-0208); the timer calls it. */
        void pollInsertTap();

        // Analyzer UI state (tap, Hold, reduced motion)
        void setAnalyzerTap (AnalyzerTap tap);
        [[nodiscard]] AnalyzerTap analyzerTap() const noexcept { return currentTap; }
        void setAnalyzerHold (bool hold);
        [[nodiscard]] bool isAnalyzerHeld() const noexcept { return holdActive; }
        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;

        // Interactive & verification API
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void setHelpOverlayOpen (bool open);
        [[nodiscard]] bool isHelpOverlayOpen() const noexcept;
        void showHelp() { setHelpOverlayOpen (true); }
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        // PluginChrome forwarding & test helpers
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        // Headless gesture, response & FFT verification helpers
        void beginNodeDrag (int nodeIndex);
        void updateNodeDragDeltaDb (float deltaDb, bool fine = false);
        void endNodeDrag();
        [[nodiscard]] bool isNodeGestureActive() const noexcept { return nodeGestureActive; }
        [[nodiscard]] double currentResponseDbAtHz (double freqHz) const noexcept;
        [[nodiscard]] bool hasLoadedUserIrForDisplay() const noexcept { return irDisplayHasA || irDisplayHasB; }
        [[nodiscard]] int displayedIrAlignmentShift() const noexcept { return irShiftSamples; }
        void processPendingAnalyzerFramesForTest();
        void triggerAnalyzerTickForTest (double elapsedSeconds = 1.0 / 30.0);
        [[nodiscard]] const std::array<float, spectrumBandCount>& displayedSpectrumDb() const noexcept { return displayedSpecDb; }
        [[nodiscard]] float displayedSpectrumDbAtHz (double freqHz) const noexcept;
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        [[nodiscard]] double hostSampleRate() const noexcept;

    private:
        struct BodyGeometry
        {
            float ox = 0.0f;
            float oy = 79.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s = 1.0f;

            [[nodiscard]] float px (float lx) const noexcept { return ox + lx * sx; }
            [[nodiscard]] float py (float ly) const noexcept { return oy + (ly - 78.0f) * sy; }
            [[nodiscard]] juce::Rectangle<float> rectF (float lx, float ly, float lw, float lh) const noexcept
            {
                return { px (lx), py (ly), lw * sx, lh * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float lx, float ly, float lw, float lh) const noexcept
            {
                return { juce::roundToInt (px (lx)),
                         juce::roundToInt (py (ly)),
                         std::max (1, juce::roundToInt (lw * sx)),
                         std::max (1, juce::roundToInt (lh * sy)) };
            }
        };

        // Preallocated lock-free SPSC stereo ring buffer for real-time safe audio ingestion
        static constexpr uint32_t ringCapacity = 32768u;
        static constexpr uint32_t ringMask = ringCapacity - 1u;

        struct StereoRing
        {
            std::array<float, ringCapacity> left {};
            std::array<float, ringCapacity> right {};
            std::atomic<uint32_t> writePos { 0u };
            std::atomic<uint32_t> availableSamples { 0u };

            void reset() noexcept
            {
                writePos.store (0u, std::memory_order_relaxed);
                availableSamples.store (0u, std::memory_order_release);
            }

            void push (const float* l, const float* r, int count) noexcept
            {
                if (count <= 0 || l == nullptr || r == nullptr)
                    return;
                const int n = std::min (count, static_cast<int> (ringCapacity));
                const int offset = count - n;
                uint32_t wp = writePos.load (std::memory_order_relaxed);
                for (int i = 0; i < n; ++i)
                {
                    const uint32_t idx = (wp + static_cast<uint32_t> (i)) & ringMask;
                    const float sl = l[offset + i];
                    const float sr = r[offset + i];
                    left[idx] = std::isfinite (sl) ? sl : 0.0f;
                    right[idx] = std::isfinite (sr) ? sr : 0.0f;
                }
                writePos.store (wp + static_cast<uint32_t> (n), std::memory_order_release);
                const uint32_t prevAvail = availableSamples.load (std::memory_order_relaxed);
                const uint32_t nextAvail = std::min<uint32_t> (ringCapacity, prevAvail + static_cast<uint32_t> (n));
                availableSamples.store (nextAvail, std::memory_order_release);
            }
        };

        struct KnobLookAndFeel;
        struct ChoicePillButton;
        struct CompactToggleSwitch;
        struct CabModelCard;
        struct IrSlotButton;
        struct IrLinearSlider;
        struct ReadoutButton;
        struct HelpPillButton;
        struct ResponseSpectrumCanvas;
        struct HelpOverlay;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] BodyGeometry computeBodyGeometry() const noexcept;
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] float readParam (int paramIndex) const;
        void writeParam (int paramIndex, float value, bool checkpoint);
        void nudgeParam (int paramIndex, float delta);
        void wireKnob (ui::Knob& knob, int paramIndex);
        void openInlineEditor (int paramIndex, juce::Component& target);
        void dismissInlineEditor();
        void browseIrSlot (bool slotB);
        void clearIrSlot (bool slotB);

        void rebuildStaticGridCache (const BodyGeometry& bg);
        void rebuildResponseCache (const BodyGeometry& bg);
        void paintCabinetCurve (juce::Graphics& g, juce::Rectangle<float> inter, float s) const;
        void refreshUserIrDisplayCache (const model::Effect& e);
        void updateAnalyzerTimerRate();
        void runAnalyzerWorkerLoop();
        bool computeAnalyzerSnapshot (int tapIdx);
        void stepAnalyzerBallistics (double dtSeconds);

        // Pure Look-token semantic colour helpers (zero hardcoded hex, zero hardcoded colour constants)
        [[nodiscard]] juce::Colour pinkColour() const noexcept;
        [[nodiscard]] juce::Colour pinkReadableColour() const noexcept;
        [[nodiscard]] juce::Colour spectrumHotColour() const noexcept;
        [[nodiscard]] juce::Colour spectrumPeakColour() const noexcept;
        [[nodiscard]] juce::Colour spectrumBaseColour() const noexcept;
        [[nodiscard]] juce::Colour activeAccentColour() const noexcept;
        [[nodiscard]] juce::Colour readableAccentColour (juce::Colour base) const noexcept;
        [[nodiscard]] juce::Colour semanticColourForKnob (int knobSlot) const noexcept;
        [[nodiscard]] juce::Colour cardHairlineColour() const noexcept;
        [[nodiscard]] juce::Colour controlStrokeColour() const noexcept;

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        // Upper-left graph & controls
        std::unique_ptr<ChoicePillButton> tapInBtn;
        std::unique_ptr<ChoicePillButton> tapOutBtn;
        std::unique_ptr<ChoicePillButton> holdBtn;
        std::unique_ptr<ResponseSpectrumCanvas> graphCanvas;

        // Upper-right amp & cabinet controls
        std::unique_ptr<CompactToggleSwitch> osSwitch;
        std::array<std::unique_ptr<ChoicePillButton>, 3> voicingBtns;
        std::unique_ptr<CompactToggleSwitch> cabSwitch;
        std::array<std::unique_ptr<ChoicePillButton>, 2> cabModeBtns;
        std::array<std::unique_ptr<CabModelCard>, 4> cabCards;

        // User IR A/B controls (shown when cabMode == 1)
        std::unique_ptr<IrSlotButton> irSlotABtn;
        std::unique_ptr<IrSlotButton> irSlotBBtn;
        std::unique_ptr<IrLinearSlider> irBlendSlider;
        std::unique_ptr<IrLinearSlider> irTrimSlider;
        std::unique_ptr<CompactToggleSwitch> irAlignSwitch;
        std::unique_ptr<juce::FileChooser> irChooser;

        // Lower 7 knobs & editable readouts
        std::array<ui::Knob, numKnobs> knobs {{
            ui::Knob { -18.0, 18.0,  0.0, ui::colour::accent },
            ui::Knob {   0.0,  1.0, 0.45, ui::colour::warning },
            ui::Knob {   0.0, 10.0,  5.0, ui::colour::band7 },
            ui::Knob {   0.0, 10.0,  5.0, ui::colour::band7 },
            ui::Knob {   0.0, 10.0,  5.0, ui::colour::band7 },
            ui::Knob {   0.0, 10.0,  5.0, ui::colour::accent },
            ui::Knob { -24.0, 12.0,  0.0, ui::colour::accent }
        }};
        std::array<std::unique_ptr<ReadoutButton>, numKnobs> readouts;

        // Footer Help button & non-modal in-editor Help overlay
        std::unique_ptr<HelpPillButton> helpBtn;
        std::unique_ptr<HelpOverlay> helpOverlay;

        // Inline numeric editor
        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditorParam = -1;

        // Cached parameter & IR state
        std::array<float, numParams> cachedParams {{
            1.0f, 0.0f, 0.45f, 5.0f, 5.0f, 5.0f, 5.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f
        }};
        bool bypassed = false;
        bool irMissingA = false;
        bool irMissingB = false;
        bool irHasPathA = false;
        bool irHasPathB = false;
        int irShiftSamples = 0;
        juce::String irNameA { "Load WAV" };
        juce::String irNameB { "Load WAV" };

        // Cached User IR complex frequency response (301 log-spaced frequencies, L & R)
        std::string cachedIrPathA;
        std::string cachedIrPathB;
        int64_t cachedIrModA = 0;
        int64_t cachedIrModB = 0;
        double cachedIrSampleRate = 0.0;
        bool cachedIrAlign = true;
        bool irDisplayHasA = false;
        bool irDisplayHasB = false;
        std::array<std::array<std::complex<double>, responsePoints>, 2> irRespA {};
        std::array<std::array<std::complex<double>, responsePoints>, 2> irRespB {};

        // Graph node vertical drag gesture state
        bool nodeGestureActive = false;
        int activeDragNode = -1;
        int focusedNode = 0;
        int nodeGestureChannel = -1;
        float nodeDragStartValue = 5.0f;

        // Cached static grid & pink response paths
        int cachedGridW = 0;
        int cachedGridH = 0;
        juce::Path cachedMinorGrid;
        juce::Path cachedMajorGrid;
        juce::Path cachedZeroLine;
        juce::Path cachedResponseStroke;
        juce::Path cachedResponseFill;
        std::array<float, responsePoints> cachedResponseDb {};
        std::array<juce::Point<float>, 3> cachedNodePoints {};
        bool responseCacheDirty = true;

        // Off-audio-thread stereo insert analyzer state
        std::array<StereoRing, 2> tapRings {};
        std::atomic<double> tapSampleRate { 48000.0 };
        std::atomic<bool> liveTapConnected { false };
        std::atomic<uint32_t> audioDataSeq { 0u };
        std::atomic<uint32_t> discontinuityEpoch { 0u };
        std::atomic<int> requestedTap { 1 }; // default Out
        std::atomic<bool> workerStop { false };
        std::atomic<bool> workerViewVisible { true };

        // Double-buffered worker -> UI spectrum snapshot
        std::array<std::array<float, spectrumBandCount>, 2> publishedSpecDb {};
        std::atomic<uint32_t> publishedSpecIndex { 0u };
        std::atomic<uint32_t> publishedSpecSeq { 0u };
        std::atomic<uint32_t> publishedEpoch { 0u };
        uint32_t workerLastDataSeq = 0u;
        uint32_t workerLastEpoch = 0u;
        int workerLastTap = -1;
        int workerFftSize = 0;
        std::vector<float> workerHann;
        std::vector<float> workerCos;
        std::vector<float> workerSin;
        std::vector<uint32_t> workerBitRev;
        std::vector<float> workerRe;
        std::vector<float> workerIm;
        std::vector<float> workerPower;
        std::vector<float> workerTempL;
        std::vector<float> workerTempR;
        std::mutex analyzerComputeMutex;
        std::thread analyzerWorker;

        // UI-thread displayed spectrum & ballistics
        AnalyzerTap currentTap = AnalyzerTap::output;
        bool holdActive = false;
        std::optional<bool> reducedMotionOverride;
        uint32_t uiLastEpoch = 0u;
        double lastBallisticsMs = 0.0;
        std::array<float, spectrumBandCount> displayedSpecDb {};
        std::array<float, spectrumBandCount> heldSpecDb {};

        ui::InsertFeed insertFeed;
        std::int64_t insertReadFrom = 0;
        bool feedingFromEngine = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrAmpView)
    };
}
