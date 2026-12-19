#include "ms/model/Fretboard.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>

namespace ms::model::fretboard
{
    namespace
    {
        constexpr std::array<const char*, 12> sharpNames {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };

        constexpr std::array<const char*, 12> intervalNames {
            "R", "b2", "2", "b3", "3", "4", "b5", "5", "b6", "6", "b7", "7"
        };

        int mod12 (int v) noexcept
        {
            const int r = v % 12;
            return r < 0 ? r + 12 : r;
        }
    }

    const std::vector<Tuning>& builtInTunings()
    {
        static const std::vector<Tuning> list {
            { "standard",    "Standard (E A D G B E)",           { 40, 45, 50, 55, 59, 64 }, false },
            { "drop-d",      "Drop D (D A D G B E)",             { 38, 45, 50, 55, 59, 64 }, false },
            { "dadgad",      "DADGAD (D A D G A D)",             { 38, 45, 50, 55, 57, 62 }, false },
            { "open-g",      "Open G (D G D G B D)",             { 38, 43, 50, 55, 59, 62 }, false },
            { "open-d",      "Open D (D A D F# A D)",            { 38, 45, 50, 54, 57, 62 }, false },
            { "eb-standard", "Half-Step Down (Eb Ab Db Gb Bb Eb)", { 39, 44, 49, 54, 58, 63 }, false },
            { "7-string",    "7-String (B E A D G B E)",         { 35, 40, 45, 50, 55, 59, 64 }, false },
            { "bass-4",      "4-String Bass (E A D G)",          { 28, 33, 38, 43 }, true },
            { "bass-5",      "5-String Bass (B E A D G)",        { 23, 28, 33, 38, 43 }, true },
            { "ukulele",     "Ukulele (G C E A)",                { 67, 60, 64, 69 }, false },
        };
        return list;
    }

    const Tuning& tuningById (std::string_view id)
    {
        for (const auto& t : builtInTunings())
            if (t.id == id)
                return t;
        return builtInTunings().front();
    }

    int midiAt (const Tuning& tuning, int stringIndex, int fret, int capo) noexcept
    {
        if (stringIndex < 0 || stringIndex >= tuning.stringCount() || fret < 0)
            return -1;
        capo = std::clamp (capo, 0, maxCapo);
        const int key = tuning.openMidi[static_cast<size_t> (stringIndex)] + capo + fret;
        return key >= 0 && key <= 127 ? key : -1;
    }

    std::string pitchName (int midiKey, std::optional<scale::SongKey> key)
    {
        const int pc = mod12 (midiKey);
        if (key)
            return scale::pitchClassName (pc, *key);
        return sharpNames[static_cast<size_t> (pc)];
    }

    std::string noteName (int midiKey, std::optional<scale::SongKey> key)
    {
        if (midiKey < 0 || midiKey > 127)
            return {};
        const int octave = (midiKey / 12) - 1;
        return pitchName (midiKey, key) + std::to_string (octave);
    }

    std::string degreeLabel (int midiKey, scale::SongKey key)
    {
        if (! scale::inKey (midiKey, key))
            return {};
        const int semi = mod12 (midiKey - key.tonic);
        return intervalNames[static_cast<size_t> (semi)];
    }

    std::vector<Position> findPositions (const Tuning& tuning, int midiKey, int capo, int maxFret)
    {
        std::vector<Position> out;
        if (midiKey < 0 || midiKey > 127)
            return out;
        capo = std::clamp (capo, 0, maxCapo);
        for (int s = 0; s < tuning.stringCount(); ++s)
        {
            const int open = tuning.openMidi[static_cast<size_t> (s)] + capo;
            const int fret = midiKey - open;
            if (fret >= 0 && fret <= maxFret)
                out.push_back ({ s, fret, midiKey });
        }
        return out;
    }

    std::optional<Position> bestPosition (const Tuning& tuning, int midiKey, int capo, int preferredFret, int maxFret)
    {
        const auto all = findPositions (tuning, midiKey, capo, maxFret);
        if (all.empty())
            return std::nullopt;
        auto score = [preferredFret] (const Position& p)
        {
            // Open strings are comfortable when playing in open position; otherwise stay near preferredFret.
            if (p.fret == 0 && preferredFret <= 4)
                return 0.5;
            return static_cast<double> (std::abs (p.fret - preferredFret)) + 0.05 * static_cast<double> (p.fret);
        };
        return *std::min_element (all.begin(), all.end(), [&] (const Position& a, const Position& b) { return score (a) < score (b); });
    }

