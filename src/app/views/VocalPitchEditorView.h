#pragma once

#include "ViewUtils.h"

#include <ms/dsp/VocalPitchEditor.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace ms::app
{
    /** Mr Vocal PitchTune v5.1 Note Editor & Hybrid Audition view.
        Hosts cleanly either as a foreground child layer inside the originating MrAutoPitchView
        (same window peer, sharing the 960x680 v5.1 header & footer) OR as a standalone
        clip-only window opened from Arrangement / Audio Editor.
        Operates non-destructively on a single audio clip's immutable raw source file with:
          - Clean light neutral full-phrase Fit piano roll & organic Detail envelopes
          - Sparse human-readable time ruler (>= 65 logical px spacing)
          - Tools: Select, Pitch, Time, Curve, Split, Hand + Fit / Detail / Zoom
          - Selection strip: Snap, Join, Protect, Reset, More..., Original / Edited / Edited + Live, Play
          - 8 rotary knobs (6 per-note + 2 clip-global Sibilance & Breath trims; zero linear sliders)
          - Off-audio-thread cancellable analysis & rendering, local draft undo/redo, Audio-to-MIDI,
            Harmony Builder, and original take recovery. */
    class VocalPitchEditorView final : public juce::Component,
                                       private Studio::Listener,
                                       private juce::Timer
    {
    public:
        static constexpr int defaultWidth  = 960;
        static constexpr int defaultHeight = 680;
        static constexpr int bodyWidth     = 960;
        static constexpr int bodyHeight    = 581; // y = 58 .. 639 inside 960x680 shell
        static constexpr int minWidth      = 720;
        static constexpr int minHeight     = 510;

        enum class Tool { select = 0, pitch, time, curve, split, hand };
        enum class AuditionMode { original = 0, edited, editedPlusLive };

        VocalPitchEditorView (Studio& studio,
                              model::Id clipId,
                              model::Id preferredLiveEffectId = model::invalidId,
                              bool embeddedInLive = false);
        ~VocalPitchEditorView() override;

        /** Opens (or focuses) the standalone Note Editor window for `clipId` (clip-only entry).
            If `clipId` is a comp piece, offers an owner-safe reversible detach flow. */
        static void open (Studio& studio,
                          model::Id clipId,
                          model::Id preferredLiveEffectId = model::invalidId,
                          const juce::Component* anchor = nullptr,
                          std::function<void (model::Id effectId)> onOpenLive = {});
        /** Closes any standalone Note Editor window (called on song switch or app shutdown). */
        static void closeWindow();
        /** Returns true if a standalone PitchTuneWindow is currently open. */
        [[nodiscard]] static bool isStandaloneWindowOpen() noexcept;
        /** Returns the currently open standalone VocalPitchEditorView, or nullptr. */
        [[nodiscard]] static VocalPitchEditorView* activeStandaloneView() noexcept;

        /** Callback invoked when the user clicks "< Live" or presses Esc to return to Live. */
        std::function<void (model::Id effectId)> onOpenLiveEffect;
        /** Callback invoked when embedded mode asks its owner MrAutoPitchView to close/return to Live. */
        std::function<void (bool restoreFocusToButton)> onRequestReturnToLive;
        /** Callback invoked when embedded mode state changes (so parent footer/undo can repaint). */
        std::function<void()> onEditorStateChanged;

        /** Runs synchronous analysis directly on the calling thread (used by previews/tests). */
        void analyzeSynchronouslyForPreview();
        /** Re-activates this editor for the same clip (preserves selection, zoom, and draft). */
        void reactivateForSameClip();
        /** Suspends audition override when returning to Live while keeping draft state warm. */
        void suspendAudition();

        // Public programmatic API (used by parent shell Controls drawer, keyboard shortcuts, and tests)
        [[nodiscard]] model::Id targetClipId() const noexcept { return clipId; }
        [[nodiscard]] bool isEmbeddedMode() const noexcept { return embeddedMode; }
        [[nodiscard]] Tool currentTool() const noexcept { return activeTool; }
        void setTool (Tool t);
        [[nodiscard]] AuditionMode currentAuditionMode() const noexcept { return auditionMode; }
        void applyAuditionMode (AuditionMode mode);

        void fitFullPhrase();
        void zoomToDetail();
        void zoomByFactor (double multiplier, std::optional<double> anchorSec = std::nullopt);
        [[nodiscard]] bool isDetailZoomed() const noexcept;
        [[nodiscard]] double visibleStartSec() const noexcept { return viewStartSec; }
        [[nodiscard]] double visibleSpanSec() const noexcept { return viewSpanSec; }

        [[nodiscard]] int noteCount() const noexcept { return static_cast<int> (draftNotes.size()); }
        [[nodiscard]] int selectedNoteIndex() const noexcept { return selectedNoteIdx; }
        void selectNote (int idx);
        [[nodiscard]] const model::PitchTuneNote* selectedNote() const noexcept;
        [[nodiscard]] const dsp::VocalAnalysisResult& currentAnalysis() const noexcept { return analysis; }

        void snapSelectedToScale (bool selectedOnly = true);
        bool splitNoteAt (int noteIdx, double timeSec);
        bool joinSelectedWithNext();
        void toggleProtectSelected();
        void resetSelectedNote();
        void clearSelectedCurve();
        void toggleSelectedFormantPreserve();
        void revertToOriginal();

        /** Commits a rotary knob value by index (0..5 note knobs, 6 sibilance, 7 breath). */
        bool setKnobValueByIndex (int knobIdx, double value, bool recordUndo = true, bool triggerRender = true);
        [[nodiscard]] double knobValueByIndex (int knobIdx) const noexcept;
        [[nodiscard]] juce::String formatKnobValue (int knobIdx, double value) const;
        [[nodiscard]] bool commitKnobText (int knobIdx, const juce::String& text);
        [[nodiscard]] static const char* knobLabel (int knobIdx) noexcept;
        [[nodiscard]] static const char* knobScopeLabel (int knobIdx) noexcept;

        /** Local Note Editor draft undo/redo (one drag = one undo step). */
        bool undoDraft();
        bool redoDraft();
        [[nodiscard]] bool canUndoDraft() const noexcept { return ! draftUndoStack.empty(); }
        [[nodiscard]] bool canRedoDraft() const noexcept { return ! draftRedoStack.empty(); }

        /** Owner-contained overlays ("More..." menu, Comp Detach confirmation). */
        void setMoreOverlayOpen (bool open);
        [[nodiscard]] bool isMoreOverlayOpen() const noexcept;
        /** Handles Esc priority: cancel active drag -> close inline edit/overlay -> return to Live. */
        bool handleEscapeKey();

        /** Pure time tick interval selector guaranteeing ticks are >= 65 logical px apart. */
        [[nodiscard]] static double chooseSparseTimeStep (double spanSec, float logicalWidthPx) noexcept;
        /** Focuses the pitch sheet for keyboard navigation. */
        void focusPitchSheet();

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct RotaryKnobControl;
        struct ActionHitButton;
        struct MoreOverlay;
        struct ControlsOverlay;

        enum class DragMode { none, pitch, moveTime, leftEdge, rightEdge, curve, pan };

        struct KeyContext
        {
            bool followingSongKey = true;
            bool songKeyAssigned = false;
            model::scale::SongKey spellingKey { 0, model::scale::Mode::major };
            int tonic = 0;
            std::uint16_t mask = 0x0FFFu;
            juce::String badgeText;
        };

        struct DraftSnapshot
        {
            std::vector<model::PitchTuneNote> notes;
            std::vector<std::pair<double, double>> protectedSpans;
            float sibilanceTrimDb = 0.0f;
            float breathTrimDb = 0.0f;
            int selectedIdx = -1;
        };

        struct GridTransform
        {
            juce::Rectangle<float> sheet;
            juce::Rectangle<float> ruler;
            juce::Rectangle<float> piano;
            juce::Rectangle<float> plot;
            double startSec = 0.0;
            double spanSec = 4.0;
            int hiMidi = 76;
            int numRows = 20;
            float rowH = 14.0f;
            double refShiftSemis = 0.0;

            [[nodiscard]] float secToX (double sec) const noexcept
            {
                return plot.getX() + static_cast<float> ((sec - startSec) / std::max (0.05, spanSec)) * plot.getWidth();
            }
            [[nodiscard]] double xToSec (float x) const noexcept
            {
                const double u = static_cast<double> (x - plot.getX()) / static_cast<double> (std::max (1.0f, plot.getWidth()));
                return std::max (0.0, startSec + u * spanSec);
            }
            [[nodiscard]] float midiToY (float midi) const noexcept
            {
                const float refAdjusted = midi - static_cast<float> (refShiftSemis);
                return plot.getY() + (static_cast<float> (hiMidi) - refAdjusted + 0.5f) * rowH;
            }
            [[nodiscard]] float yToMidi (float y) const noexcept
            {
                return static_cast<float> (hiMidi) + 0.5f + static_cast<float> (refShiftSemis)
                       - (y - plot.getY()) / std::max (1.0f, rowH);
            }
        };

        void projectChanged() override;
        void transportChanged() override { repaint(); }
        void timerCallback() override;

        [[nodiscard]] float layoutScale() const noexcept;
        [[nodiscard]] float layoutOriginX() const noexcept;
        [[nodiscard]] float layoutOriginY() const noexcept;
        [[nodiscard]] juce::Rectangle<float> logicalToLocal (float lx, float ly, float lw, float lh) const noexcept;
        [[nodiscard]] GridTransform computeGridTransform() const noexcept;
        [[nodiscard]] const GridTransform& activeTransform() const noexcept;

        [[nodiscard]] const model::Clip* findClip (const model::Track** ownerTrackOut = nullptr) const;
        [[nodiscard]] model::Id resolveLinkedLiveEffect (int* channelOut = nullptr) const;
        [[nodiscard]] double resolveLinkedRefHz() const noexcept;
        [[nodiscard]] KeyContext resolveKeyContext() const;
        [[nodiscard]] juce::String spellPitch (float midi, model::scale::SongKey spellingKey, bool includeOctave = true) const;
        [[nodiscard]] juce::File rawSourceFile() const;
        [[nodiscard]] double clipDurationSec() const noexcept;

        void syncFromClip();
        void refreshControls();
        void pushUndoSnapshot();
        void startAnalysis (bool forceRecompute = false);
        void cancelWorkers();
        void scheduleRenderFromDraft();
        void addLiveInsertToTrackChannel();
        void exportAudioToMidi (bool toFile, bool includeBend);
        void applySuggestedKeyToSongInfo();
        void triggerReturnToLive();
        [[nodiscard]] int hitTestNote (juce::Point<float> pos, DragMode* edgeOut = nullptr) const noexcept;
        [[nodiscard]] float evaluateEditedMidiAt (const model::PitchTuneNote& n, double sourceSec, float rawMidi) const noexcept;
        void drawPitchSheet (juce::Graphics& g, float s) const;
        void drawStandaloneChrome (juce::Graphics& g, float s) const;
        void seekPlayheadToFileSec (double fileSec);

        Studio& studio;
        model::Id clipId = model::invalidId;
        model::Id preferredLiveId = model::invalidId;
        int songGenAtOpen = 0;
        bool embeddedMode = false;

        Tool activeTool = Tool::select;
        AuditionMode auditionMode = AuditionMode::editedPlusLive;

        dsp::VocalAnalysisResult analysis;
        dsp::SuggestedVocalKey suggestedKey;
        std::vector<model::PitchTuneNote> draftNotes;
        std::vector<std::pair<double, double>> draftProtectedSpans;
        float draftSibilanceTrimDb = 0.0f;
        float draftBreathTrimDb = 0.0f;
        int selectedNoteIdx = -1;
        std::uint64_t nextRevision = 1;

        std::vector<DraftSnapshot> draftUndoStack;
        std::vector<DraftSnapshot> draftRedoStack;

        // Viewport state
        double viewStartSec = 0.0;
        double viewSpanSec = 4.0;
        bool detailZoomActive = false;

        // Drag interaction state (with frozen canvas transform during gestures)
        DragMode dragMode = DragMode::none;
        int dragNoteIdx = -1;
        juce::Point<float> dragStartPos;
        double dragStartSec = 0.0;
        double dragOrigViewStart = 0.0;
        model::PitchTuneNote dragOrigNote;
        bool dragMoved = false;
        bool dragHasLastCurvePt = false;
        double dragLastCurveTime = 0.0;
        float dragLastCurveMidi = 60.0f;
        GridTransform frozenTransform;
        mutable GridTransform cachedTransform;

        // Background worker management
        std::shared_ptr<std::atomic<bool>> aliveFlag = std::make_shared<std::atomic<bool>> (true);
        std::shared_ptr<std::atomic<bool>> cancelFlag = std::make_shared<std::atomic<bool>> (false);
        std::atomic<bool> analyzing { false };
        std::atomic<bool> rendering { false };
        juce::String statusLabelText { "Ready" };
        std::unique_ptr<juce::Thread> workerThread;
        std::unique_ptr<juce::FileChooser> midiFileChooser;

        // Interactive hit buttons (painted cleanly in v5.1 style)
        std::unique_ptr<ActionHitButton> liveBackBtn;
        std::array<std::unique_ptr<ActionHitButton>, 6> toolBtns;
        std::unique_ptr<ActionHitButton> fitBtn;
        std::unique_ptr<ActionHitButton> detailBtn;
        std::unique_ptr<ActionHitButton> zoomOutBtn;
        std::unique_ptr<ActionHitButton> zoomInBtn;
        std::unique_ptr<ActionHitButton> analyzeBtn;

        std::unique_ptr<ActionHitButton> snapBtn;
        std::unique_ptr<ActionHitButton> joinBtn;
        std::unique_ptr<ActionHitButton> protectBtn;
        std::unique_ptr<ActionHitButton> resetBtn;
        std::unique_ptr<ActionHitButton> moreBtn;
        std::array<std::unique_ptr<ActionHitButton>, 3> auditionBtns;
        std::unique_ptr<ActionHitButton> playBtn;

        // Standalone-only footer controls
        std::unique_ptr<ActionHitButton> standaloneControlsBtn;
        std::unique_ptr<ActionHitButton> standaloneUndoBtn;
        std::unique_ptr<ActionHitButton> standaloneRedoBtn;

        // 8 Rotary knobs (6 per-note + 2 clip-global trims; zero linear sliders)
        std::array<std::unique_ptr<RotaryKnobControl>, 8> knobs;

        // Owner-contained non-modal overlays
        std::unique_ptr<MoreOverlay> moreOverlay;
        std::unique_ptr<ControlsOverlay> controlsOverlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalPitchEditorView)
    };
}
