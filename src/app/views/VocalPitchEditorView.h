#pragma once

#include "ViewUtils.h"

#include <ms/dsp/VocalPitchEditor.h>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Expandable, resizable Note Editor & Hybrid Audition window for Mr Vocal PitchTune
        (ADR-0150, Stage B). Operates non-destructively on a single audio clip's immutable raw
        source file, follows the linked Live PitchTune insert (or Song Info directly when none
        exists) for scale guides and future snap actions without mutating existing note edits,
        and provides isolated Original / Edited / Edited + Live auditioning. */
    class VocalPitchEditorView final : public juce::Component,
                                       private Studio::Listener,
                                       private juce::Timer
    {
    public:
        static constexpr int defaultWidth  = 1040;
        static constexpr int defaultHeight = 620;
        static constexpr int minWidth      = 760;
        static constexpr int minHeight     = 480;

        enum class Tool { select, split, curve, protect };
        enum class AuditionMode { original, edited, editedPlusLive };

        VocalPitchEditorView (Studio& studio, model::Id clipId, model::Id preferredLiveEffectId = model::invalidId);
        ~VocalPitchEditorView() override;

        /** Opens (or focuses) the floating Note Editor window for `clipId`. If `clipId` is a comp
            piece, offers to create a reversible independent copy on a new track first. */
        static void open (Studio& studio, model::Id clipId, model::Id preferredLiveEffectId = model::invalidId,
                          const juce::Component* anchor = nullptr,
                          std::function<void (model::Id effectId)> onOpenLive = {});
        /** Closes any open Note Editor window (called on song switch or app shutdown). */
        static void closeWindow();

        /** Callback invoked when the user clicks the "Live" mode switcher to open/focus a Live insert. */
        std::function<void (model::Id effectId)> onOpenLiveEffect;

        /** Runs synchronous analysis directly on the calling thread (used by screenshots/tests). */
        void analyzeSynchronouslyForPreview();

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct KeyContext
        {
            bool followingSongKey = true;
            bool songKeyAssigned = false;
            model::scale::SongKey spellingKey { 0, model::scale::Mode::major };
            int tonic = 0;
            std::uint16_t mask = 0x0FFFu;
            juce::String badgeText;
        };

        void projectChanged() override;
        void transportChanged() override { repaint(); }
        void timerCallback() override;

        [[nodiscard]] const model::Clip* findClip (const model::Track** ownerTrackOut = nullptr) const;
        [[nodiscard]] model::Id resolveLinkedLiveEffect (int* channelOut = nullptr) const;
        [[nodiscard]] KeyContext resolveKeyContext() const;
        [[nodiscard]] juce::String formatMidiPitch (float midi, model::scale::SongKey spellingKey) const;
        [[nodiscard]] juce::File rawSourceFile() const;

        void syncFromClip();
        void refreshHeaderAndInspector();
        void applyAuditionMode (AuditionMode mode);
        void startAnalysis (bool forceRecompute = false);
        void cancelWorkers();
        void scheduleRenderFromDraft();
        void snapNotesToCurrentScale (bool selectedOnly);
        void joinSelectedWithNext();
        void resetSelectedNote();
        void revertToOriginal();
        void addLiveInsertToTrackChannel();

        // Geometry helpers
        [[nodiscard]] juce::Rectangle<int> headerArea() const;
        [[nodiscard]] juce::Rectangle<int> toolbarArea() const;
        [[nodiscard]] juce::Rectangle<int> bottomBarArea() const;
        [[nodiscard]] juce::Rectangle<int> inspectorArea() const;
        [[nodiscard]] juce::Rectangle<int> pianoRulerArea() const;
        [[nodiscard]] juce::Rectangle<int> timeRulerArea() const;
        [[nodiscard]] juce::Rectangle<int> gridArea() const;

        [[nodiscard]] float secToX (double sec) const noexcept;
        [[nodiscard]] double xToSec (float x) const noexcept;
        [[nodiscard]] float midiToY (float midi) const noexcept;
        [[nodiscard]] float yToMidi (float y) const noexcept;
        [[nodiscard]] int hitTestNote (juce::Point<float> pos) const noexcept;

        Studio& studio;
        model::Id clipId = model::invalidId;
        model::Id preferredLiveId = model::invalidId;
        int songGenAtOpen = 0;

        Tool activeTool = Tool::select;
        AuditionMode auditionMode = AuditionMode::editedPlusLive;

        // Current immutable analysis & working editable draft notes
        dsp::VocalAnalysisResult analysis;
        std::vector<model::PitchTuneNote> draftNotes;
        std::vector<std::pair<double, double>> draftProtectedSpans;
        int selectedNoteIdx = -1;
        std::uint64_t nextRevision = 1;

        // Viewport state (time in seconds of source file, pitch in MIDI notes)
        double viewStartSec = 0.0;
        double viewSpanSec = 4.0;
        float viewTopMidi = 76.0f;       // E5
        float viewSpanSemis = 26.0f;     // ~2 octaves visible

        // Drag interaction state
        bool draggingNote = false;
        int dragNoteIdx = -1;
        float dragStartY = 0.0f;
        float dragOrigCenterCents = 0.0f;

        // Background worker management
        std::shared_ptr<std::atomic<bool>> aliveFlag = std::make_shared<std::atomic<bool>> (true);
        std::shared_ptr<std::atomic<bool>> cancelFlag = std::make_shared<std::atomic<bool>> (false);
        std::atomic<bool> analyzing { false };
        std::atomic<bool> rendering { false };
        juce::String statusLabelText { "Ready" };
        std::unique_ptr<juce::Thread> workerThread;

        // Header controls
        juce::TextButton liveTabBtn { "Live" }, editorTabBtn { "Note Editor" };
        juce::TextButton analyzeBtn { "Analyze" }, addLiveBtn { "+ Add Live" };

        // Toolbar controls
        juce::TextButton selectToolBtn { "Select" }, splitToolBtn { "Split" },
                         curveToolBtn { "Curve" }, lockToolBtn { "Protect" };
        juce::TextButton snapBtn { "Snap to Scale" }, joinBtn { "Join" },
                         resetNoteBtn { "Reset Note" }, revertBtn { "Revert Original" };

        // Inspector controls
        juce::Slider centerSlider, driftSlider, vibratoSlider;
        juce::Label centerValLabel, driftValLabel, vibratoValLabel;
        juce::TextButton snapOneBtn { "Snap" }, lockNoteBtn { "Protect Note" }, clearCurveBtn { "Clear Curve" };

        // Bottom audition controls
        juce::TextButton playBtn { "Play" };
        juce::TextButton audOrigBtn { "Original" }, audEditedBtn { "Edited" }, audHybridBtn { "Edited + Live" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalPitchEditorView)
    };
}