    std::vector<Position> assignPositions (const Tuning& tuning, const std::vector<int>& midiKeys,
                                           int capo, int preferredFret, int maxFret)
    {
        std::vector<int> uniqueKeys;
        for (int k : midiKeys)
            if (k >= 0 && k <= 127 && std::find (uniqueKeys.begin(), uniqueKeys.end(), k) == uniqueKeys.end())
                uniqueKeys.push_back (k);
        std::sort (uniqueKeys.begin(), uniqueKeys.end());

        std::vector<Position> result;
        std::vector<bool> used (static_cast<size_t> (tuning.stringCount()), false);
        int anchor = preferredFret;

        for (const int key : uniqueKeys)
        {
            const auto candidates = findPositions (tuning, key, capo, maxFret);
            if (candidates.empty())
                continue;
            const Position* best = nullptr;
            double bestScore = std::numeric_limits<double>::max();
            for (const auto& c : candidates)
            {
                const double stringPenalty = used[static_cast<size_t> (c.string)] ? 100.0 : 0.0;
                const double dist = (c.fret == 0 && anchor <= 4) ? 0.5 : static_cast<double> (std::abs (c.fret - anchor));
                const double s = stringPenalty + dist + 0.05 * static_cast<double> (c.fret);
                if (s < bestScore)
                {
                    bestScore = s;
                    best = &c;
                }
            }
            if (best != nullptr)
            {
                result.push_back (*best);
                used[static_cast<size_t> (best->string)] = true;
                if (best->fret > 0)
                    anchor = best->fret;
            }
        }
        return result;
    }

    std::vector<int> Voicing::midiNotes (const Tuning& tuning, int capo) const
    {
        std::vector<int> out;
        const int n = std::min (tuning.stringCount(), static_cast<int> (frets.size()));
        for (int s = 0; s < n; ++s)
        {
            if (frets[static_cast<size_t> (s)] < 0)
                continue;
            const int key = midiAt (tuning, s, frets[static_cast<size_t> (s)], capo);
            if (key >= 0)
                out.push_back (key);
        }
        return out;
    }

    std::string Voicing::fretString() const
    {
        std::string s;
        for (size_t i = 0; i < frets.size(); ++i)
        {
            const int f = frets[i];
            if (i > 0 && (f >= 10 || frets[i - 1] >= 10))
                s += '-';
            s += (f < 0 ? "x" : std::to_string (f));
        }
        return s;
    }

