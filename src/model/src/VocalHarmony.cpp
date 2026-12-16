#include <ms/model/VocalHarmony.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace ms::model::vocalHarmony
{
    namespace
    {
        [[nodiscard]] int foldToRange (int midi, int minMidi, int maxMidi) noexcept
        {
            const int lo = std::clamp (std::min (minMidi, maxMidi), 0, 127);
            const int hi = std::clamp (std::max (minMidi, maxMidi), 0, 127);
            if (hi - lo < 12)
                return std::clamp (midi, lo, hi);
            while (midi < lo) midi += 12;
            while (midi > hi) midi -= 12;
            return std::clamp (midi, 0, 127);
        }

        /** Deterministic hash in [-1.0, +1.0] for repeatable micro-timing variation (SYS-03 safe). */
        [[nodiscard]] double deterministicJitter (std::uint32_t seed, int voiceIdx, std::uint64_t noteId, int segIdx) noexcept
        {
            std::uint64_t x = static_cast<std::uint64_t> (seed) ^ (static_cast<std::uint64_t> (voiceIdx + 1) * 0x9e3779b97f4a7c15ULL)
                              ^ (noteId * 0xbf58476d1ce4e5b9ULL) ^ (static_cast<std::uint64_t> (segIdx + 17) * 0x94d049bb133111ebULL);
            x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
            x ^= x >> 27; x *= 0x94d049bb133111ebULL;
            x ^= x >> 31;
            const double u = static_cast<double> (x & 0x00ffffffULL) / static_cast<double> (0x00ffffffULL);
            return u * 2.0 - 1.0;
        }

        /** Explicit chromatic interval fallback when neither Song Info key nor chord is available.
            Never invents C major! */
        [[nodiscard]] int chromaticFallbackStep (Mode mode, int step) noexcept
        {
            if (step == 0)
                return 0;
            const int sign = step > 0 ? 1 : -1;
            const int mag = std::abs (step);
            if (mode == Mode::chordFollow)
            {
                // +1 -> major/minor 3rd (~4/-3 st), +2 -> 5th (7 st), +3 -> octave (12 st)
                static constexpr int up[]   { 0, 4, 7, 12, 16, 19, 24 };
                static constexpr int down[] { 0, 3, 5, 12, 15, 17, 24 };
                const int idx = std::clamp (mag, 0, 6);
                return sign > 0 ? up[idx] : -down[idx];
            }
            // scaleFollow chromatic fallback: 2 steps ~= 3rd (4/-3), 4 steps ~= 5th (7/-7)
            static constexpr int scaleApprox[] { 0, 2, 4, 5, 7, 9, 11, 12 };
            const int idx = std::clamp (mag, 0, 7);
            return sign * scaleApprox[idx];
        }

        /** Finds the `step`-th strictly higher (step > 0) or strictly lower (step < 0) pitch matching `chordPcs`.
            Example: E4 (64) over C major {0,4,7} with step=+1 -> G4 (67).
            Example: E4 (64) over Am {9,0,4} with step=+1 -> A4 (69). */
        [[nodiscard]] int stepChordTone (int baseMidi, const std::vector<int>& chordPcs, int step) noexcept
        {
            if (chordPcs.empty() || step == 0)
                return std::clamp (baseMidi, 0, 127);

            std::array<bool, 12> allowed {};
            for (int pc : chordPcs)
                allowed[((pc % 12) + 12) % 12] = true;

            const int dir = step > 0 ? 1 : -1;
            int remaining = std::abs (step);
            int cur = baseMidi;
            while (remaining > 0)
            {
                cur += dir;
                if (cur < 0 || cur > 127)
                    return std::clamp (baseMidi, 0, 127);
                if (allowed[static_cast<size_t> (cur % 12)])
                    --remaining;
            }
            return cur;
        }

        [[nodiscard]] std::uint8_t rmsToVelocity (float rmsDb) noexcept
        {
            const float norm = std::clamp ((rmsDb + 42.0f) / 36.0f, 0.0f, 1.0f);
            return static_cast<std::uint8_t> (std::clamp (static_cast<int> (std::lround (42.0f + norm * 78.0f)), 32, 124));
        }

        [[nodiscard]] std::string fallbackMessageFor (FallbackKind kind, const std::optional<scale::SongKey>& key)
        {
            switch (kind)
            {
                case FallbackKind::none:
                    return {};
                case FallbackKind::missingSongKey:
                    return "No song key assigned in Song Info: using explicit chromatic intervals (no key invented).";
                case FallbackKind::missingChordUsingScale:
                    return "No chord on chord lane in part of range: using Song Info scale ("
                           + (key ? scale::songKeyName (*key) : std::string ("Chromatic")) + ").";
                case FallbackKind::missingKeyAndChordChromatic:
                    return "No song key and no chord on chord lane: using explicit chromatic intervals (no key invented).";
            }
            return {};
        }
    }

    std::vector<VoiceSpec> defaultVoices()
    {
        return {
            { "High 3rd",  true,  false, Mode::chordFollow,  1, 0, 48, 84, -6.0f, -0.45f,  0.8f, 12.0f },
            { "Low 3rd",   true,  false, Mode::chordFollow, -1, 0, 45, 81, -7.0f,  0.45f, -0.8f, 16.0f },
            { "High 5th",  false, false, Mode::chordFollow,  2, 0, 50, 86, -9.0f, -0.75f,  1.2f, 20.0f },
            { "Octave Up", false, false, Mode::scaleFollow,  0, 1, 52, 88, -10.0f, 0.75f,  1.5f, 18.0f },
        };
    }

    std::vector<VoiceSpec> defaultEightVoices()
    {
        auto v = defaultVoices();
        v.push_back ({ "Low 5th",     false, false, Mode::chordFollow, -2,  0, 42, 78, -9.0f,   0.75f, -1.2f, 22.0f });
        v.push_back ({ "Octave Down", false, false, Mode::scaleFollow,  0, -1, 36, 72, -10.0f, -0.60f, -1.5f, 15.0f });
        v.push_back ({ "Wide 3rd",    false, false, Mode::chordFollow,  1,  0, 48, 84, -8.5f,   0.85f,  0.5f, 24.0f });
        v.push_back ({ "High Choir",  false, false, Mode::chordFollow,  3,  0, 52, 88, -11.0f, -0.85f,  1.8f, 26.0f });
        return v;
    }

    std::optional<ChordSymbol> activeChordAtBeat (const Project& project, double beat) noexcept
    {
        if (project.chords.empty())
            return std::nullopt;

        const ChordSymbol* match = nullptr;
        for (const auto& ch : project.chords)
        {
            const double start = ch.beat;
            const double end = ch.lengthBeats > 0.0 ? (ch.beat + ch.lengthBeats) : 1.0e12;
            if (beat >= start - 1.0e-5 && beat < end - 1.0e-5)
                match = &ch;
        }
        if (match != nullptr)
            return *match;
        return std::nullopt;
    }

    HarmonyPlan buildHarmonyPlan (const Project& project,
                                  double clipStartBeat,
                                  double clipAudioOffsetSec,
                                  const std::vector<LeadNoteInput>& leadNotes,
                                  const BuilderConfig& config)
    {
        HarmonyPlan plan;
        plan.resolvedKey = config.followSongKey ? scale::songKeyOf (project) : config.manualKey;
        plan.keyDisplay = plan.resolvedKey
                              ? scale::songKeyName (*plan.resolvedKey)
                              : "No song key (Chromatic)";

        const bool hasRangeLimit = config.rangeEndBeat > config.rangeStartBeat + 1.0e-5;
        std::set<std::uint64_t> selectedSet (config.selectedNoteIds.begin(), config.selectedNoteIds.end());
        const bool hasSelectionFilter = ! selectedSet.empty();

        const auto voices = config.voices.empty() ? defaultVoices() : config.voices;
        const int voiceCount = std::min (maxVoices, static_cast<int> (voices.size()));
        plan.voices.reserve (static_cast<size_t> (voiceCount));
        for (int v = 0; v < voiceCount; ++v)
            plan.voices.push_back ({ v, voices[static_cast<size_t> (v)], {} });

        const double clipOriginSec = project.secondsAt (clipStartBeat);
        auto secToSongBeat = [&] (double fileSec) -> double
        {
            const double relSec = fileSec - clipAudioOffsetSec;
            return project.beatAt (clipOriginSec + relSec);
        };
        auto songBeatToFileSec = [&] (double beat) -> double
        {
            return clipAudioOffsetSec + (project.secondsAt (beat) - clipOriginSec);
        };

        // Pre-filter lead notes once so skip counters are accurate and independent of voice count
        struct FilteredLead
        {
            LeadNoteInput note;
            double startBeat = 0.0;
            double endBeat = 0.0;
        };
        std::vector<FilteredLead> validLeads;
        validLeads.reserve (leadNotes.size());

        for (const auto& ln : leadNotes)
        {
            if (! ln.isVoiced || ln.rmsDb < -52.0f || ln.endSec <= ln.startSec + 1.0e-4 || ! std::isfinite (ln.midi) || ln.midi <= 0.0f)
            {
                ++plan.skippedUnvoicedCount;
                continue;
            }
            if (ln.confidence < config.minPitchConfidence)
            {
                ++plan.skippedAmbiguousCount;
                continue;
            }
            if (hasSelectionFilter && selectedSet.find (ln.id) == selectedSet.end())
            {
                ++plan.skippedOutOfRangeCount;
                continue;
            }
            const double b0 = secToSongBeat (ln.startSec);
            const double b1 = secToSongBeat (ln.endSec);
            if (hasRangeLimit && (b1 <= config.rangeStartBeat + 1.0e-4 || b0 >= config.rangeEndBeat - 1.0e-4))
            {
                ++plan.skippedOutOfRangeCount;
                continue;
            }
            double clippedB0 = b0, clippedB1 = b1;
            if (hasRangeLimit)
            {
                clippedB0 = std::max (b0, config.rangeStartBeat);
                clippedB1 = std::min (b1, config.rangeEndBeat);
            }
            if (clippedB1 <= clippedB0 + 1.0e-4)
            {
                ++plan.skippedOutOfRangeCount;
                continue;
            }
            validLeads.push_back ({ ln, clippedB0, clippedB1 });
        }

        // Collect all chord-change split beats from project.chords
        std::vector<double> chordBoundaries;
        chordBoundaries.reserve (project.chords.size() * 2);
        for (const auto& ch : project.chords)
        {
            chordBoundaries.push_back (ch.beat);
            if (ch.lengthBeats > 0.0)
                chordBoundaries.push_back (ch.beat + ch.lengthBeats);
        }
        std::sort (chordBoundaries.begin(), chordBoundaries.end());
        chordBoundaries.erase (std::unique (chordBoundaries.begin(), chordBoundaries.end(),
                                            [] (double a, double b) { return std::abs (a - b) < 1.0e-4; }),
                               chordBoundaries.end());

        auto recordFallback = [&] (FallbackKind fk)
        {
            if (fk == FallbackKind::none)
                return;
            // Prioritize more severe fallback for summary banner
            if (static_cast<int> (fk) > static_cast<int> (plan.summaryFallback))
                plan.summaryFallback = fk;
        };

        // Even if there are no notes, explicitly flag missing Song Key when Follow Song Key is enabled
        if (! plan.resolvedKey)
            recordFallback (FallbackKind::missingSongKey);

        for (int v = 0; v < voiceCount; ++v)
        {
            auto& vp = plan.voices[static_cast<size_t> (v)];
            if (! vp.spec.enabled)
                continue;

            for (const auto& fl : validLeads)
            {
                // Split note across chord boundaries when in chordFollow mode so held notes (e.g. E4 over C -> Am)
                // move seamlessly on the chord change (G4 -> A4)!
                std::vector<std::pair<double, double>> segments;
                if (vp.spec.mode == Mode::chordFollow && ! chordBoundaries.empty())
                {
                    double cur = fl.startBeat;
                    for (double b : chordBoundaries)
                    {
                        if (b > cur + 0.02 && b < fl.endBeat - 0.02)
                        {
                            segments.emplace_back (cur, b);
                            cur = b;
                        }
                    }
                    segments.emplace_back (cur, fl.endBeat);
                }
                else
                {
                    segments.emplace_back (fl.startBeat, fl.endBeat);
                }

                const int baseMidi = static_cast<int> (std::lround (fl.note.midi));
                for (size_t segIdx = 0; segIdx < segments.size(); ++segIdx)
                {
                    const double sb = segments[segIdx].first;
                    const double eb = segments[segIdx].second;
                    const double midBeat = 0.5 * (sb + eb);

                    int targetMidi = baseMidi;
                    FallbackKind usedFallback = FallbackKind::none;
                    std::string chordLbl;

                    if (vp.spec.mode == Mode::chordFollow)
                    {
                        const auto chord = activeChordAtBeat (project, midBeat);
                        if (chord && plan.resolvedKey)
                        {
                            const auto pcs = harmony::pitchClasses (*chord, *plan.resolvedKey);
                            chordLbl = harmony::chordName (*chord, *plan.resolvedKey);
                            targetMidi = stepChordTone (baseMidi, pcs, vp.spec.step);
                        }
                        else if (plan.resolvedKey)
                        {
                            // Explicit fallback: chord lane missing here -> diatonic scale-follow
                            usedFallback = FallbackKind::missingChordUsingScale;
                            const int scaleSteps = vp.spec.step * 2; // +1 chord tone ~= diatonic 3rd (+2 steps)
                            targetMidi = scale::stepInKey (baseMidi, *plan.resolvedKey, scaleSteps);
                        }
                        else
                        {
                            // Explicit fallback: neither key nor chord -> chromatic (NEVER invent C major!)
                            usedFallback = FallbackKind::missingKeyAndChordChromatic;
                            targetMidi = baseMidi + chromaticFallbackStep (Mode::chordFollow, vp.spec.step);
                        }
                    }
                    else // Mode::scaleFollow
                    {
                        if (plan.resolvedKey)
                        {
                            targetMidi = scale::stepInKey (baseMidi, *plan.resolvedKey, vp.spec.step);
                        }
                        else
                        {
                            usedFallback = FallbackKind::missingSongKey;
                            targetMidi = baseMidi + chromaticFallbackStep (Mode::scaleFollow, vp.spec.step);
                        }
                    }

                    targetMidi += vp.spec.octaveOffset * 12;
                    targetMidi = foldToRange (targetMidi, vp.spec.minMidi, vp.spec.maxMidi);
                    recordFallback (usedFallback);

                    const double sSec = songBeatToFileSec (sb);
                    const double eSec = songBeatToFileSec (eb);
                    const double jitterSec = deterministicJitter (config.humanizeSeed, v, fl.note.id, static_cast<int> (segIdx))
                                             * static_cast<double> (std::clamp (vp.spec.timingVariationMs, 0.0f, 35.0f)) * 0.001
                                             + static_cast<double> (std::clamp (vp.spec.timingOffsetMs, -40.0f, 40.0f)) * 0.001;

                    HarmonyNote hn;
                    hn.sourceNoteId = fl.note.id;
                    hn.startSec = sSec;
                    hn.endSec = eSec;
                    hn.startBeat = sb;
                    hn.endBeat = eb;
                    hn.sourceMidi = fl.note.midi;
                    hn.targetMidi = targetMidi;
                    hn.shiftCents = (static_cast<float> (targetMidi) - fl.note.midi) * 100.0f;
                    hn.timingOffsetSec = jitterSec;
                    hn.velocity = rmsToVelocity (fl.note.rmsDb);
                    hn.fallbackUsed = usedFallback;
                    hn.chordLabel = std::move (chordLbl);
                    vp.notes.push_back (std::move (hn));
                }
            }
        }

        plan.fallbackBanner = fallbackMessageFor (plan.summaryFallback, plan.resolvedKey);
        return plan;
    }
}
