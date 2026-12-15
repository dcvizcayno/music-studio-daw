#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ms::dsp
{
    /** Editable phrase boundary on the common song timeline (P3-D02). */
    struct CompPhraseRange
    {
        double fromBeat = 0.0;
        double toBeat = 0.0;
        std::string label;
    };

    /** Immutable mono audio snapshot for one take, aligned to [groupFromBeat, groupToBeat). */
    struct CompTakeSnapshot
    {
        std::uint64_t takeId = 0;
        std::string name;
        std::vector<float> mono;
        bool excluded = false;
    };

    /** Per-take objective audio evidence within a single phrase (P3-D02 / P3-F02). */
    struct CompPhraseMetrics
    {
        std::uint64_t takeId = 0;
        bool validAudio = false;
        bool clipped = false;
        int clippedSamples = 0;
        float peakLinear = 0.0f;
        float rmsLinear = 0.0f;
        float noiseFloorDb = -90.0f;
        float snrDb = 0.0f;
        double onsetOffsetMs = 0.0;
        float joinDiscontinuityDb = 0.0f;
        float voicedFraction = 0.0f;
        bool isExpressiveSlide = false;
        bool isSpokenOrRap = false;
        float pitchInstabilityCents = 0.0f;
        float totalScore = 0.0f;
    };

    /** Comp Assistant recommendation for one phrase, with shared Punch Assistant problem evidence.
        A suggestion alone never mutates the song. */
    struct CompPhraseSuggestion
    {
        CompPhraseRange phrase;
        std::uint64_t currentTakeId = 0;
        std::uint64_t suggestedTakeId = 0;
        bool locked = false;
        bool isTie = false;
        bool needsRetake = false;
        double suggestedPunchFromBeat = 0.0;
        double suggestedPunchToBeat = 0.0;
        std::vector<std::string> reasons;   ///< at most two concrete reasons
        std::vector<CompPhraseMetrics> candidates;
    };

    /** Derives editable phrase ranges across [groupFromBeat, groupToBeat) from the aligned take
        waveforms (splitting on breath/silence valleys, falling back to bar/phrase divisions).
        Pure C++20, runs strictly on immutable snapshots off the audio thread. */
    [[nodiscard]] std::vector<CompPhraseRange> detectCompPhrases (const std::vector<CompTakeSnapshot>& takes,
                                                                  double groupFromBeat, double groupToBeat,
                                                                  double sampleRate, double bpm);

    /** Evaluates clipping, background noise/SNR, timing alignment, join continuity, and reliable-only
        pitch stability (protecting expressive slides and spoken/rap lines) across all non-excluded takes.
        Keeps `currentTakeId` on a tie or when `locked` is true. Flags `needsRetake` and narrows
        `suggestedPunchFromBeat..suggestedPunchToBeat` when every candidate clips or is defective. */
    [[nodiscard]] CompPhraseSuggestion analyzeCompPhrase (const CompPhraseRange& phrase,
                                                          const std::vector<CompTakeSnapshot>& takes,
                                                          std::uint64_t currentTakeId,
                                                          bool locked,
                                                          double groupFromBeat, double groupToBeat,
                                                          double sampleRate, double bpm,
                                                          float leftNeighborRms = -1.0f,
                                                          float rightNeighborRms = -1.0f);
}
