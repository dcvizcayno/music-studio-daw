#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrBoss.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Boss (ADR-0191).
        960x508 logical artboard, aspect-locked 50%..200%, pure token-driven vector graphics
        reusing PluginChrome shared scale/family/formatting contracts and Tabler outline icons:
          - Header (0, 0, 960, 70): 5-bar waveform identity badge, title/subtitle, unified
            < | searchable preset selector | > bar, Restore (active bank only), A | B banks,
            directional A->B / B->A copy, and Active / Bypass pill switch (mirrored with host bypass).
          - Voice strip (12, 78, 936, 55): six equal 151 px voice cards (EDGY, CRUNCHY, BREAKY,
            SILKY, BASSY, DUSTY) with miniature saturation curve and band range, linked to Type dial.
          - Displays (y 141..308): Mid Response (log 20 Hz..20 kHz, shaded passband, bell marker,
            exact complex linear tone response, optional genuine insert output spectrum), Transfer
            (normalized native mid-band shaper curve), and Harmonics (0.7-peak sine waveform with
            local UI switch to 10-bar dB harmonic spectrum relative to H1).
          - Controls (12, 316, 936, 140): Type, larger Drive, Mix, bipolar Out rotary dials with
            clickable exact-value labels, 1x | 4x Oversampling switch, and genuine IN/OUT peak meters.
          - Footer (0, 464, 960, 44): Controls - 6 inline scrollable drawer, Init, Save, user-only
            Delete, channel label, non-modal in-editor Help overlay, latency readout, Color category,
            zoom menu, and 50%-200% resize grip. */
    class MrBossView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        static constexpr int numParams = dsp::mrBoss::paramCount;
        static constexpr int numVoices = dsp::mrBoss::typeCount;
        static constexpr int spectrumBins = 281;

        MrBossView (Studio&, model::Id effectId);
        ~MrBossView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;
        static constexpr float compactBelow = 0.70f;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Called when the user drags the corner handle or picks a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        // -----------------------------------------------------------------------------------------
        // Pure DSP display math & formatting helpers (callable directly in headless unit tests)
        [[nodiscard]] static double computeToneResponseDb (int voiceIndex,
                                                           float drive,
                                                           bool oversample4x,
                                                           double freqHz,
                                                           double hostSampleRate = 48000.0) noexcept;
        [[nodiscard]] static float evaluateShaper (int voiceIndex, float drive, float x) noexcept;
        [[nodiscard]] static std::array<float, 10> computeHarmonicLevelsDb (int voiceIndex, float drive) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, float value);
        [[nodiscard]] static std::optional<float> parseParamInput (int paramIndex, const juce::String& text);
        [[nodiscard]] static int reportedLatencySamples (bool oversample4x) noexcept { return oversample4x ? 16 : 0; }
        [[nodiscard]] static double voiceBandLowHz (int voiceIndex) noexcept;
        [[nodiscard]] static double voiceBandHighHz (int voiceIndex) noexcept;
        [[nodiscard]] static double voiceBellHz (int voiceIndex) noexcept;

        // -----------------------------------------------------------------------------------------
        // Genuine insert telemetry & non-destructive stereo sample tap API
        /** Preserved compatibility hook for MainComponent screenshot harness (linear peak 0..1). */
        void setPreviewTelemetry (float inputLevel, float outputLevel, float driveActivity);
        void clearPreviewTelemetry();

        /** Non-destructive stereo sample tap: computes genuine stereo peaks and log-spaced output
            spectrum from real audio buffers without modifying the samples. Call clearInsertTap()
            when disconnecting or when no real insert sample tap is available. */
        void pushInsertSamples (const float* inL, const float* inR,
                                const float* outL, const float* outR,
                                int numSamples, double sampleRate);
        void clearInsertTap();
        [[nodiscard]] bool hasInsertSpectrum() const noexcept { return insertSpectrumValid; }
        [[nodiscard]] float displayedInputPeakLinear() const noexcept { return inPeakLinear; }
        [[nodiscard]] float displayedOutputPeakLinear() const noexcept { return outPeakLinear; }

        /** Static, non-animated plots (default follows MS_REDUCED_MOTION and setup::reducedMotion). */
        void setReducedMotion (bool reduced);
        [[nodiscard]] bool isReducedMotionActive() const noexcept { return reducedMotion; }

        // -----------------------------------------------------------------------------------------
        // Local UI state & programmatic test/accessibility API
        void setHarmonicBarsMode (bool barsMode);
        [[nodiscard]] bool isHarmonicBarsMode() const noexcept { return showHarmonicBars; }

        void selectVoice (int voiceIndex);
        void setOversample4x (bool enabled);
        void togglePower();
        void applyInit();
        void restoreActiveBankToPreset();
        void stepPreset (int delta);
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        [[nodiscard]] int activeBankIndex() const noexcept { return activeAbSlot; }

        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return numParams; }

        void setHelpOverlayOpen (bool open);
        [[nodiscard]] bool isHelpOverlayOpen() const noexcept;
        void showHelp();
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        bool saveUserPresetDirect (const juce::String& name);
        bool deleteCurrentUserPresetDirect();
        bool commitValueText (int paramIndex, const juce::String& text);
        [[nodiscard]] juce::String currentPresetLabel() const { return presetLabel; }
        [[nodiscard]] juce::String currentChannelLabel() const;
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        void triggerTimerTickForTest();
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        [[nodiscard]] double hostSampleRate() const noexcept;

        // -----------------------------------------------------------------------------------------
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct LayoutMap
        {
            float sx = 1.0f;
            float sy = 1.0f;
            float s = 1.0f;
            float ox = 0.0f;
            float oy = 0.0f;

            [[nodiscard]] float px (float x) const noexcept { return ox + x * sx; }
            [[nodiscard]] float py (float y) const noexcept { return oy + y * sy; }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { px (x), py (y), w * sx, h * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (px (x)),
                         juce::roundToInt (py (y)),
                         std::max (1, juce::roundToInt (w * sx)),
                         std::max (1, juce::roundToInt (h * sy)) };
            }
        };

        struct VoiceCard;
        struct DialControl;
        struct LabelEditButton;
        struct HitButton;
        struct ResizeHandle;
        struct ControlsDrawer;
        struct HelpOverlay;
        struct SavePresetOverlay;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            std::map<std::string, float> params;
            bool readOnly = true;
            juce::File file;
        };

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void syncControls();
        void layoutAll();
        void invalidateCurveCache() noexcept { curveCacheDirty = true; }
        void rebuildCurveCacheIfNeeded();
        void updateTimerState();
        void pollInsertSpectrum();   ///< the live output spectrum from the engine (ADR-0208)
        void measureOutputSpectrum (const float* outL, const float* outR, int numSamples, double sampleRate);

        [[nodiscard]] model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;

        void reloadPresets();
        void applyPresetByIndex (int idx);
        void updatePresetLabel (const std::map<std::string, float>& live);
        void openPresetBrowser();
        void promptSaveUserPreset();
        void promptDeleteUserPreset();
        void openInlineValueEditor (int paramIndex, juce::Component& anchor);
        void dismissInlineEditor();
        void showScaleMenu (juce::Component& anchor);

        void captureActiveSlot();

        // Semantic colour derivation (100% ms::ui::colour::* token driven, zero literals)
        [[nodiscard]] juce::Colour hairlineCol() const noexcept;
        [[nodiscard]] juce::Colour strokeCol() const noexcept;
        [[nodiscard]] juce::Colour surfaceCol() const noexcept;
        [[nodiscard]] juce::Colour activeAccentCol() const noexcept;
        [[nodiscard]] juce::Colour cyanCol() const noexcept;
        [[nodiscard]] juce::Colour goldCol() const noexcept;
        [[nodiscard]] juce::Colour onAccentInk() const noexcept;
        [[nodiscard]] juce::Colour readableCol (juce::Colour c, juce::Colour bg) const noexcept;

        void paintChassisAndHeader (juce::Graphics&) const;
        void paintMidResponseCard (juce::Graphics&) const;
        void paintTransferCard (juce::Graphics&) const;
        void paintHarmonicsCard (juce::Graphics&) const;
        void paintControlsCard (juce::Graphics&) const;
        void paintFooter (juce::Graphics&) const;

        Studio& studio;
        model::Id effectId;

        LayoutMap map;
        bool bypassed = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        bool reducedMotion = false;
        bool showHarmonicBars = false;
        std::array<float, numParams> values {};

        // Genuine insert telemetry & optional real sample tap spectrum
        float inPeakLinear = 0.0f;
        float outPeakLinear = 0.0f;
        bool telemetryLive = false;
        bool previewActive = false;
        bool insertSpectrumValid = false;
        std::array<float, spectrumBins> spectrumDb {};
        dsp::mrBoss::Telemetry lastTel;

        // Preset library & restore baseline (active bank only)
        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName { "Init - Default" };
        juce::String presetLabel { "Init - Default" };
        std::array<std::map<std::string, float>, 2> bankRestoreParams;
        std::array<juce::String, 2> bankRestoreName { "Init - Default", "Init - Default" };
        std::array<bool, 2> bankRestoreValid { false, false };

        // A / B compare banks (sound parameters only; Active is global)
        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;

        // Static / semi-static cached curves (rebuilt only when params, scale, theme, or sr change)
        bool curveCacheDirty = true;
        int cachedType = -1;
        float cachedDrive = -1.0f;
        bool cachedOs4x = true;
        double cachedSr = 48000.0;
        bool cachedBars = false;
        int cachedW = 0;
        int cachedH = 0;
        juce::String cachedLookId;
        juce::Path cachedToneCurve;
        juce::Point<float> cachedBellPoint;
        juce::Path cachedTransferCurve;
        juce::Path cachedRefSine;
        juce::Path cachedShapedWave;
        std::array<float, 10> cachedHarmonicsDb {};

        // Header interactive controls
        std::unique_ptr<HitButton> prevBtn, presetBtn, nextBtn, restoreBtn;
        std::unique_ptr<HitButton> bankABtn, bankBBtn, copyBtn, powerBtn;

        // Voice strip (6 linked selectors)
        std::array<std::unique_ptr<VoiceCard>, numVoices> voiceCards;

        // Harmonics view toggle (local UI state)
        std::unique_ptr<HitButton> waveViewBtn, barsViewBtn;

        // Lower controls (4 dials + 4 editable labels + 1x/4x oversampling)
        std::array<std::unique_ptr<DialControl>, 4> dials;
        std::array<std::unique_ptr<LabelEditButton>, 4> dialLabels;
        std::unique_ptr<HitButton> os1xBtn, os4xBtn;

        // Footer interactive controls
        std::unique_ptr<HitButton> controlsBtn, initBtn, saveBtn, deleteBtn, helpBtn, zoomBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Inline overlays (strictly inside host window; zero native X11 dialogs in headless mode)
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<SavePresetOverlay> saveOverlay;
        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditorParam = -1;

        ui::InsertFeed insertFeed;
        double lastSpectrumMs = 0.0;
        ui::ShowingWatcher showingWatcher { *this, [this] { updateTimerState(); } };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrBossView)
    };
}
