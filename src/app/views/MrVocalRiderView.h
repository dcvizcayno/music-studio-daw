#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"
#include "../VocalRiderOffline.h"

#include <ms/dsp/VocalRider.h>
#include <ms/model/VocalRiderModel.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for F01 - Mr Vocal Rider (ADR-0152, v5.1).
        960x508 logical artboard inside shared PluginChrome header/footer using pure semantic Look tokens:
          - Toolbar (y=78..109): Persistent Written Curve / Real-Time Ride tabs plus mode-specific actions.
          - Graph pane (x=12..777, y=119..340): Detector status, toggleable Input/Output/Ride traces,
            Link range, Auto target or live Key readout, Hold, time readout, draggable violet limits,
            illuminated cyan gain path, draggable phrase nodes, numbered phrase acceptance strip, and
            empty-state guidance.
          - Faders & Peaks pane (x=786..948, y=119..340): Moving Rider fader (readout in auto modes,
            explicit manual option), separate post-rider Output trim fader, and segmented IN/OUT peaks.
          - 7-Knob deck (y=348..456): Target, Max up, Max down, Vocal sense, Music sense, Speed, Pause hold
            with direct numeric click-to-edit readouts, Shift fine drag, double-click reset, and keyboard nav.
          - Footer (y=464..508): PluginChrome Controls drawer (11 params), Init, channel tag, non-modal
            in-editor Help overlay (mr-vocal-rider.json), scrollable Phrase List overlay, Breath guard,
            contextual Ride/Idle/Audition/Read/Manual monitor toggle, Zoom, and 50%-200% resize grip. */
    class MrVocalRiderView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        static constexpr int numParams = 11;
        static constexpr int numKnobs  = 7;

        MrVocalRiderView (Studio&, model::Id effectId);
        ~MrVocalRiderView() override;

        static constexpr int baseWidth    = PluginChrome::standardWidth;
        static constexpr int baseHeight   = PluginChrome::standardHeight;
        static constexpr float minScale   = PluginChrome::minScale;
        static constexpr float maxScale   = PluginChrome::maxScale;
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

        /** Runs offline analysis synchronously on the current region (used by headless QA and tests). */
        void analyzeSynchronouslyForPreview();

        // Pure formatting helpers (callable in headless tests)
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatDbSigned (float db, bool withUnit = true);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Interactive & verification API
        void setMode (bool realTime);
        [[nodiscard]] bool isRealTimeMode() const noexcept { return realTimeMode; }

        void setLinkRange (bool linked);
        [[nodiscard]] bool isLinkRangeEnabled() const noexcept { return linkRange; }

        void setHold (bool hold);
        [[nodiscard]] bool isHoldEnabled() const noexcept { return holdDisplay; }

        void setTraceVisible (int traceIndex, bool visible);
        [[nodiscard]] bool isTraceVisible (int traceIndex) const noexcept;

        void setDestination (int destIndex); // 0 = Rider gain lane, 1 = Channel volume
        [[nodiscard]] int selectedDestination() const noexcept { return commitDestination; }

        void setBackingSelection (int backingBusId); // vocalRiderOffline::backingAutoInstrumental, backingNone, or bus > 0
        [[nodiscard]] int backingSelection() const noexcept { return selectedBackingBus; }

        void setMonitorEnabled (bool on);
        [[nodiscard]] bool isMonitorEnabled() const noexcept { return monitorOn; }

        void setSpeedShortcut (int shortcutIndex); // 0 = Fast (70ms), 1 = Natural (140ms), 2 = Slow (240ms)
        bool triggerAutoTarget();

        void toggleWriteCapture();
        void stopWriteCapture (bool discard);
        [[nodiscard]] bool isWriteCapturing() const noexcept { return writeCapturing; }

        void setPhraseAccepted (int phraseIndex, bool accepted);
        void setPhraseTrimDb (int phraseIndex, float trimDb);
        void resetPhraseTrim (int phraseIndex);
        void setSelectedPhrase (int phraseIndex);
        [[nodiscard]] int selectedPhrase() const noexcept { return selectedPhraseIndex; }
        [[nodiscard]] int phraseCount() const noexcept { return static_cast<int> (analysis.phrases.size()); }
        [[nodiscard]] const dsp::vocalRider::AnalysisResult& currentAnalysis() const noexcept { return analysis; }

        void togglePreview (bool on);
        [[nodiscard]] bool isPreviewOn() const noexcept { return previewOn; }

        void applyAcceptedPhrases (std::optional<model::vocalRider::CommitConflictPolicy> directPolicy = std::nullopt);
        void cancelDraft();

        void showHelp();
        void setHelpOverlayOpen (bool open);
        [[nodiscard]] bool isHelpOverlayOpen() const noexcept;

        void setPhraseListOpen (bool open);
        [[nodiscard]] bool isPhraseListOpen() const noexcept;

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;

        // PluginChrome forwarding & test helpers
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        // Deterministic headless visual QA injection (never fabricates audio during normal runtime)
        void injectTelemetryForPreview (const dsp::vocalRider::Telemetry& t,
                                        const std::vector<dsp::vocalRider::HistoryPoint>& history,
                                        double displayTimeSec);
        void injectAnalysisForPreview (dsp::vocalRider::AnalysisResult result,
                                       double cursorTimeSec,
                                       bool enterDraftStage = true,
                                       bool previewActive = true);
        void clearPreviewInjection();
        void triggerTimerTickForTest();
        [[nodiscard]] const juce::String& lastStatusMessage() const noexcept { return statusMessage; }

    private:
        struct BodyGeometry
        {
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;
            float ox = 0.0f;
            float oy = 0.0f;

            [[nodiscard]] float px (float lx) const noexcept { return ox + lx * sx; }
            [[nodiscard]] float py (float ly) const noexcept { return oy + ly * sy; }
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

        struct KnobLookAndFeel;
        struct ActionButton;
        struct MenuPillButton;
        struct LegendToggleButton;
        struct ReadoutButton;
        struct HelpOverlay;
        struct PhraseListOverlay;
        struct ConflictOverlay;

        struct PhraseNodeHit { int index = -1; juce::Point<float> centre; float radius = 8.0f; };
        struct PhrasePillHit { int index = -1; juce::Rectangle<float> bounds; };

        enum class DragTarget
        {
            none,
            limitMaxUp,
            limitMaxDown,
            phraseNode,
            riderFader,
            outputFader
        };

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void refreshBackingChoices();
        void refreshSidechainChoices();
        void startOfflineAnalysis();
        void cancelOfflineAnalysis();
        void rebuildCurveAndSyncPreview();
        void performCommit (model::vocalRider::CommitConflictPolicy policy);
        void hideChromeSidechainBox();
        void updateToolbarVisibility();
        void dismissInlineEditors();
        void openSingleParamEditor (int paramIndex, juce::Component* anchor = nullptr);
        void openBackingMenu (juce::Component& anchor);
        void openDestinationMenu (juce::Component& anchor);
        void openRiderManualPrompt();
        void initializeToDefaultPreset();
        void rebuildStaticGraphCache (const BodyGeometry& bg);

        [[nodiscard]] BodyGeometry computeBodyGeometry() const noexcept;
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelLabelText() const;
        [[nodiscard]] float readParam (int paramIndex) const;
        void writeParam (int paramIndex, float value, bool checkpoint);
        void writeLimitPair (bool fromUp, float value, bool checkpoint);
        [[nodiscard]] dsp::vocalRider::Settings currentSettings() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, int paramIndex);
        [[nodiscard]] bool hasCommittedRiderLane() const;
        [[nodiscard]] bool isManualRiderEditable() const;
        [[nodiscard]] float currentGraphSpanDb() const noexcept;
        [[nodiscard]] float gainDbToPlotY (float db, const BodyGeometry& bg, float spanDb) const noexcept;
        [[nodiscard]] float levelDbToPlotY (float db, const BodyGeometry& bg) const noexcept;
        [[nodiscard]] float activeRiderDisplayGainDb() const noexcept;

        // 100% Look-token semantic color helpers (no hardcoded color literals)
        [[nodiscard]] juce::Colour cyanColour() const noexcept;
        [[nodiscard]] juce::Colour violetColour() const noexcept;
        [[nodiscard]] juce::Colour mintColour() const noexcept;
        [[nodiscard]] juce::Colour amberColour() const noexcept;
        [[nodiscard]] juce::Colour cardHairlineColour() const noexcept;
        [[nodiscard]] juce::Colour controlStrokeColour() const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour readableValueColour (juce::Colour base) const noexcept;

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        // Toolbar buttons (persistent tabs + mode-specific controls)
        std::unique_ptr<ActionButton> writtenTabBtn;
        std::unique_ptr<ActionButton> realTimeTabBtn;
        std::unique_ptr<MenuPillButton> referenceMenuBtn;

        // Written Curve mode toolbar controls
        std::unique_ptr<ActionButton> analyzeBtn;
        std::unique_ptr<ActionButton> previewBtn;
        std::unique_ptr<MenuPillButton> destinationMenuBtn;
        std::unique_ptr<ActionButton> applyBtn;
        std::unique_ptr<ActionButton> cancelDraftBtn;

        // Real-Time Ride mode toolbar controls
        std::array<std::unique_ptr<ActionButton>, 3> speedBtns;
        std::unique_ptr<ActionButton> autoTargetRtBtn;
        std::unique_ptr<ActionButton> writeCaptureBtn;

        // Graph header controls
        std::array<std::unique_ptr<LegendToggleButton>, 3> traceBtns; // Input, Output, Ride
        std::unique_ptr<ActionButton> linkRangeBtn;
        std::unique_ptr<ActionButton> autoTargetWrittenBtn;
        std::unique_ptr<ActionButton> holdBtn;

        // Footer custom controls (cleanly positioned between PluginChrome Controls and Zoom)
        std::unique_ptr<ActionButton> initBtn;
        std::unique_ptr<ActionButton> helpBtn;
        std::unique_ptr<ActionButton> phrasesBtn;
        std::unique_ptr<ActionButton> breathGuardBtn;
        std::unique_ptr<ActionButton> monitorBtn;

        // 7 rotary knobs (Target, Max up, Max down, Vocal sense, Music sense, Speed, Pause hold)
        static constexpr std::array<int, numKnobs> kKnobParamIndices {{
            dsp::vocalRider::targetIndex,
            dsp::vocalRider::maxUpIndex,
            dsp::vocalRider::maxDownIndex,
            dsp::vocalRider::sensitivityIndex,
            dsp::vocalRider::musicSenseIndex,
            dsp::vocalRider::smoothingIndex,
            dsp::vocalRider::pauseThreshIndex
        }};
        std::array<ui::Knob, numKnobs> knobs {{
            ui::Knob { -18.0,  12.0,   0.0, ui::colour::accent },
            ui::Knob {   0.0,  12.0,   3.0, ui::colour::band2 },
            ui::Knob {   0.0,  12.0,   3.0, ui::colour::band2 },
            ui::Knob {   0.0, 100.0,  65.0, ui::colour::band4 },
            ui::Knob {   0.0, 100.0, 100.0, ui::colour::band4 },
            ui::Knob {  20.0, 500.0, 140.0, ui::colour::success },
            ui::Knob { -60.0, -24.0, -42.0, ui::colour::success }
        }};
        std::array<std::unique_ptr<ReadoutButton>, numKnobs> readouts;

        // Non-modal in-editor overlays (zero native X11 DialogWindows!)
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<PhraseListOverlay> phraseListOverlay;
        std::unique_ptr<ConflictOverlay> conflictOverlay;
        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditorParam = -1;

        // Cached parameter values (indices 0..10)
        std::array<float, numParams> cachedParams {{
            0.0f, 0.0f, 0.0f, 3.0f, 3.0f, 65.0f, 140.0f, -42.0f, 1.0f, 0.0f, 100.0f
        }};

        // Mode, workflow & interaction state
        bool bypassed = false;
        bool realTimeMode = false;
        bool draftStage = false;
        bool previewOn = false;
        bool analyzing = false;
        bool monitorOn = true;
        bool linkRange = false;
        bool holdDisplay = false;
        bool writeCapturing = false;
        std::array<bool, 3> traceVisible {{ true, true, true }};
        int selectedBackingBus = vocalRiderOffline::backingAutoInstrumental;
        int commitDestination = 0; // 0 = Rider gain lane, 1 = Channel volume
        int selectedPhraseIndex = -1;
        double regionStartBeat = 0.0;
        double regionEndBeat = 16.0;
        double displayCursorSec = 0.0;
        bool hasInjectedPreview = false;
        juce::String statusMessage;
        juce::String lastLoadedPresetName;

        // Live telemetry & lock-free history
        dsp::vocalRider::Telemetry tel;
        std::vector<dsp::vocalRider::HistoryPoint> liveHistory;
        std::vector<dsp::vocalRider::HistoryPoint> heldHistory;
        std::vector<dsp::vocalRider::HistoryPoint> writeCaptureBuffer;
        std::uint64_t lastHistorySeq = 0;
        dsp::vocalRider::Telemetry heldTel;
        double heldCursorSec = 0.0;

        // Offline analysis draft
        dsp::vocalRider::AnalysisResult analysis;
        std::vector<dsp::vocalRider::GainPoint> currentCurve;

        // Interactive hit caches (rebuilt on paint)
        juce::Rectangle<float> upperLimitPillRect;
        juce::Rectangle<float> lowerLimitPillRect;
        juce::Rectangle<float> riderFaderRect;
        juce::Rectangle<float> outputFaderRect;
        juce::Rectangle<float> riderReadoutRect;
        juce::Rectangle<float> outputReadoutRect;
        std::vector<PhraseNodeHit> phraseNodeHits;
        std::vector<PhrasePillHit> phrasePillHits;

        // Active mouse drag state
        DragTarget activeDrag = DragTarget::none;
        int dragPhraseIndex = -1;
        float dragStartY = 0.0f;
        float dragStartValue = 0.0f;
        bool dragMoved = false;
        bool dragGestureOpen = false;
        std::string dragGestureParam;

        // Async worker state
        std::atomic<bool> cancelFlag { false };
        std::atomic<std::uint64_t> analysisRev { 0 };
        std::thread worker;

        // Reduced motion & static path cache
        std::optional<bool> reducedMotionOverride;
        int cachedGridW = 0;
        int cachedGridH = 0;
        juce::Path cachedMajorVGrid;
        juce::Path cachedMinorVGrid;
        juce::Path cachedHGrid;
        juce::Path cachedZeroLine;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrVocalRiderView)
    };
}
