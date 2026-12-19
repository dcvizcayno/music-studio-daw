#pragma once

#include "ViewUtils.h"
#include "TabEditor.h"

#include <ms/model/Fretboard.h>
#include <ms/model/Harmony.h>
#include <ms/model/Scales.h>

#include <optional>
#include <vector>

namespace ms::app
{
    /** Interactive Guitar / Bass / Ukulele Fretboard dock view (ADR-0130).
        Built alongside the piano roll and chord/scale theory model:
        - 10 built-in tunings (6/7-string guitar, Drop D, DADGAD, Open G/D, Eb, 4/5-string bass, ukulele) + Capo 0..12
        - Live song-key scale overlay (Notes / Degrees / Off)
        - Synced with the Chord Lane (or manual chord picker) with ranked playable voicings
        - Live 30 Hz playback note visualization mapped ergonomically onto distinct strings
        - Click to play, drag across strings to strum, right-click to build custom grips,
          and step-write or stamp strummed chords directly into the active pattern (1 undo step). */
    class FretboardView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        explicit FretboardView (Studio&);
        ~FretboardView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        /** For headless screenshots & tests: choose tuning, capo, scale overlay, or a manual chord voicing. */
        void setTuningById (const std::string& id);
        void setCapo (int frets);
        void setShowScale (bool on);
        void setManualChord (int rootPitchClass, model::harmony::Quality quality);

        std::function<void (model::Id instrument)> onOpenPluckedEditor;

        /** Neck size (ADR-0201): Small, Medium (default, about 90 px for six strings) or Large.
            A view preference; MainComponent saves it in the app settings. */
        void setNeckSize (model::fretboard::NeckSize);
        [[nodiscard]] model::fretboard::NeckSize neckSize() const noexcept { return neckSizeValue; }
        std::function<void (model::fretboard::NeckSize)> onNeckSizeChanged;

        /** Test hooks: the neck canvas, and how many preview note-ons/offs this view has sent. */
        [[nodiscard]] juce::Component* neckComponent() const noexcept;
        [[nodiscard]] int previewEventCount() const noexcept { return previewEvents; }
        /** Height the neck canvas takes for the current size and tuning. */
        [[nodiscard]] int neckCanvasHeight() const noexcept;
        /** The editable tablature under the neck (ADR-0205). */
        [[nodiscard]] TabEditor* tabEditor() const noexcept { return tab.get(); }
        /** Opens the Print options (Notation, Tablature, Lyrics) and writes a PDF. */
        void showPrintOptions();

    private:
        class NeckCanvas;
        friend class NeckCanvas;

        enum class LabelMode { notes = 0, degrees = 1, off = 2 };

        void visibilityChanged() override;
        void projectChanged() override;
        void selectionChanged() override;
        void transportChanged() override;
        void timerCallback() override;

        void refreshChordAndVoicings();
        void rebuildVoicingChips();
        void auditionNote (int midiKey, bool noteOn, float velocity = 0.85f);
        void releaseAuditionedNotes();
        void strumActiveVoicing (bool downstroke);
        void writeActiveVoicingToPattern (bool downstroke);
        void writeSingleNoteToPattern (int midiKey);
        [[nodiscard]] model::Id targetInstrumentId() const;
        [[nodiscard]] double currentStepBeats() const noexcept;
        [[nodiscard]] double currentStrumMs() const noexcept;
        [[nodiscard]] std::optional<model::fretboard::Voicing> effectiveVoicing() const;
        [[nodiscard]] std::optional<model::scale::SongKey> activeSongKey() const;
        [[nodiscard]] std::vector<model::fretboard::Position> liveSoundingPositions() const;

        Studio& studio;
        int tuningIndex = 0;
        int capo = 0;
        LabelMode labelMode = LabelMode::notes;
        bool showScale = true;
        bool writeMode = false;
        model::fretboard::NeckSize neckSizeValue = model::fretboard::NeckSize::medium;
        int previewEvents = 0;
        double writeCursorBeat = 0.0;

        // Chord & voicing state
        juce::String activeChordTitle;
        int lastSongGeneration = -1;
        std::optional<model::scale::SongKey> lastSongKey;
        int manualRootPc = 0;   // C
        model::harmony::Quality manualQuality = model::harmony::Quality::major;
        std::vector<model::fretboard::Voicing> voicings;
        int selectedVoicingIndex = 0;
        std::optional<model::fretboard::Voicing> customGrip;
        std::vector<int> heldAuditionNotes;

        // Scheduled strum preview notes (note-on / note-off driven by 30 Hz timer)
        struct PendingPreview
        {
            double fireTimeMs = 0.0;
            int midiKey = -1;
            bool noteOn = true;
        };
        std::vector<PendingPreview> pendingPreviews;

        // Top bar controls (to the right of dockTabs)
        juce::ComboBox tuningBox;
        juce::ComboBox capoBox;
        juce::ComboBox labelBox;
        ui::PillToggle scaleToggle { "Scale", ui::colour::accent };
        ui::PillToggle writeToggle { "Write", ui::colour::record };
        juce::ComboBox stepBox;
        juce::ComboBox strumBox;
        juce::ComboBox sizeBox;
        juce::TextButton pluckedButton { "Plucked Strings" };

        // Sub-bar controls (chord selector, voicing chips, strum/write actions)
        juce::ComboBox chordRootBox;
        juce::ComboBox chordQualBox;
        juce::TextButton strumDownButton { "Strum down" };
        juce::TextButton strumUpButton { "Strum up" };
        juce::TextButton writeChordButton { "Write chord" };
        juce::TextButton clearGripButton { "Clear grip" };
        std::vector<std::unique_ptr<juce::TextButton>> voicingButtons;

        std::unique_ptr<NeckCanvas> neck;
        std::unique_ptr<TabEditor> tab;
        model::Id lastContextInstrument = model::invalidId;
        void adoptSavedTabContext();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FretboardView)
    };
}
