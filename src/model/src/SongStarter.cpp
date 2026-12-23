#include <ms/model/SongStarter.h>
#include <ms/model/Roles.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ms::model::starter
{
    namespace
    {
        struct SplitMix64
        {
            std::uint64_t state = 0x9e3779b97f4a7c15ull;

            explicit SplitMix64 (std::uint64_t seed) noexcept
                : state (seed ^ 0x243f6a8885a308d3ull)
            {
            }

            std::uint64_t nextU64() noexcept
            {
                state += 0x9e3779b97f4a7c15ull;
                std::uint64_t z = state;
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                return z ^ (z >> 31);
            }

            double nextUnit() noexcept
            {
                return static_cast<double> (nextU64() >> 11) * (1.0 / 9007199254740992.0);
            }

            int nextInt (int lo, int hi) noexcept
            {
                if (hi <= lo)
                    return lo;
                const auto span = static_cast<std::uint64_t> (hi - lo + 1);
                return lo + static_cast<int> (nextU64() % span);
            }
        };

        std::uint64_t mixSeed (const Spec& spec) noexcept
        {
            std::uint64_t h = 0xcbf29ce484222325ull;
            auto mix = [&] (std::uint64_t v) noexcept
            {
                h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
                h *= 0x100000001b3ull;
            };
            mix (spec.seed);
            mix (static_cast<std::uint64_t> (spec.style));
            mix (static_cast<std::uint64_t> (spec.key.tonic));
            mix (static_cast<std::uint64_t> (spec.key.mode));
            mix (static_cast<std::uint64_t> (spec.bars));
            mix (static_cast<std::uint64_t> (spec.compInstrument));
            mix (static_cast<std::uint64_t> (std::lround (std::clamp (spec.energy, 0.0, 1.0) * 1000.0)));
            mix (static_cast<std::uint64_t> (std::lround (std::clamp (spec.density, 0.0, 1.0) * 1000.0)));
            mix (static_cast<std::uint64_t> (std::lround (std::clamp (spec.syncopation, 0.0, 1.0) * 1000.0)));
            mix (static_cast<std::uint64_t> (std::lround (std::clamp (spec.complexity, 0.0, 1.0) * 1000.0)));
            mix (static_cast<std::uint64_t> (std::lround (std::clamp (spec.humanize, 0.0, 1.0) * 1000.0)));
            mix (spec.includeMelody ? 1ull : 0ull);
            return h;
        }

        int clampBars (int bars) noexcept
        {
            const int maxBars = std::max (1, maxPatternSteps / 16);
            return std::clamp (bars, 1, maxBars);
        }

        struct ProgressionTemplate
        {
            const char* name;
            std::array<const char*, 4> numerals;
            int count;
        };

        const std::vector<ProgressionTemplate>& templatesFor (rhythm::Style style, bool minorThird)
        {
            using S = rhythm::Style;
            if (! minorThird)
            {
                static const std::vector<ProgressionTemplate> popMajor {
                    { "Four-chord anthem",    { "I", "V", "vi", "IV" }, 4 },
                    { "Sensitive pop",        { "vi", "IV", "I", "V" }, 4 },
                    { "Classic fifties",      { "I", "vi", "IV", "V" }, 4 },
                    { "Mixolydian lift",      { "I", "bVII", "IV", "I" }, 4 }
                };
                static const std::vector<ProgressionTemplate> hipHopMajor {
                    { "Warm boom-bap",        { "Imaj7", "vi7", "IVmaj7", "V7" }, 4 },
                    { "Soul loop",            { "IVmaj7", "iii7", "ii7", "Imaj7" }, 4 },
                    { "Golden era",           { "vi7", "ii7", "V7", "Imaj7" }, 4 }
                };
                static const std::vector<ProgressionTemplate> houseMajor {
                    { "Uplifting house",      { "IVmaj7", "V", "vi7", "iii7" }, 4 },
                    { "Piano house",          { "Imaj7", "vi7", "ii7", "V7" }, 4 },
                    { "Sunset disco",         { "ii7", "V7", "Imaj7", "IVmaj7" }, 4 }
                };
                static const std::vector<ProgressionTemplate> funkMajor {
                    { "Funk vamp",            { "I7", "IV7", "I7", "V7" }, 4 },
                    { "Syncopated groove",    { "ii7", "V7", "I7", "IV7" }, 4 },
                    { "Pocket turnaround",    { "I7", "bVII7", "IV7", "I7" }, 4 }
                };
                static const std::vector<ProgressionTemplate> rnbMajor {
                    { "Neo-soul ii-V-I",      { "ii9", "V7", "Imaj9", "vi7" }, 4 },
                    { "Velvet descent",       { "IVmaj7", "iii7", "ii7", "Imaj7" }, 4 },
                    { "Silk cadence",         { "Imaj9", "iii7", "IVmaj7", "V7" }, 4 }
                };
                static const std::vector<ProgressionTemplate> latinMajor {
                    { "Sunny reggaeton",      { "I", "V", "vi", "IV" }, 4 },
                    { "Montuno cadence",      { "I", "IV", "V", "IV" }, 4 },
                    { "Coastal sway",         { "vi", "IV", "I", "V" }, 4 }
                };
                static const std::vector<ProgressionTemplate> metalMajor {
                    { "Arena anthem",         { "I", "bVII", "IV", "I" }, 4 },
                    { "Power drive",          { "I", "IV", "bVII", "V" }, 4 },
                    { "Modal riff",           { "I", "bIII", "IV", "bVII" }, 4 }
                };
                static const std::vector<ProgressionTemplate> lofiMajor {
                    { "Rainy jazz loop",      { "ii9", "V7", "Imaj9", "vi7" }, 4 },
                    { "Tape Rhodes",          { "IVmaj7", "V7", "iii7", "vi7" }, 4 },
                    { "Study cadence",        { "Imaj9", "IVmaj7", "ii7", "V7" }, 4 }
                };

                switch (style)
                {
                    case S::popRock:   return popMajor;
                    case S::hipHop:    return hipHopMajor;
                    case S::house:     return houseMajor;
                    case S::funk:      return funkMajor;
                    case S::rnb:       return rnbMajor;
                    case S::latin:     return latinMajor;
                    case S::metalRock: return metalMajor;
                    case S::lofiChill: return lofiMajor;
                }
                return popMajor;
            }

            static const std::vector<ProgressionTemplate> popMinor {
                { "Epic minor",           { "i", "bVI", "bIII", "bVII" }, 4 },
                { "Andalusian drive",     { "i", "bVII", "bVI", "V" }, 4 },
                { "Midnight chorus",      { "i", "iv", "bVI", "bVII" }, 4 },
                { "Dark ballad",          { "bVI", "bVII", "i", "i" }, 4 }
            };
            static const std::vector<ProgressionTemplate> hipHopMinor {
                { "Trap dark loop",       { "i", "bVI", "bVII", "i" }, 4 },
                { "Moody minor",          { "i7", "iv7", "bVImaj7", "V7" }, 4 },
                { "Boom-bap minor",       { "i7", "bVII", "bVI", "V7" }, 4 }
            };
            static const std::vector<ProgressionTemplate> houseMinor {
                { "Deep house loop",      { "i7", "bVImaj7", "bIIImaj7", "bVII" }, 4 },
                { "Club tension",         { "i7", "iv7", "bVImaj7", "V7" }, 4 },
                { "Late night groove",    { "i9", "bVII", "bVI", "iv7" }, 4 }
            };
            static const std::vector<ProgressionTemplate> funkMinor {
                { "Dorian funk vamp",     { "i7", "IV7", "i7", "bVII7" }, 4 },
                { "Minor pocket",         { "i7", "iv7", "i7", "V7" }, 4 },
                { "Basement slap",        { "i7", "bIII7", "IV7", "bVII7" }, 4 }
            };
            static const std::vector<ProgressionTemplate> rnbMinor {
                { "Midnight neo-soul",    { "i9", "iv7", "bVImaj7", "V7" }, 4 },
                { "Smooth minor",         { "bVImaj7", "bVII", "i9", "iv7" }, 4 },
                { "Velvet minor",         { "i7", "bIII7", "bVImaj7", "V7" }, 4 }
            };
            static const std::vector<ProgressionTemplate> latinMinor {
                { "Reggaeton minor",      { "i", "bVII", "bVI", "V" }, 4 },
                { "Latin pulse",          { "i", "iv", "bVII", "bIII" }, 4 },
                { "Baila minor",          { "i", "bVI", "bIII", "V" }, 4 }
            };
            static const std::vector<ProgressionTemplate> metalMinor {
                { "Heavy minor riff",     { "i", "bVI", "bVII", "i" }, 4 },
                { "Phrygian crush",       { "i", "bII", "bVII", "i" }, 4 },
                { "Gallop anthem",        { "i", "bIII", "bVII", "bVI" }, 4 }
            };
            static const std::vector<ProgressionTemplate> lofiMinor {
                { "Late-night lofi",      { "i9", "bVImaj7", "iv7", "V7" }, 4 },
                { "Dusty minor",          { "iv7", "bVII7", "bIIImaj7", "bVImaj7" }, 4 },
                { "Warm minor loop",      { "i7", "bVII", "bVImaj7", "V7" }, 4 }
            };

            switch (style)
            {
                case S::popRock:   return popMinor;
                case S::hipHop:    return hipHopMinor;
                case S::house:     return houseMinor;
                case S::funk:      return funkMinor;
                case S::rnb:       return rnbMinor;
                case S::latin:     return latinMinor;
                case S::metalRock: return metalMinor;
                case S::lofiChill: return lofiMinor;
            }
            return popMinor;
        }

        ChordSymbol parseOrFallback (std::string_view numeral, scale::SongKey key, int fallbackDegree)
        {
            if (auto parsed = harmony::parseNumeral (numeral, key))
                return *parsed;
            return harmony::diatonic (fallbackDegree % 7, 3);
        }

        void applyComplexityToChord (ChordSymbol& chord, rhythm::Style style, double complexity)
        {
            if (style == rhythm::Style::metalRock && complexity < 0.45)
            {
                chord.notes = 3;
                chord.shape |= harmony::Shape::no3;
                return;
            }
            if (complexity >= 0.55 && chord.notes < 4)
                chord.notes = 4;
            if (complexity >= 0.80 && chord.notes < 5
                && (style == rhythm::Style::rnb || style == rhythm::Style::lofiChill
                    || style == rhythm::Style::house || style == rhythm::Style::funk))
            {
                chord.notes = 5;
            }
        }

        std::vector<ChordSymbol> buildChords (const Spec& spec, int bars, SplitMix64& rng,
                                              std::string& outName, std::string& outNumerals)
        {
            const double totalBeats = bars * 4.0;
            std::vector<ChordSymbol> result;

            if (! spec.fixedChords.empty())
            {
                result = spec.fixedChords;
                std::sort (result.begin(), result.end(),
                           [] (const ChordSymbol& a, const ChordSymbol& b) { return a.beat < b.beat; });
                outName = "Locked progression";
                for (size_t i = 0; i < result.size(); ++i)
                {
                    if (i > 0)
                        outNumerals += " ";
                    outNumerals += harmony::numeral (result[i], spec.key).text();
                }
                return result;
            }

            const bool minorThird = scale::hasMinorThird (spec.key.mode);
            const auto& templates = templatesFor (spec.style, minorThird);
            const auto& chosen = templates[static_cast<size_t> (rng.nextInt (0, static_cast<int> (templates.size()) - 1))];
            outName = chosen.name;

            // Build the 4-chord harmonic cycle
            std::vector<ChordSymbol> cycle;
            cycle.reserve (static_cast<size_t> (chosen.count));
            for (int i = 0; i < chosen.count; ++i)
            {
                auto c = parseOrFallback (chosen.numerals[static_cast<size_t> (i)], spec.key, i);
                applyComplexityToChord (c, spec.style, std::clamp (spec.complexity, 0.0, 1.0));
                c.inversion = -1; // smooth automatic voice leading
                cycle.push_back (c);
            }

            // Lay chords across [0, totalBeats):
            // 1 bar -> 2 chords (2 beats each), 2 bars -> 4 chords (2 beats each),
            // 4 bars -> 4 chords (4 beats each), 8 bars -> 8 chords (4 beats each, 2 cycles)
            int slots = 4;
            if (bars == 1)
                slots = 2;
            else if (bars <= 4)
                slots = 4;
            else
                slots = bars; // 1 chord per bar for 5..8 bars

            const double chordLen = totalBeats / static_cast<double> (slots);
            result.reserve (static_cast<size_t> (slots));
            for (int i = 0; i < slots; ++i)
            {
                ChordSymbol c = cycle[static_cast<size_t> (i) % cycle.size()];
                c.beat = i * chordLen;
                c.lengthBeats = chordLen;
                // On 8-bar starters, brighten the final turnaround bar into a dominant V7 when turnaroundFill is on
                if (bars >= 8 && i == slots - 1 && spec.turnaroundFill && spec.complexity >= 0.4)
                {
                    if (auto dom = harmony::parseNumeral ("V7", spec.key))
                    {
                        dom->beat = c.beat;
                        dom->lengthBeats = c.lengthBeats;
                        dom->inversion = -1;
                        c = *dom;
                    }
                }
                result.push_back (c);
            }

            const int numeralDisplayCount = std::min (static_cast<int> (result.size()), 4);
            for (int i = 0; i < numeralDisplayCount; ++i)
            {
                if (i > 0)
                    outNumerals += " ";
                outNumerals += harmony::numeral (result[static_cast<size_t> (i)], spec.key).text();
            }
            return result;
        }

        const ChordSymbol* chordAtBeat (const std::vector<ChordSymbol>& chords, double beat, double totalBeats) noexcept
        {
            if (chords.empty())
                return nullptr;
            const double wrapped = totalBeats > 0.0 ? std::fmod (std::max (0.0, beat), totalBeats) : 0.0;
            for (const auto& c : chords)
                if (wrapped >= c.beat - 1e-6 && wrapped < c.beat + c.lengthBeats - 1e-6)
                    return &c;
            return &chords.back();
        }

        const ChordSymbol* nextChordAfter (const std::vector<ChordSymbol>& chords, double beat, double totalBeats) noexcept
        {
            if (chords.empty())
                return nullptr;
            const double wrapped = totalBeats > 0.0 ? std::fmod (std::max (0.0, beat), totalBeats) : 0.0;
            for (size_t i = 0; i < chords.size(); ++i)
                if (wrapped >= chords[i].beat - 1e-6 && wrapped < chords[i].beat + chords[i].lengthBeats - 1e-6)
                    return &chords[(i + 1) % chords.size()];
            return &chords.front();
        }

        int bassMidiForPitchClass (int pc) noexcept
        {
            // Keep fundamental bass comfortably in G1 (31) .. F#2 (42)
            int midi = 36 + ((pc % 12 + 12) % 12);
            if (midi > 42)
                midi -= 12;
            return std::clamp (midi, 28, 45);
        }

        float humanizeVel (float base, double humanize, SplitMix64& rng) noexcept
        {
            const double jitter = (rng.nextUnit() * 2.0 - 1.0) * 0.14 * std::clamp (humanize, 0.0, 1.0);
            return std::clamp (static_cast<float> (base + jitter), 0.22f, 1.0f);
        }

        std::vector<Note> generateBass (const Spec& spec, const rhythm::RhythmPattern& drums,
                                        const std::vector<ChordSymbol>& chords, double totalBeats,
                                        SplitMix64& rng)
        {
            const auto slots = rhythm::extractBassSlots (drums);
            std::vector<Note> notes;
            if (slots.empty() || chords.empty())
                return notes;

            const double energy = std::clamp (spec.energy, 0.0, 1.0);
            const double complexity = std::clamp (spec.complexity, 0.0, 1.0);
            notes.reserve (slots.size());

            for (size_t i = 0; i < slots.size(); ++i)
            {
                const auto& slot = slots[i];
                if (slot.startBeat >= totalBeats - 1e-6)
                    continue;
                const auto* chord = chordAtBeat (chords, slot.startBeat, totalBeats);
                if (chord == nullptr)
                    continue;

                const int rootPc = chord->bass >= 0 ? chord->bass : harmony::rootOf (*chord, spec.key);
                int midi = bassMidiForPitchClass (rootPc);

                const bool isChordDownbeat = std::abs (slot.startBeat - chord->beat) < 0.05;
                const bool isLastBeforeChange = (i + 1 < slots.size())
                    && (chordAtBeat (chords, slots[i + 1].startBeat, totalBeats) != chord);

                if (! isChordDownbeat)
                {
                    if (isLastBeforeChange && complexity >= 0.35 && rng.nextUnit() < 0.35 + complexity * 0.4)
                    {
                        // Leading approach tone into the next chord root
                        const auto* next = nextChordAfter (chords, slot.startBeat, totalBeats);
                        const int nextPc = next->bass >= 0 ? next->bass : harmony::rootOf (*next, spec.key);
                        const int nextMidi = bassMidiForPitchClass (nextPc);
                        const int stepDir = (rng.nextUnit() < 0.65) ? -1 : 1;
                        midi = scale::snapToKey (nextMidi + stepDir * 2, spec.key, stepDir > 0);
                        if (midi == nextMidi)
                            midi = scale::stepInKey (nextMidi, spec.key, stepDir);
                        midi = std::clamp (midi, 28, 52);
                    }
                    else if (complexity >= 0.25)
                    {
                        const double r = rng.nextUnit();
                        const bool funkOrHouse = (spec.style == rhythm::Style::funk || spec.style == rhythm::Style::house);
                        if (r < (funkOrHouse ? 0.35 : 0.18) * (0.5 + energy * 0.6))
                        {
                            // Octave pop
                            midi = std::clamp (midi + 12, 36, 56);
                        }
                        else if (r < 0.45 * complexity + 0.15)
                        {
                            // Fifth (or chord tone)
                            const auto pcs = harmony::pitchClasses (*chord, spec.key);
                            if (pcs.size() >= 3)
                            {
                                const int fifthPc = pcs[2];
                                int fifthMidi = midi + ((fifthPc - rootPc + 12) % 12);
                                if (fifthMidi > 52)
                                    fifthMidi -= 12;
                                midi = std::clamp (fifthMidi, 28, 52);
                            }
                        }
                    }
                }

                // Prevent overlaps with next bass onset or pattern boundary
                double maxLen = totalBeats - slot.startBeat;
                if (i + 1 < slots.size())
                    maxLen = std::min (maxLen, std::max (0.125, slots[i + 1].startBeat - slot.startBeat - 0.02));
                const double len = std::clamp (slot.lengthBeats, 0.125, std::max (0.125, maxLen));

                const float baseVel = std::clamp (slot.velocity * static_cast<float> (0.72 + energy * 0.28), 0.3f, 0.98f);
                Note n;
                n.startBeat = slot.startBeat;
                n.lengthBeats = len;
                n.key = midi;
                n.velocity = humanizeVel (baseVel, spec.humanize, rng);
                notes.push_back (n);
            }
            return notes;
        }

        std::vector<Note> generateComp (const Spec& spec, const rhythm::RhythmPattern& drums,
                                        const std::vector<ChordSymbol>& chords, double totalBeats,
                                        double bpm, SplitMix64& rng)
        {
            std::vector<Note> notes;
            if (chords.empty())
                return notes;

            const double energy = std::clamp (spec.energy, 0.0, 1.0);
            const double complexity = std::clamp (spec.complexity, 0.0, 1.0);

            // Pad mode: sustained voice-led chords across each chord span
            if (spec.compInstrument == CompInstrument::pad)
            {
                std::vector<int> prevVoicing;
                for (const auto& c : chords)
                {
                    if (c.beat >= totalBeats - 1e-6)
                        continue;
                    ChordSymbol voiced = c;
                    voiced.voicing = complexity >= 0.4 ? static_cast<int> (harmony::Spread::open)
                                                       : static_cast<int> (harmony::Spread::close);
                    const auto pitches = harmony::voice (voiced, spec.key, 60, prevVoicing.empty() ? nullptr : &prevVoicing);
                    prevVoicing = pitches;

                    const double len = std::max (0.25, std::min (c.lengthBeats, totalBeats - c.beat) - 0.0625);
                    const float baseVel = static_cast<float> (0.50 + energy * 0.25);
                    for (int midi : pitches)
                    {
                        Note n;
                        n.startBeat = c.beat;
                        n.lengthBeats = len;
                        n.key = std::clamp (midi, 36, 96);
                        n.velocity = humanizeVel (baseVel, spec.humanize * 0.5, rng);
                        notes.push_back (n);
                    }
                }
                return notes;
            }

            const auto slots = rhythm::extractCompSlots (drums);
            if (slots.empty())
                return notes;

            // Guitar mode: ergonomic fretboard voicings + staggered down/up strums (Fretboard.h)
            if (spec.compInstrument == CompInstrument::guitar)
            {
                const auto& tuning = fretboard::tuningById ("standard");
                int prevBaseFret = 0;
                const ChordSymbol* lastChord = nullptr;
                fretboard::Voicing activeVoicing;
                bool hasVoicing = false;
                std::vector<int> fallbackPrev;

                for (size_t i = 0; i < slots.size(); ++i)
                {
                    const auto& slot = slots[i];
                    if (slot.startBeat >= totalBeats - 1e-6)
                        continue;
                    const auto* chord = chordAtBeat (chords, slot.startBeat, totalBeats);
                    if (chord == nullptr)
                        continue;

                    if (chord != lastChord)
                    {
                        lastChord = chord;
                        const auto voicings = fretboard::chordVoicings (tuning, *chord, spec.key, 0, 12, 4);
                        if (! voicings.empty())
                        {
                            // Choose voicing with closest hand position to previous chord
                            size_t bestIdx = 0;
                            int bestDist = 999;
                            for (size_t v = 0; v < voicings.size(); ++v)
                            {
                                const int dist = std::abs (voicings[v].baseFret - prevBaseFret);
                                if (dist < bestDist)
                                {
                                    bestDist = dist;
                                    bestIdx = v;
                                }
                            }
                            activeVoicing = voicings[bestIdx];
                            prevBaseFret = activeVoicing.baseFret;
                            hasVoicing = true;
                        }
                        else
                        {
                            hasVoicing = false;
                        }
                    }

                    double maxLen = totalBeats - slot.startBeat;
                    if (i + 1 < slots.size())
                        maxLen = std::min (maxLen, std::max (0.125, slots[i + 1].startBeat - slot.startBeat - 0.02));
                    const double len = std::clamp (slot.lengthBeats, 0.125, std::max (0.125, maxLen));
                    const float baseVel = std::clamp (slot.velocity * static_cast<float> (0.68 + energy * 0.28), 0.28f, 0.96f);
                    const double strumMs = (spec.style == rhythm::Style::metalRock) ? 10.0 : (16.0 + (1.0 - energy) * 10.0);

                    if (hasVoicing)
                    {
                        auto strum = fretboard::strumNotes (tuning, activeVoicing, slot.startBeat, len, strumMs, bpm,
                                                            slot.downstroke, humanizeVel (baseVel, spec.humanize, rng), 0);
                        for (auto& sn : strum)
                        {
                            if (sn.startBeat < totalBeats - 1e-6)
                            {
                                sn.lengthBeats = std::max (0.0625, std::min (sn.lengthBeats, totalBeats - sn.startBeat));
                                notes.push_back (sn);
                            }
                        }
                    }
                    else
                    {
                        const auto pitches = harmony::voice (*chord, spec.key, 57, fallbackPrev.empty() ? nullptr : &fallbackPrev);
                        fallbackPrev = pitches;
                        for (int midi : pitches)
                        {
                            Note n;
                            n.startBeat = slot.startBeat;
                            n.lengthBeats = len;
                            n.key = std::clamp (midi, 40, 88);
                            n.velocity = humanizeVel (baseVel, spec.humanize, rng);
                            notes.push_back (n);
                        }
                    }
                }
                return notes;
            }

            // Keys mode: smooth voice-led chords locked to comp slots
            std::vector<int> prevVoicing;
            const ChordSymbol* lastChord = nullptr;
            std::vector<int> activePitches;

            for (size_t i = 0; i < slots.size(); ++i)
            {
                const auto& slot = slots[i];
                if (slot.startBeat >= totalBeats - 1e-6)
                    continue;
                const auto* chord = chordAtBeat (chords, slot.startBeat, totalBeats);
                if (chord == nullptr)
                    continue;

                if (chord != lastChord)
                {
                    lastChord = chord;
                    ChordSymbol voiced = *chord;
                    if (complexity >= 0.7 && (spec.style == rhythm::Style::rnb || spec.style == rhythm::Style::lofiChill))
                        voiced.voicing = static_cast<int> (harmony::Spread::drop2);
                    const int nearKey = energy >= 0.7 ? 62 : 59;
                    activePitches = harmony::voice (voiced, spec.key, nearKey, prevVoicing.empty() ? nullptr : &prevVoicing);
                    prevVoicing = activePitches;
                }

                double maxLen = totalBeats - slot.startBeat;
                if (i + 1 < slots.size())
                    maxLen = std::min (maxLen, std::max (0.125, slots[i + 1].startBeat - slot.startBeat - 0.02));
                const double len = std::clamp (slot.lengthBeats, 0.125, std::max (0.125, maxLen));
                const float baseVel = std::clamp (slot.velocity * static_cast<float> (0.65 + energy * 0.28), 0.25f, 0.95f);

                for (int midi : activePitches)
                {
                    Note n;
                    n.startBeat = slot.startBeat;
                    n.lengthBeats = len;
                    n.key = std::clamp (midi, 42, 92);
                    n.velocity = humanizeVel (baseVel, spec.humanize, rng);
                    notes.push_back (n);
                }
            }
            return notes;
        }

        int nearestChordToneInRange (const ChordSymbol& chord, scale::SongKey key, int targetMidi, int lo, int hi)
        {
            const auto pcs = harmony::pitchClasses (chord, key);
            int best = scale::snapToKey (std::clamp (targetMidi, lo, hi), key);
            int bestDist = 999;
            for (int pc : pcs)
            {
                for (int oct = 3; oct <= 7; ++oct)
                {
                    const int candidate = oct * 12 + ((pc % 12 + 12) % 12);
                    if (candidate < lo || candidate > hi)
                        continue;
                    if (! scale::inKey (candidate, key))
                        continue;
                    const int dist = std::abs (candidate - targetMidi);
                    if (dist < bestDist)
                    {
                        bestDist = dist;
                        best = candidate;
                    }
                }
            }
            return best;
        }

        std::vector<Note> generateMelody (const Spec& spec, const std::vector<ChordSymbol>& chords,
                                          int bars, double totalBeats, SplitMix64& rng)
        {
            std::vector<Note> notes;
            if (! spec.includeMelody || chords.empty())
                return notes;

            const double energy = std::clamp (spec.energy, 0.0, 1.0);
            const double density = std::clamp (spec.density, 0.0, 1.0);
            const double syncopation = std::clamp (spec.syncopation, 0.0, 1.0);
            const double complexity = std::clamp (spec.complexity, 0.0, 1.0);

            // Build a 1-bar rhythmic motif (in 1/8-note grid positions 0..7) with breathing space
            struct MotifHit { int eighth; int durEighths; bool strong; };
            std::vector<MotifHit> motif;
            const int targetHits = std::clamp (static_cast<int> (std::lround (2.5 + density * 3.0)), 2, 6);

            // Always anchor near the start of the bar (beat 1 or pushed 1-and)
            const int startEighth = (syncopation >= 0.6 && rng.nextUnit() < 0.4) ? 1 : 0;
            motif.push_back ({ startEighth, 2, true });

            int cursor = startEighth + 2;
            while (static_cast<int> (motif.size()) < targetHits && cursor < 8)
            {
                const bool sync = (cursor % 2 == 1);
                const double chance = sync ? (0.25 + syncopation * 0.55) : (0.55 + density * 0.35);
                if (rng.nextUnit() < chance)
                {
                    const int dur = (cursor <= 5 && rng.nextUnit() < 0.45) ? 2 : 1;
                    motif.push_back ({ cursor, std::min (dur, 8 - cursor), (cursor == 0 || cursor == 4) });
                    cursor += dur;
                }
                else
                {
                    cursor += 1;
                }
            }

            // Pick a vocal/lead register centered around C5 (72), lifted slightly by energy
            const int registerLo = 60;
            const int registerHi = 84;
            int currentPitch = nearestChordToneInRange (chords.front(), spec.key,
                                                        static_cast<int> (std::lround (69.0 + energy * 5.0)),
                                                        registerLo, registerHi);

            // Generate bar-by-bar using the motif with call-and-response rest on bar 4 / 8 endings
            for (int bar = 0; bar < bars; ++bar)
            {
                const bool phraseEndBar = (bars >= 2 && ((bar + 1) % 2 == 0));
                for (size_t m = 0; m < motif.size(); ++m)
                {
                    // Leave breathing room on the final beat of even bars
                    if (phraseEndBar && motif[m].eighth >= 6)
                        continue;

                    const double beat = bar * 4.0 + motif[m].eighth * 0.5;
                    if (beat >= totalBeats - 1e-6)
                        continue;
                    const auto* chord = chordAtBeat (chords, beat, totalBeats);
                    if (chord == nullptr)
                        continue;

                    if (motif[m].strong)
                    {
                        // Anchor to a chord tone near current pitch, nudged by gentle contour
                        const int nudge = (bar % 2 == 0) ? rng.nextInt (-2, 4) : rng.nextInt (-4, 2);
                        currentPitch = nearestChordToneInRange (*chord, spec.key, currentPitch + nudge,
                                                                registerLo, registerHi);
                    }
                    else
                    {
                        // Stepwise scale motion (with occasional leap at high complexity)
                        const int maxStep = complexity >= 0.65 ? 3 : 2;
                        int step = rng.nextInt (-maxStep, maxStep);
                        if (step == 0)
                            step = (rng.nextUnit() < 0.5) ? 1 : -1;
                        int next = scale::stepInKey (currentPitch, spec.key, step);
                        if (next < registerLo)
                            next = scale::stepInKey (currentPitch, spec.key, std::abs (step));
                        else if (next > registerHi)
                            next = scale::stepInKey (currentPitch, spec.key, -std::abs (step));
                        currentPitch = std::clamp (next, registerLo, registerHi);
                    }

                    // Ensure guaranteed in-key pitch
                    if (! scale::inKey (currentPitch, spec.key))
                        currentPitch = scale::snapToKey (currentPitch, spec.key);

                    double len = motif[m].durEighths * 0.5;
                    if (phraseEndBar && m + 1 == motif.size())
                        len = std::min (2.0, (bar + 1) * 4.0 - beat - 0.125);
                    if (m + 1 < motif.size())
                    {
                        const double nextBeat = bar * 4.0 + motif[m + 1].eighth * 0.5;
                        len = std::min (len, std::max (0.125, nextBeat - beat - 0.03));
                    }
                    len = std::clamp (len, 0.125, std::max (0.125, totalBeats - beat));

                    const float baseVel = static_cast<float> ((motif[m].strong ? 0.78 : 0.66) + energy * 0.16);
                    Note n;
                    n.startBeat = beat;
                    n.lengthBeats = len;
                    n.key = currentPitch;
                    n.velocity = humanizeVel (baseVel, spec.humanize, rng);
                    notes.push_back (n);
                }
            }
            return notes;
        }

        roles::Role roleOf (const Project& song, const Instrument& i)
        {
            if (i.mixerChannel > 0 && i.mixerChannel < static_cast<int> (song.mixer.size()))
            {
                const auto& set = song.mixer[static_cast<size_t> (i.mixerChannel)].role;
                if (const auto r = roles::fromId (set); ! set.empty() && r)
                    return *r;
            }
            return roles::guessFromInstrument (i, song.roleRules);
        }

        Id findByRoles (const Project& song, std::span<const roles::Role> wanted)
        {
            for (const auto& inst : song.instruments)
            {
                if (isDrum (inst.kind))
                    continue;
                const auto r = roleOf (song, inst);
                for (auto w : wanted)
                    if (roles::broadRole (r) == w)
                        return inst.id;
            }
            return invalidId;
        }

        Id ensureSynthPart (Project& song, std::span<const roles::Role> matchRoles,
                            const char* defaultName, const char* presetId, const char* roleId,
                            int& instrumentsAdded)
        {
            if (const auto existing = findByRoles (song, matchRoles); existing != invalidId)
                return existing;

            const auto id = song.addInstrument (defaultName, InstrumentKind::synth);
            if (auto* inst = song.findInstrument (id))
            {
                inst->preset = presetId;
                inst->synth.reset();
                if (inst->mixerChannel > 0 && inst->mixerChannel < static_cast<int> (song.mixer.size()))
                    song.mixer[static_cast<size_t> (inst->mixerChannel)].role = roleId;
            }
            ++instrumentsAdded;
            return id;
        }

        int writeNotes (Project& song, Id patternId, Id instrumentId, const std::vector<Note>& notes)
        {
            auto* p = song.findPattern (patternId);
            if (p == nullptr || instrumentId == invalidId)
                return 0;
            p->notes[instrumentId].clear();
            int written = 0;
            for (const auto& n : notes)
            {
                if (song.addNote (patternId, instrumentId, n) != invalidId)
                    ++written;
            }
            return written;
        }
    }

    const char* compInstrumentName (CompInstrument c) noexcept
    {
        switch (c)
        {
            case CompInstrument::keys:   return "Keys";
            case CompInstrument::guitar: return "Guitar";
            case CompInstrument::pad:    return "Pad";
        }
        return "Keys";
    }

    StarterPack generate (const Spec& rawSpec)
    {
        Spec spec = rawSpec;
        spec.bars = clampBars (spec.bars);
        spec.energy = std::clamp (spec.energy, 0.0, 1.0);
        spec.density = std::clamp (spec.density, 0.0, 1.0);
        spec.syncopation = std::clamp (spec.syncopation, 0.0, 1.0);
        spec.complexity = std::clamp (spec.complexity, 0.0, 1.0);
        spec.humanize = std::clamp (spec.humanize, 0.0, 1.0);
        spec.key.tonic = ((spec.key.tonic % 12) + 12) % 12;

        const auto& sInfo = rhythm::styleInfo (spec.style);
        const double bpm = spec.bpm > 0.0 ? std::clamp (spec.bpm, 40.0, 260.0) : sInfo.defaultBpm;

        // 1. Generate multi-bar drums via Milestone 5A RhythmEngine
        rhythm::Spec rSpec;
        rSpec.style = spec.style;
        rSpec.bars = spec.bars;
        rSpec.density = std::clamp (spec.density * 0.8 + spec.energy * 0.25, 0.0, 1.0);
        rSpec.syncopation = spec.syncopation;
        rSpec.complexity = spec.complexity;
        rSpec.swing = spec.swing;
        rSpec.humanize = spec.humanize;
        rSpec.turnaroundFill = spec.turnaroundFill;
        rSpec.seed = spec.seed;

        StarterPack pack;
        pack.spec = spec;
        pack.bars = spec.bars;
        pack.bpm = bpm;
        pack.drums = rhythm::generate (rSpec);
        pack.swing = pack.drums.swing;

        SplitMix64 rng (mixSeed (spec));
        const double totalBeats = spec.bars * 4.0;

        // 2. Chord progression
        pack.chords = buildChords (spec, spec.bars, rng, pack.progressionName, pack.progressionNumerals);

        // 3. Pocket-locked bassline
        pack.bassNotes = generateBass (spec, pack.drums, pack.chords, totalBeats, rng);

        // 4. Comping (Keys / Guitar / Pad)
        pack.compNotes = generateComp (spec, pack.drums, pack.chords, totalBeats, bpm, rng);

        // 5. Optional key-aware melody motif
        pack.melodyNotes = generateMelody (spec, pack.chords, spec.bars, totalBeats, rng);

        return pack;
    }

    StarterPack generateForProject (const Project& song, Spec spec, const PartLocks& locks)
    {
        spec.bars = clampBars (spec.bars);
        if (locks.chords && ! song.chords.empty())
        {
            const double totalBeats = spec.bars * 4.0;
            spec.fixedChords.clear();
            for (const auto& c : song.chords)
            {
                if (c.beat >= 0.0 && c.beat < totalBeats - 1e-6)
                {
                    ChordSymbol copy = c;
                    copy.lengthBeats = std::min (copy.lengthBeats, totalBeats - copy.beat);
                    if (copy.lengthBeats >= 0.0625)
                        spec.fixedChords.push_back (copy);
                }
            }
        }
        return generate (spec);
    }

    ApplyResult applyToProject (Project& song, Id patternId, const StarterPack& pack,
                                const ApplyOptions& options)
    {
        ApplyResult result;
        auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr)
            return result;

        const int targetSteps = std::clamp (pack.bars * 16, 16, maxPatternSteps);
        pattern->lengthSteps = targetSteps;

        if (options.applyBpm && pack.bpm > 0.0)
            song.bpm = std::clamp (pack.bpm, 40.0, 260.0);
        if (options.applySwing)
            song.swing = std::clamp (pack.swing, 0.0, 1.0);
        if (options.applyKey)
            song.info[SongField::key] = scale::songKeyText (pack.spec.key);

        // 1. Chord Lane (unless locked)
        if (! options.locks.chords && ! pack.chords.empty())
        {
            const double span = pack.bars * 4.0;
            std::vector<Id> toRemove;
            for (const auto& existing : song.chords)
                if (existing.beat < span - 1e-6 && existing.beat + existing.lengthBeats > 1e-6)
                    toRemove.push_back (existing.id);
            for (Id id : toRemove)
                (void) harmony::removeChord (song, id);

            for (const auto& c : pack.chords)
            {
                if (harmony::placeChord (song, c, c.beat, c.lengthBeats) != invalidId)
                    ++result.chordsWritten;
            }
        }

        // 2. Drums (unless locked)
        if (! options.locks.drums)
        {
            rhythm::ApplyOptions rOpt;
            rOpt.applySwing = false; // already handled cleanly above
            rOpt.applyBpm = false;
            rOpt.lockedVoices = options.lockedDrumVoices;
            rOpt.sampleFor = options.sampleFor;
            const auto rRes = rhythm::applyToProject (song, patternId, pack.drums, rOpt);
            result.instrumentsAdded += rRes.instrumentsAdded;
            result.drumStepsWritten = rRes.stepsWritten;
        }

        // 3. Bass (unless locked)
        if (! options.locks.bass && ! pack.bassNotes.empty())
        {
            static constexpr std::array bassRoles { roles::Role::bass, roles::Role::sub, roles::Role::synthBass };
            const char* bassPreset = (pack.spec.style == rhythm::Style::metalRock || pack.spec.style == rhythm::Style::house)
                ? "reese" : "bass";
            result.bassInstrument = ensureSynthPart (song, bassRoles,
                                                     "Starter Bass", bassPreset, "bass", result.instrumentsAdded);
            result.bassNotesWritten = writeNotes (song, patternId, result.bassInstrument, pack.bassNotes);
        }

        // 4. Comp (unless locked)
        if (! options.locks.comp && ! pack.compNotes.empty())
        {
            static constexpr std::array keysRoles { roles::Role::keys, roles::Role::piano, roles::Role::organ };
            static constexpr std::array guitarRoles { roles::Role::acousticGuitar, roles::Role::electricGuitar, roles::Role::pluck };
            static constexpr std::array padRoles { roles::Role::pad, roles::Role::strings };

            const char* compName = "Starter Keys";
            const char* compPreset = "keys";
            const char* compRole = "keys";
            std::span<const roles::Role> compRoles = keysRoles;
            if (pack.spec.compInstrument == CompInstrument::guitar)
            {
                compName = "Starter Guitar";
                compPreset = "pluck";
                compRole = "acousticGuitar";
                compRoles = guitarRoles;
            }
            else if (pack.spec.compInstrument == CompInstrument::pad)
            {
                compName = "Starter Pad";
                compPreset = "pad";
                compRole = "pad";
                compRoles = padRoles;
            }
            result.compInstrument = ensureSynthPart (song, compRoles, compName, compPreset, compRole, result.instrumentsAdded);
            result.compNotesWritten = writeNotes (song, patternId, result.compInstrument, pack.compNotes);
        }

        // 5. Melody (unless locked)
        if (! options.locks.melody && ! pack.melodyNotes.empty())
        {
            static constexpr std::array leadRoles { roles::Role::synthLead, roles::Role::leadGuitar };
            const char* leadPreset = (pack.spec.style == rhythm::Style::lofiChill || pack.spec.style == rhythm::Style::rnb)
                ? "bell" : "lead";
            result.melodyInstrument = ensureSynthPart (song, leadRoles,
                                                       "Starter Melody", leadPreset, "synthLead", result.instrumentsAdded);
            result.melodyNotesWritten = writeNotes (song, patternId, result.melodyInstrument, pack.melodyNotes);
        }

        song.changed();
        return result;
    }

    double makeAuditionCopy (Project& copy, const StarterPack& pack,
                             const ApplyOptions& options, int repeats)
    {
        repeats = std::clamp (repeats, 1, 8);
        copy.tracks.clear();
        copy.markers.clear();
        copy.chords.clear();

        Id patternId = invalidId;
        if (! copy.patterns.empty())
        {
            patternId = copy.patterns.front().id;
            copy.patterns.front().steps.clear();
            copy.patterns.front().notes.clear();
            copy.patterns.front().controls.clear();
        }
        else
        {
            patternId = copy.addPattern ("Starter Audition");
        }

        ApplyOptions auditionOpt = options;
        auditionOpt.locks = {}; // audition always plays the full previewed pack
        auditionOpt.applyBpm = true;
        auditionOpt.applySwing = true;
        auditionOpt.applyKey = true;

        (void) applyToProject (copy, patternId, pack, auditionOpt);

        const auto* pat = copy.findPattern (patternId);
        if (pat == nullptr || pat->lengthBeats() <= 0.0)
            return 0.0;

        const double totalBeats = pat->lengthBeats() * repeats;
        const Id trackId = copy.addTrack ("Starter Audition");
        const Id clipId = copy.addPatternClip (trackId, patternId, 0.0);
        if (auto* track = copy.findTrack (trackId))
        {
            for (auto& clip : track->clips)
                if (clip.id == clipId)
                    clip.lengthBeats = totalBeats;
        }
        copy.changed();
        return totalBeats;
    }

    // ----- Milestone 5D: Variation, Arrangement Builder & Section Transitions (ADR-0134) -----

    const char* arrangementFormName (ArrangementForm form) noexcept
    {
        switch (form)
        {
            case ArrangementForm::popStandard:   return "Pop standard (60 bars)";
            case ArrangementForm::clubBuild:     return "Club build (40 bars)";
            case ArrangementForm::compactSketch: return "Compact sketch (24 bars)";
        }
        return "Pop standard (60 bars)";
    }

    const std::vector<SectionPlan>& arrangementTemplate (ArrangementForm form)
    {
        static const std::vector<SectionPlan> pop {
            // name,          bars, energyD, densD, drums, hatsOnly, bass,  comp,  melody, contrast, fill
            { "Intro",         4,   -0.28,  -0.25,  false, true,     false, true,  false,  false,    true  },
            { "Verse 1",       8,   -0.08,  -0.08,  true,  false,    true,  true,  true,   false,    false },
            { "Pre-Chorus",    4,    0.06,   0.04,  true,  false,    true,  true,  false,  true,     true  },
            { "Chorus 1",      8,    0.24,   0.20,  true,  false,    true,  true,  true,   false,    true  },
            { "Verse 2",       8,   -0.02,   0.00,  true,  false,    true,  true,  true,   false,    true  },
            { "Chorus 2",      8,    0.26,   0.22,  true,  false,    true,  true,  true,   false,    false },
            { "Bridge",        8,   -0.16,  -0.18,  false, true,     true,  true,  true,   true,     true  },
            { "Chorus 3",      8,    0.30,   0.25,  true,  false,    true,  true,  true,   false,    true  },
            { "Outro",         4,   -0.32,  -0.30,  false, true,     false, true,  false,  false,    false }
        };

        static const std::vector<SectionPlan> club {
            { "Intro",         8,   -0.25,  -0.22,  true,  false,    false, true,  false,  false,    true  },
            { "Groove A",      8,    0.05,   0.05,  true,  false,    true,  true,  false,  false,    true  },
            { "Breakdown",     4,   -0.22,  -0.25,  false, true,     false, true,  true,   true,     true  },
            { "Drop",          8,    0.28,   0.25,  true,  false,    true,  true,  true,   false,    true  },
            { "Groove B",      8,    0.18,   0.15,  true,  false,    true,  true,  true,   false,    false },
            { "Outro",         4,   -0.30,  -0.28,  false, true,     false, true,  false,  false,    false }
        };

        static const std::vector<SectionPlan> compact {
            { "Intro",         4,   -0.26,  -0.22,  false, true,     false, true,  false,  false,    true  },
            { "Verse",         8,   -0.05,  -0.05,  true,  false,    true,  true,  true,   false,    true  },
            { "Chorus",        8,    0.25,   0.20,  true,  false,    true,  true,  true,   false,    true  },
            { "Outro",         4,   -0.30,  -0.28,  false, true,     false, true,  false,  false,    false }
        };

        switch (form)
        {
            case ArrangementForm::popStandard:   return pop;
            case ArrangementForm::clubBuild:     return club;
            case ArrangementForm::compactSketch: return compact;
        }
        return pop;
    }

    int arrangementTotalBars (ArrangementForm form) noexcept
    {
        int total = 0;
        for (const auto& s : arrangementTemplate (form))
            total += s.bars;
        return total;
    }

    ArrangementResult buildArrangement (Project& song, const Spec& rawSpec,
                                        const ArrangementOptions& options)
    {
        ArrangementResult result;
        const auto& sections = arrangementTemplate (options.form);
        if (sections.empty())
            return result;

        const double startBeat = std::max (0.0, options.startBeat);
        const double barBeats = song.beatsPerBar() > 0.0 ? song.beatsPerBar() : 4.0;
        result.startBeat = startBeat;
        result.endBeat = startBeat;

        Spec baseSpec = rawSpec;
        baseSpec.energy = std::clamp (baseSpec.energy, 0.0, 1.0);
        baseSpec.density = std::clamp (baseSpec.density, 0.0, 1.0);
        baseSpec.syncopation = std::clamp (baseSpec.syncopation, 0.0, 1.0);
        baseSpec.complexity = std::clamp (baseSpec.complexity, 0.0, 1.0);
        baseSpec.humanize = std::clamp (baseSpec.humanize, 0.0, 1.0);
        baseSpec.key.tonic = ((baseSpec.key.tonic % 12) + 12) % 12;

        const auto& sInfo = rhythm::styleInfo (baseSpec.style);
        const double bpm = baseSpec.bpm > 0.0 ? std::clamp (baseSpec.bpm, 40.0, 260.0) : sInfo.defaultBpm;
        const double swing = baseSpec.swing >= 0.0 ? std::clamp (baseSpec.swing, 0.0, 1.0) : sInfo.defaultSwing;

        if (options.clearExistingArrangement)
        {
            song.tracks.clear();
            song.markers.clear();
            if (! options.apply.locks.chords)
                song.chords.clear();
        }

        if (options.apply.applyBpm)
            song.bpm = bpm;
        if (options.apply.applySwing)
            song.swing = swing;
        if (options.apply.applyKey)
            song.info[SongField::key] = scale::songKeyText (baseSpec.key);

        // Preserve locked chords if requested
        std::vector<ChordSymbol> lockedChords;
        if (options.apply.locks.chords && ! song.chords.empty())
        {
            const double span = std::max (4.0, clampBars (baseSpec.bars) * 4.0);
            for (const auto& c : song.chords)
            {
                if (c.beat >= 0.0 && c.beat < span - 1e-6)
                {
                    ChordSymbol copy = c;
                    copy.lengthBeats = std::min (copy.lengthBeats, span - copy.beat);
                    if (copy.lengthBeats >= 0.0625)
                        lockedChords.push_back (copy);
                }
            }
        }

        // Ensure role-tagged melodic/comp synth instruments exist (reusing existing ones)
        int instrumentsAdded = 0;
        static constexpr std::array bassRoles { roles::Role::bass, roles::Role::sub, roles::Role::synthBass };
        const char* bassPreset = (baseSpec.style == rhythm::Style::metalRock || baseSpec.style == rhythm::Style::house)
            ? "reese" : "bass";
        const Id bassInst = ensureSynthPart (song, bassRoles, "Starter Bass", bassPreset, "bass", instrumentsAdded);

        static constexpr std::array keysRoles { roles::Role::keys, roles::Role::piano, roles::Role::organ };
        static constexpr std::array guitarRoles { roles::Role::acousticGuitar, roles::Role::electricGuitar, roles::Role::pluck };
        static constexpr std::array padRoles { roles::Role::pad, roles::Role::strings };
        const char* compTrackLabel = "Starter Keys";
        const char* compPreset = "keys";
        const char* compRole = "keys";
        std::span<const roles::Role> compRoles = keysRoles;
        if (baseSpec.compInstrument == CompInstrument::guitar)
        {
            compTrackLabel = "Starter Guitar";
            compPreset = "pluck";
            compRole = "acousticGuitar";
            compRoles = guitarRoles;
        }
        else if (baseSpec.compInstrument == CompInstrument::pad)
        {
            compTrackLabel = "Starter Pad";
            compPreset = "pad";
            compRole = "pad";
            compRoles = padRoles;
        }
        const Id compInst = ensureSynthPart (song, compRoles, compTrackLabel, compPreset, compRole, instrumentsAdded);

        Id melodyInst = invalidId;
        if (baseSpec.includeMelody)
        {
            static constexpr std::array leadRoles { roles::Role::synthLead, roles::Role::leadGuitar };
            const char* leadPreset = (baseSpec.style == rhythm::Style::lofiChill || baseSpec.style == rhythm::Style::rnb)
                ? "bell" : "lead";
            melodyInst = ensureSynthPart (song, leadRoles, "Starter Melody", leadPreset, "synthLead", instrumentsAdded);
        }

        // Dedicated arrangement tracks per part
        const Id drumTrack = song.addTrack ("Starter Drums");
        const Id bassTrack = song.addTrack ("Starter Bass");
        const Id compTrack = song.addTrack (compTrackLabel);
        ++result.tracksCreated;
        ++result.tracksCreated;
        ++result.tracksCreated;
        Id melodyTrack = invalidId;
        if (baseSpec.includeMelody)
        {
            melodyTrack = song.addTrack ("Starter Melody");
            ++result.tracksCreated;
        }

        // Clear Chord Lane over the target arrangement range if chords are unlocked
        const double totalArrBeats = arrangementTotalBars (options.form) * barBeats;
        if (! options.apply.locks.chords)
        {
            std::vector<Id> toRemove;
            for (const auto& existing : song.chords)
                if (existing.beat < startBeat + totalArrBeats - 1e-6
                    && existing.beat + existing.lengthBeats > startBeat + 1e-6)
                    toRemove.push_back (existing.id);
            for (Id id : toRemove)
                (void) harmony::removeChord (song, id);
        }

        // Build each section in sequence
        double cursorBeat = startBeat;
        std::uint32_t sectionIndex = 0;

        for (const auto& sec : sections)
        {
            const int secBars = std::clamp (sec.bars, 1, 8);
            const double secBeats = secBars * barBeats;

            Spec secSpec = baseSpec;
            secSpec.bars = secBars;
            secSpec.bpm = bpm;
            secSpec.swing = swing;
            secSpec.energy = std::clamp (baseSpec.energy + sec.energyDelta, 0.15, 1.0);
            secSpec.density = std::clamp (baseSpec.density + sec.densityDelta, 0.15, 1.0);
            secSpec.turnaroundFill = sec.transitionFill;
            secSpec.includeMelody = baseSpec.includeMelody && sec.melody;
            // Keep main progression seed for primary sections, shift deterministically for contrasting sections
            secSpec.seed = sec.contrastChords ? (baseSpec.seed + 101u + sectionIndex * 17u)
                                              : (baseSpec.seed + sectionIndex * 7u);
            if (! lockedChords.empty())
                secSpec.fixedChords = lockedChords;

            // Keep the main progression identical across Verse/Chorus/Intro unless contrastChords is requested
            if (! sec.contrastChords && lockedChords.empty())
            {
                // Derive the primary progression once from baseSpec.seed and pin it to fixedChords
                Spec primaryRef = baseSpec;
                primaryRef.bars = secBars;
                primaryRef.turnaroundFill = sec.transitionFill;
                const auto refPack = generate (primaryRef);
                secSpec.fixedChords = refPack.chords;
            }

            const auto secPack = generate (secSpec);

            // Section marker
            if (song.addMarker (cursorBeat, sec.name) != invalidId)
                ++result.markersAdded;

            // Place section chords onto the Chord Lane (unless locked)
            if (! options.apply.locks.chords && ! secPack.chords.empty())
            {
                for (const auto& c : secPack.chords)
                {
                    if (c.beat < secBeats - 1e-6)
                    {
                        const double len = std::min (c.lengthBeats, secBeats - c.beat);
                        if (harmony::placeChord (song, c, cursorBeat + c.beat, len) != invalidId)
                            ++result.chordsWritten;
                    }
                }
            }

            auto placePartClip = [&] (Id trackId, Id patId)
            {
                const Id clipId = song.addPatternClip (trackId, patId, cursorBeat);
                if (auto* t = song.findTrack (trackId))
                {
                    for (auto& clip : t->clips)
                        if (clip.id == clipId)
                            clip.lengthBeats = secBeats;
                }
                ++result.clipsPlaced;
            };

            // 1. Drums pattern (full kit OR soft hats/perc only when hatsOnly is set)
            if (! options.apply.locks.drums && (sec.drums || sec.hatsOnly))
            {
                const Id drumPat = song.addPattern (std::string (sec.name) + " Drums");
                ++result.patternsCreated;
                rhythm::RhythmPattern drumCopy = secPack.drums;
                if (! sec.drums && sec.hatsOnly)
                {
                    // Strip kick, snare, clap, toms for airy Intro / Bridge / Outro lift
                    for (auto& [voice, steps] : drumCopy.grid.rows)
                    {
                        const bool isHatOrRide = (voice == grooves::Voice::closedHat
                                                  || voice == grooves::Voice::openHat
                                                  || voice == grooves::Voice::pedalHat
                                                  || voice == grooves::Voice::ride
                                                  || voice == grooves::Voice::shaker);
                        if (! isHatOrRide)
                            std::fill (steps.begin(), steps.end(), static_cast<std::uint8_t> (0));
                    }
                }
                rhythm::ApplyOptions rOpt;
                rOpt.applySwing = false;
                rOpt.applyBpm = false;
                rOpt.lockedVoices = options.apply.lockedDrumVoices;
                rOpt.sampleFor = options.apply.sampleFor;
                (void) rhythm::applyToProject (song, drumPat, drumCopy, rOpt);
                placePartClip (drumTrack, drumPat);
            }

            // 2. Bass pattern
            if (! options.apply.locks.bass && sec.bass && ! secPack.bassNotes.empty())
            {
                const Id bassPat = song.addPattern (std::string (sec.name) + " Bass");
                ++result.patternsCreated;
                if (auto* p = song.findPattern (bassPat))
                    p->lengthSteps = secBars * 16;
                (void) writeNotes (song, bassPat, bassInst, secPack.bassNotes);
                placePartClip (bassTrack, bassPat);
            }

            // 3. Comp pattern (Keys / Guitar / Pad)
            if (! options.apply.locks.comp && sec.comp && ! secPack.compNotes.empty())
            {
                const Id compPat = song.addPattern (std::string (sec.name) + " " + compInstrumentName (baseSpec.compInstrument));
                ++result.patternsCreated;
                if (auto* p = song.findPattern (compPat))
                    p->lengthSteps = secBars * 16;
                (void) writeNotes (song, compPat, compInst, secPack.compNotes);
                placePartClip (compTrack, compPat);
            }

            // 4. Melody pattern
            if (! options.apply.locks.melody && baseSpec.includeMelody && sec.melody
                && melodyInst != invalidId && melodyTrack != invalidId && ! secPack.melodyNotes.empty())
            {
                const Id melPat = song.addPattern (std::string (sec.name) + " Melody");
                ++result.patternsCreated;
                if (auto* p = song.findPattern (melPat))
                    p->lengthSteps = secBars * 16;
                (void) writeNotes (song, melPat, melodyInst, secPack.melodyNotes);
                placePartClip (melodyTrack, melPat);
            }

            cursorBeat += secBeats;
            ++result.sectionsBuilt;
            ++sectionIndex;
        }

        song.chordLaneShown = true;
        result.endBeat = cursorBeat;
        song.changed();
        return result;
    }
}
