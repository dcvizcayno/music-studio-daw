#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrReverb.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Dedicated native v5.1 editor for Mr Reverb (dsp::EffectType::reverb, serialized type "reverb").
        960x654 logical canvas using shared PluginChrome (compact 58px header / 37px footer),
        pure semantic ms::ui::colour::* tokens across all 14 factory + custom JSON Looks,
        proportional 50%..200% zoom, and owner-contained non-modal overlays (zero top-level windows). */
    class MrReverbView final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        MrReverbView (Studio&, model::Id effectId);
        ~MrReverbView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 654;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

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

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        bool keyPressed (const juce::KeyPress&) override;

        // View & local state controls (separate from DSP state)
        void setGraphView (int mode);       ///< 0 = Reflections, 1 = Decay EQ, 2 = Post EQ
        [[nodiscard]] int graphView() const noexcept { return graphMode; }
        void setDetailPane (int pane);      ///< 0 = Room, 1 = Timing, 2 = Filters, 3 = EQ nodes
        [[nodiscard]] int detailPane() const noexcept { return paneMode; }
        void setTraceVisible (bool visible);
        [[nodiscard]] bool isTraceVisible() const noexcept { return traceVisible; }
        [[nodiscard]] const ui::LiveLevels& liveLevels() const noexcept { return levels; }
        void setHoldEnabled (bool hold);
        [[nodiscard]] bool isHoldEnabled() const noexcept { return holdEnabled; }
        void setWetSoloEnabled (bool solo);
        [[nodiscard]] bool isWetSoloEnabled() const noexcept { return wetSoloEnabled; }
        void setMixLockEnabled (bool locked);
        [[nodiscard]] bool isMixLockEnabled() const noexcept { return mixLockEnabled; }
        void setReducedMotion (bool reduced);
        [[nodiscard]] bool isReducedMotion() const noexcept { return reducedMotion; }

        // Direct parameter / interaction helpers (also used by headless tests)
        [[nodiscard]] bool commitParamText (int paramIndex, const juce::String& text);
        void toggleFollowSize();
        void initBank();
        void openPresetOverlay();
        void openSavePresetOverlay();
        void openDeletePresetOverlay();
        void openHelpOverlay();
        void openNumericEntryOverlay (const std::vector<int>& paramIndices);
        void closeActiveOverlay();
        [[nodiscard]] bool isOverlayOpen() const noexcept;
        [[nodiscard]] bool isHelpOverlayOpen() const noexcept;
        [[nodiscard]] bool isPresetOverlayOpen() const noexcept;

        // Reusable user preset management (persisted as .mseffect under user library)
        [[nodiscard]] juce::Result saveUserPreset (const juce::String& name);
        [[nodiscard]] bool deleteCurrentUserPreset();
        void recallExamplePreset (const juce::String& exampleId);

        // PluginChrome forwarding
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool isHeaderActiveOn() const noexcept;
        [[nodiscard]] bool isEditorTimerRunning() const noexcept { return isTimerRunning(); }

        // Optional deterministic telemetry override for QA visual captures / unit tests
        struct PreviewTelemetry
        {
            bool active = false;
            std::array<float, 129> specL {};
            std::array<float, 129> specR {};
            float outputPeakDb = -15.6f;
            float duckDb = 0.0f;
            double bpm = 120.0;
        };
        void setPreviewTelemetry (const PreviewTelemetry& preview);
        void clearPreviewTelemetry();
        void refreshImpulseProbeNow();

        // Shared formatting & coordinate math (single geometry model)
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static std::optional<float> parseParamText (int paramIndex, const juce::String& text);
        [[nodiscard]] static double eqFreqToLogicalX (double freqHz) noexcept;
        [[nodiscard]] static double logicalXToEqFreq (double x) noexcept;
        [[nodiscard]] static double decayMultToLogicalY (double mult) noexcept;
        [[nodiscard]] static double logicalYToDecayMult (double y) noexcept;
        [[nodiscard]] static double postGainToLogicalY (double db) noexcept;
        [[nodiscard]] static double logicalYToPostGain (double y) noexcept;

        /** The two non-factory example presets ("velvet", "pocket"), kept separate from builtInPresets. */
        struct ExamplePreset
        {
            const char* id;
            const char* name;
            const char* description;
            std::array<float, static_cast<size_t> (dsp::mrReverb::paramCount)> values;
        };
        [[nodiscard]] static const std::vector<ExamplePreset>& examplePresets();

    private:
        struct DialWidget;
        struct SpaceDialWidget;
        struct AnalyzerCanvas;
        struct DiffusionMiniPlot;
        struct PillButton;
        struct FooterTextButton;
        struct FooterIconButton;
        struct OverlayHost;

        struct LayoutTransform
        {
            float ox = 0.0f, oy = 0.0f;
            float sx = 1.0f, sy = 1.0f;
            float s = 1.0f;

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * sx, oy + y * sy, w * sx, h * sy };
            }

            [[nodiscard]] juce::Rectangle<int> rectI (float x, float y, float w, float h) const noexcept
            {
                const auto r = rectF (x, y, w, h);
                return { juce::roundToInt (r.getX()),
                         juce::roundToInt (r.getY()),
                         std::max (12, juce::roundToInt (r.getWidth())),
                         std::max (12, juce::roundToInt (r.getHeight())) };
            }
        };

        [[nodiscard]] LayoutTransform computeLayout (juce::Rectangle<int> bounds) const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelTag() const;
        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        void setParamValue (int paramIndex, float value, bool checkpoint);
        void beginParamGesture (int paramIndex);
        void endParamGesture (int paramIndex);
        void pushWetSoloToEngine();
        void syncControlVisibility();
        void updateSpectrumFromTelemetry();
        void ensureImpulseTrace() const;
        [[nodiscard]] double currentBpm() const noexcept;
        [[nodiscard]] double currentSampleRate() const noexcept;

        // Pure token colour palette helpers (zero hardcoded hex)
        [[nodiscard]] juce::Colour tokenAqua() const noexcept;
        [[nodiscard]] juce::Colour tokenBlue() const noexcept;
        [[nodiscard]] juce::Colour tokenGold() const noexcept;
        [[nodiscard]] juce::Colour tokenViolet() const noexcept;
        [[nodiscard]] juce::Colour readableTone (juce::Colour base) const noexcept;
        [[nodiscard]] juce::Colour dialColourForParam (int paramIndex) const noexcept;

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;

        bool refreshing = false;
        bool bypassed = false;
        int graphMode = 0;       // 0 = Reflections, 1 = Decay EQ, 2 = Post EQ
        int paneMode = 0;        // 0 = Room, 1 = Timing, 2 = Filters, 3 = EQ nodes
        bool traceVisible = true;
        ui::LiveLevels levels;   // the song in the reflections picture (ADR-0209)
        bool holdEnabled = false;
        bool wetSoloEnabled = false;
        bool mixLockEnabled = false;
        bool reducedMotion = false;

        std::array<float, static_cast<size_t> (dsp::mrReverb::paramCount)> cachedParams {};

        // Live & held telemetry (off audio thread)
        dsp::mrReverb::TelemetrySnapshot liveTelemetry {};
        std::array<float, 129> liveSpecL {};
        std::array<float, 129> liveSpecR {};
        float livePeakDb = -120.0f;
        float liveDuckDb = 0.0f;
        PreviewTelemetry previewTelemetry {};

        // Frozen Hold snapshot
        struct HoldSnapshot
        {
            std::array<float, static_cast<size_t> (dsp::mrReverb::paramCount)> params {};
            double preMs = 10.0;
            dsp::mrReverb::ImpulseTrace trace {};
            std::array<float, 129> specL {};
            std::array<float, 129> specR {};
        };
        std::optional<HoldSnapshot> heldSnapshot;

        // Private off-callback impulse probe cache
        mutable dsp::mrReverb::ImpulseTrace cachedTrace {};
        mutable std::string cachedTraceKey;

        // Analyzer top controls
        std::array<std::unique_ptr<PillButton>, 3> graphTabs;
        std::unique_ptr<PillButton> traceBtn;
        std::unique_ptr<PillButton> holdBtn;
        std::unique_ptr<PillButton> wetSoloBtn;
        std::unique_ptr<AnalyzerCanvas> analyzerCanvas;

        // Space card
        std::unique_ptr<SpaceDialWidget> spaceDial;
        std::unique_ptr<PillButton> followBtn;
        std::unique_ptr<FooterTextButton> decayRateBtn;

        // All 38 rotary dials (index 6 is spaceDial, 7 is followBtn, rest use DialWidget)
        std::map<int, std::unique_ptr<DialWidget>> dials;
        std::array<std::unique_ptr<PillButton>, 4> paneTabs;
        std::unique_ptr<DiffusionMiniPlot> diffusionPlot;

        // Footer middle controls
        std::unique_ptr<FooterTextButton> initBtn;
        std::unique_ptr<FooterTextButton> saveBtn;
        std::unique_ptr<FooterTextButton> deleteBtn;
        std::unique_ptr<FooterTextButton> helpBtn;
        std::unique_ptr<PillButton> lockMixBtn;
        std::unique_ptr<FooterIconButton> undoBtn;
        std::unique_ptr<FooterIconButton> redoBtn;

        // Owner-contained modal overlay host (Presets / Save / Delete / Numeric / Help)
        std::unique_ptr<OverlayHost> overlayHost;

        ui::ShowingWatcher showingWatcher { *this, [this] { visibilityChanged(); } };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrReverbView)
    };
}
