#pragma once

#include <ms/core/Result.h>
#include <ms/dsp/VocalPitchEditor.h>
#include <ms/model/Project.h>
#include <ms/model/VocalHarmony.h>

#include <juce_core/juce_core.h>

#include <atomic>
#include <vector>

/** F03 · Harmony Builder Service (ADR-0154):
    Reuses the existing PitchTune analysis & PSOLA/formant renderer (VocalPitchEditor.h)
    without creating a second pitch corrector.
    - Extracts lead notes from accepted PitchTune edits (when present) or fresh VocalPitchEditor analysis
    - Step 1: Generates editable MIDI guide patterns/tracks for audition & Piano Roll editing
    - Step 2: Renders deterministic, repeatable 32-bit float backing vocal WAV tracks (1..8 voices)
              with per-voice gain, pan, formant shift, deterministic timing variation/offset, and independent mute/solo,
              preserving the original lead clip and accepted PitchTune edits 100% intact. */
namespace ms::app::vocalHarmonyService
{
    /** Analyzes `clip`'s vocal audio using the shared ms::dsp::analyzeVocalMono engine. */
    [[nodiscard]] core::Result analyzeLeadClip (const model::Clip& clip,
                                                dsp::VocalAnalysisResult& outAnalysis,
                                                const std::atomic<bool>* cancel = nullptr);

    /** Builds LeadNoteInput list from accepted PitchTune edits (when present) or raw analysis,
        explicitly tagging unvoiced/sibilant/silent spans as isVoiced=false. */
    [[nodiscard]] std::vector<model::vocalHarmony::LeadNoteInput> extractLeadNotes (
        const model::Clip& clip,
        const dsp::VocalAnalysisResult& analysis);

    struct MidiGuideResult
    {
        core::Result status = core::Result::success();
        std::vector<model::Id> createdTrackIds;
        std::vector<model::Id> createdPatternIds;
        std::vector<model::Id> createdInstrumentIds;
        int totalNotesWritten = 0;
    };

    /** Creates editable MIDI guide tracks/patterns for each enabled voice in `plan` (respecting mute,
        pan, and gain) so the user can audition and edit harmony notes before rendering audio tracks. */
    [[nodiscard]] MidiGuideResult createHarmonyMidiGuides (model::Project& project,
                                                           model::Id leadClipId,
                                                           const model::vocalHarmony::HarmonyPlan& plan);

    struct AudioRenderResult
    {
        core::Result status = core::Result::success();
        std::vector<model::Id> createdTrackIds;
        std::vector<model::Id> createdClipIds;
        std::vector<int> createdMixerChannels;
        std::vector<juce::File> renderedFiles;
    };

    /** Renders separate backing vocal audio tracks (one 32-bit float WAV + track + mixer channel per
        enabled voice) using the shared VocalPitchEditor PSOLA/formant renderer. Leaves the lead clip
        and any accepted PitchTune edits untouched. Deterministic for repeatable exports. */
    [[nodiscard]] AudioRenderResult renderHarmonyAudioTracks (model::Project& project,
                                                              model::Id leadClipId,
                                                              const model::vocalHarmony::HarmonyPlan& plan,
                                                              const dsp::VocalAnalysisResult& analysis,
                                                              const juce::File& outputFolder,
                                                              const std::atomic<bool>* cancel = nullptr);
}