    std::vector<Voicing> chordVoicings (const Tuning& tuning, const std::vector<int>& chordPitchClasses,
                                        int rootPitchClass, int bassPitchClass,
                                        int capo, int maxFret, int maxResults)
    {
        const int numStrings = tuning.stringCount();
        if (numStrings <= 0 || chordPitchClasses.empty() || maxResults <= 0)
            return {};

        capo = std::clamp (capo, 0, maxCapo);
        const int rootPc = mod12 (rootPitchClass);
        const int bassPc = bassPitchClass >= 0 ? mod12 (bassPitchClass) : rootPc;

        std::vector<int> chordPcs;
        for (int pc : chordPitchClasses)
        {
            const int m = mod12 (pc);
            if (std::find (chordPcs.begin(), chordPcs.end(), m) == chordPcs.end())
                chordPcs.push_back (m);
        }
        if (chordPcs.empty())
            return {};

        // Required pitch classes: on 4-string instruments with 5+ tone chords, prioritize root + 3rd + 7th + top colour.
        const int minRequiredPcs = std::min (static_cast<int> (chordPcs.size()), std::min (numStrings, 4));
        const int minSounding = std::min (numStrings, std::max (3, minRequiredPcs));

        struct ScoredVoicing
        {
            Voicing voicing;
            double score = 0.0;
        };
        std::vector<ScoredVoicing> found;
        std::set<std::vector<int>> seen;

        // Evaluate candidate grips inside a fret window [winLo, winHi] (with optional open strings when winLo == 1).
        auto searchWindow = [&] (int winLo, int winHi, bool allowOpen)
        {
            // For each string, list valid frets in this window plus -1 (muted).
            std::vector<std::vector<int>> choices (static_cast<size_t> (numStrings));
            for (int s = 0; s < numStrings; ++s)
            {
                auto& ch = choices[static_cast<size_t> (s)];
                if (allowOpen)
                {
                    const int openKey = midiAt (tuning, s, 0, capo);
                    if (openKey >= 0 && std::find (chordPcs.begin(), chordPcs.end(), mod12 (openKey)) != chordPcs.end())
                        ch.push_back (0);
                }
                for (int f = winLo; f <= winHi && f <= maxFret; ++f)
                {
                    const int key = midiAt (tuning, s, f, capo);
                    if (key >= 0 && std::find (chordPcs.begin(), chordPcs.end(), mod12 (key)) != chordPcs.end())
                        ch.push_back (f);
                }
                ch.push_back (-1);   // muted string
            }

            std::vector<int> current (static_cast<size_t> (numStrings), -1);
            auto recurse = [&] (auto&& self, int s) -> void
            {
                if (s == numStrings)
                {
                    int sounding = 0;
                    int lowestMidi = 1000, lowestPc = -1;
                    int firstSounding = -1, lastSounding = -1;
                    int minFret = 1000, maxFretUsed = 0;
                    int openCount = 0;
                    int interiorMutes = 0;
                    std::uint16_t pcMask = 0;

                    for (int i = 0; i < numStrings; ++i)
                    {
                        const int f = current[static_cast<size_t> (i)];
                        if (f < 0)
                            continue;
                        if (firstSounding < 0) firstSounding = i;
                        lastSounding = i;
                        ++sounding;
                        if (f == 0) ++openCount;
                        else
                        {
                            minFret = std::min (minFret, f);
                            maxFretUsed = std::max (maxFretUsed, f);
                        }
                        const int key = midiAt (tuning, i, f, capo);
                        const int pc = mod12 (key);
                        pcMask |= static_cast<std::uint16_t> (1u << pc);
                        if (key < lowestMidi)
                        {
                            lowestMidi = key;
                            lowestPc = pc;
                        }
                    }

                    if (sounding < minSounding)
                        return;
                    if (maxFretUsed > 0 && (maxFretUsed - minFret) > 3)
                        return;

                    // Count how many distinct chord tones are covered and ensure root is present.
                    if ((pcMask & (1u << rootPc)) == 0)
                        return;
                    int covered = 0;
                    for (int pc : chordPcs)
                        if ((pcMask & (1u << pc)) != 0)
                            ++covered;
                    if (covered < minRequiredPcs)
                        return;

                    for (int i = firstSounding; i <= lastSounding; ++i)
                        if (current[static_cast<size_t> (i)] < 0)
                            ++interiorMutes;
                    if (interiorMutes > 1)
                        return;

                    // Require root/bass on the lowest sounding note unless no voicing can achieve it.
                    const bool exactBass = (lowestPc == bassPc);
                    const bool rootBass = (lowestPc == rootPc);
                    if (! exactBass && ! rootBass)
                        return;

                    if (! seen.insert (current).second)
                        return;

                    // Score: higher is better.
                    double score = 0.0;
                    score += exactBass ? 30.0 : 12.0;
                    score += static_cast<double> (covered) * 18.0;
                    score += static_cast<double> (sounding) * 4.5;
                    score -= static_cast<double> (interiorMutes) * 14.0;
                    const int span = maxFretUsed > 0 ? (maxFretUsed - minFret) : 0;
                    score -= static_cast<double> (span) * 3.5;
                    if (allowOpen && openCount > 0)
                        score += 8.0 + static_cast<double> (openCount) * 1.5;
                    // Prefer fuller voicings that start on strings 0..2 rather than only top 3 strings.
                    score -= static_cast<double> (firstSounding) * 2.5;
                    // Mild preference for lower neck positions when otherwise tied.
                    const int base = (allowOpen && openCount > 0 && maxFretUsed <= 4) ? 0 : (maxFretUsed > 0 ? minFret : 0);
                    score -= static_cast<double> (base) * 0.6;

                    // Penalize awkward >4-finger grips (when all fretted notes sit on different frets without a barre).
                    int frettedAtMin = 0, frettedTotal = 0;
                    for (int f : current)
                        if (f > 0)
                        {
                            ++frettedTotal;
                            if (f == minFret) ++frettedAtMin;
                        }
                    const int fingersNeeded = frettedTotal - std::max (0, frettedAtMin - 1);
                    if (fingersNeeded > 4)
                        return;   // physically unplayable with 4 fingers
                    score -= static_cast<double> (fingersNeeded) * 1.2;

                    Voicing v;
                    v.frets = current;
                    v.baseFret = base;
                    v.label = base == 0 ? "Open" : ("Fret " + std::to_string (base));
                    found.push_back ({ std::move (v), score });
                    return;
                }

                for (const int f : choices[static_cast<size_t> (s)])
                {
                    current[static_cast<size_t> (s)] = f;
                    self (self, s + 1);
                }
            };
            recurse (recurse, 0);
        };

        // Open position first, then movable barre/upper-neck windows.
        searchWindow (1, 4, true);
        for (int base = 1; base <= maxFret - 3 && base <= 12; ++base)
            searchWindow (base, base + 3, false);

        std::sort (found.begin(), found.end(), [] (const ScoredVoicing& a, const ScoredVoicing& b)
        {
            if (std::abs (a.score - b.score) > 1.0e-6)
                return a.score > b.score;
            return a.voicing.baseFret < b.voicing.baseFret;
        });

        // Pick diverse neck positions first (at most one per baseFret bucket) so the guitarist sees
        // Open + CAGED/barre shapes across the neck rather than 6 near-duplicates at fret 3.
        std::vector<Voicing> out;
        std::set<int> usedBase;
        for (const auto& sv : found)
        {
            if (static_cast<int> (out.size()) >= maxResults)
                break;
            if (usedBase.insert (sv.voicing.baseFret).second)
                out.push_back (sv.voicing);
        }
        // Fill any remaining slots if fewer distinct base positions existed.
        for (const auto& sv : found)
        {
            if (static_cast<int> (out.size()) >= maxResults)
                break;
            if (std::find (out.begin(), out.end(), sv.voicing) == out.end())
                out.push_back (sv.voicing);
        }
        return out;
    }

