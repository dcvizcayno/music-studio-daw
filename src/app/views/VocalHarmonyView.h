#pragma once

#include "ViewUtils.h"
#include "../VocalHarmonyService.h"

#include <ms/dsp/VocalPitchEditor.h>
#include <ms/model/VocalHarmony.h>

#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace ms::app
{
    /** F03 · Harmony Builder companion window (ADR-0154).
        Accessible from Mr Vocal PitchTune Note Editor, Audio Editor, and Audio Clip menus
        (exposes the shared PitchTune analysis & PSOLA engine without creating a second pitch corrector).
        - Follows Song Info -> Key automatically by default (refreshes on load, edit, mode change, undo/redo)
        - Uses Project::chords chord lane in Chord-follow mode; shows explicit fallback banner (never invents C major)
        - Supports 1..4 voices with independent enable/mute, chord/scale mode, interval, octave, range,
          gain, pan, formant shift, deterministic timing variation, and section/range limiting
        - Step 1: Build editable MIDI guide tracks for audition & Piano Roll editing
        - Step 2: Render separate backing vocal WAV tracks while preserving original lead & PitchTune edits. */
    class VocalHarmonyView final : public juce::Component,
                                   private Studio::Listener
    {
    public:
        static constexpr int defaultWidth  = 960;
        static constexpr int defaultHeight = 660;
        static constexpr int minWidth      = 780;
        static constexpr int minHeight     = 540;

        VocalHarmonyView (Studio& studio, model::Id clipId);
        ~VocalHarmonyView() override;

        static void open (Studio& studio, model::Id clipId, const juce::Component* anchor = nullptr);
        static void closeWindow();

        /** Synchronous analysis & plan build for headless screenshot QA. */
        void analyzeSynchronouslyForPreview();

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        struct VoiceRow
        {
            ui::PillToggle enableBtn { "V1", ui::colour::accent };
            ui::PillToggle muteBtn   { "M",  ui::colour::warning };
            ui::PillToggle soloBtn   { "S",  ui::colour::solo };
            juce::ComboBox modeBox;
            juce::ComboBox intervalBox;
            juce::ComboBox octaveBox;
            juce::ComboBox gainBox;
            juce::ComboBox panBox;
            juce::ComboBox formantBox;
            juce::ComboBox timingBox;
        };

        void projectChanged() override;
        void startAnalysis();
        void cancelWorkers();
        void rebuildPlan();
        void syncRowsFromConfig();
        void readConfigFromRows();
        void buildMidiGuides();
        void renderBackingTracks();

        [[nodiscard]] const model::Clip* findClip() const;

        Studio& studio;
        model::Id clipId = model::invalidId;

        dsp::VocalAnalysisResult analysis;
        std::vector<model::vocalHarmony::LeadNoteInput> leadNotes;
        model::vocalHarmony::BuilderConfig config;
        model::vocalHarmony::HarmonyPlan plan;

        bool analyzing = false;
        bool rendering = false;
        juce::String statusMessage;
        juce::Rectangle<float> previewArea;

        std::atomic<bool> cancelFlag { false };
        std::atomic<std::uint64_t> jobRev { 0 };
        std::thread worker;

        ui::PillToggle followKeyBtn { "Follow Song Info", ui::colour::success };
        juce::ComboBox rangeBox;
        juce::TextButton midiGuidesBtn   { "Build MIDI Guides" };
        juce::TextButton renderTracksBtn { "Render Backing Vocals" };

        std::array<VoiceRow, model::vocalHarmony::maxVoices> rows;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalHarmonyView)
    };
}