    std::vector<Voicing> chordVoicings (const Tuning& tuning, const ChordSymbol& chord, scale::SongKey key,
                                        int capo, int maxFret, int maxResults)
    {
        const auto pcs = harmony::pitchClasses (chord, key);
        const int rootPc = harmony::rootOf (chord, key);
        const int bassPc = chord.bass >= 0 ? mod12 (chord.bass) : rootPc;
        return chordVoicings (tuning, pcs, rootPc, bassPc, capo, maxFret, maxResults);
    }

    std::vector<Note> strumNotes (const Tuning& tuning, const Voicing& voicing, double startBeat, double lengthBeats,
                                  double strumMs, double bpm, bool downstroke, float velocity, int capo)
    {
        auto keys = voicing.midiNotes (tuning, capo);
        if (keys.empty())
            return {};
        if (! downstroke)
            std::reverse (keys.begin(), keys.end());

        const double clampedBpm = std::clamp (bpm, 20.0, 999.0);
        const double stepBeats = std::max (0.0, strumMs) * 0.001 * (clampedBpm / 60.0);
        const double safeLen = std::max (0.0625, lengthBeats);
        const float clampedVel = std::clamp (velocity, 0.05f, 1.0f);

        std::vector<Note> notes;
        notes.reserve (keys.size());
        for (size_t i = 0; i < keys.size(); ++i)
        {
            const double offset = static_cast<double> (i) * stepBeats;
            // Never let strum delay swallow the note length.
            const double maxOffset = safeLen * 0.5;
            const double appliedOffset = std::min (offset, maxOffset);
            Note n;
            n.key = keys[i];
            n.startBeat = startBeat + appliedOffset;
            n.lengthBeats = std::max (0.0625, safeLen - appliedOffset);
            n.velocity = clampedVel;
            notes.push_back (n);
        }
        return notes;
    }

    const char* neckSizeId (NeckSize s) noexcept
    {
        switch (s)
        {
            case NeckSize::small: return "small";
            case NeckSize::large: return "large";
            case NeckSize::medium: break;
        }
        return "medium";
    }

    NeckSize neckSizeFromId (std::string_view id) noexcept
    {
        if (id == "small") return NeckSize::small;
        if (id == "large") return NeckSize::large;
        return NeckSize::medium;
    }
}
