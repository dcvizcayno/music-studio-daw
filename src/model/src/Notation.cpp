#include <ms/model/Notation.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace ms::model::notation
{
    namespace
    {
        constexpr std::array<int, 7> naturalPc { 0, 2, 4, 5, 7, 9, 11 };
        constexpr std::array<int, 7> majorSteps { 0, 2, 4, 5, 7, 9, 11 };
        constexpr std::array<const char*, 7> letterNames { "C", "D", "E", "F", "G", "A", "B" };

        // Krumhansl-Kessler key profiles (tonic first).
        constexpr std::array<double, 12> majorProfile { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        constexpr std::array<double, 12> minorProfile { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

        // The major key on each pitch class, as fifths (F sharp rather than G flat).
        constexpr std::array<int, 12> majorFifths { 0, -5, 2, -3, 4, -1, 6, 1, -4, 3, -2, 5 };

        int mod (int a, int m) noexcept { return ((a % m) + m) % m; }

        int tonicPc (int fifths) noexcept { return mod (fifths * 7, 12); }
        int tonicLetter (int fifths) noexcept { return mod (fifths * 4, 7); }

        int accidentalBetween (int pc, int letter) noexcept
        {
            auto a = mod (pc - naturalPc[static_cast<size_t> (letter)], 12);
            if (a > 6)
                a -= 12;
            return a;
        }

        std::string tonicName (int letter, int accidental)
        {
            std::string name = letterNames[static_cast<size_t> (letter)];
            if (accidental == 1)       name += " sharp";
            else if (accidental == -1) name += " flat";
            else if (accidental == 2)  name += " double sharp";
            else if (accidental == -2) name += " double flat";
            return name;
        }

        double correlation (const std::array<double, 12>& a, const std::array<double, 12>& b) noexcept
        {
            const auto ma = std::accumulate (a.begin(), a.end(), 0.0) / 12.0;
            const auto mb = std::accumulate (b.begin(), b.end(), 0.0) / 12.0;
            double num = 0.0, da = 0.0, db = 0.0;
            for (size_t i = 0; i < 12; ++i)
            {
                num += (a[i] - ma) * (b[i] - mb);
                da += (a[i] - ma) * (a[i] - ma);
                db += (b[i] - mb) * (b[i] - mb);
            }
            return da > 0.0 && db > 0.0 ? num / std::sqrt (da * db) : 0.0;
        }

        bool allowed (int value, int inBar, int perBar, bool rest) noexcept
        {
            if (rest && (value == 3 || value == 6 || value == 12))
                return false;   // rests stay undotted: easier to read
            switch (value)
            {
                case 16: return inBar == 0 && perBar % 16 == 0;
                case 12: return inBar % 4 == 0;
                case 8:  return inBar % 8 == 0 || (perBar % 8 != 0 && inBar % 4 == 0);
                case 6:
                case 4:
                case 3:  return inBar % 4 == 0;
                case 2:  return inBar % 2 == 0;
                default: return true;
            }
        }

        struct Span
        {
            int start = 0, end = 0;
            std::vector<int> keys;   // empty = rest
            std::vector<int> sources, spellings;
            std::uint8_t artic = 0;
        };
    }

    std::string keyName (Key k)
    {
        const auto fifths = std::clamp (k.fifths, -7, 7);
        if (! k.minor)
            return tonicName (tonicLetter (fifths), accidentalBetween (tonicPc (fifths), tonicLetter (fifths))) + " major";
        const auto letter = mod (tonicLetter (fifths) + 5, 7);   // the relative minor: the sixth degree
        const auto pc = mod (tonicPc (fifths) + 9, 12);
        return tonicName (letter, accidentalBetween (pc, letter)) + " minor";
    }

    Key detectKey (const std::vector<Note>& notes)
    {
        std::array<double, 12> weight {};
        for (const auto& n : notes)
            if (n.key >= 0 && n.key < 128)
                weight[static_cast<size_t> (n.key % 12)] += std::max (0.0625, std::min (n.lengthBeats, 8.0));
        if (std::all_of (weight.begin(), weight.end(), [] (double w) { return w <= 0.0; }))
            return {};

        Key best {};
        double bestScore = -2.0;
        for (int tonic = 0; tonic < 12; ++tonic)
            for (const bool minor : { false, true })
            {
                const auto& profile = minor ? minorProfile : majorProfile;
                std::array<double, 12> rotated {};
                for (int pc = 0; pc < 12; ++pc)
                    rotated[static_cast<size_t> (pc)] = profile[static_cast<size_t> (mod (pc - tonic, 12))];
                const auto score = correlation (weight, rotated);
                if (score > bestScore + 1.0e-12)
                {
                    bestScore = score;
                    const auto relativeMajor = minor ? mod (tonic + 3, 12) : tonic;
                    best = { majorFifths[static_cast<size_t> (relativeMajor)], minor };
                }
            }
        return best;
    }

    int signatureAccidental (Key k, int letter) noexcept
    {
        const auto fifths = std::clamp (k.fifths, -7, 7);
        // Sharps are added in the order F C G D A E B; flats in the reverse order.
        constexpr std::array<int, 7> sharpOrder { 3, 0, 4, 1, 5, 2, 6 };
        for (int i = 0; i < std::abs (fifths); ++i)
        {
            const auto l = fifths > 0 ? sharpOrder[static_cast<size_t> (i)] : sharpOrder[static_cast<size_t> (6 - i)];
            if (l == letter)
                return fifths > 0 ? 1 : -1;
        }
        return 0;
    }

    const char* articulationName (Articulation a) noexcept
    {
        switch (a)
        {
            case staccato:      return "Staccato";
            case tenuto:        return "Tenuto";
            case accent:        return "Accent";
            case marcato:       return "Marcato";
            case fermata:       return "Fermata";
            case staccatissimo: return "Staccatissimo";
        }
        return "";
    }

    bool applyAccidental (Note& n, AccidentalEdit edit, Key k, bool preferFlats)
    {
        int key = n.key;
        std::int8_t spelling = 0;
        if (edit == AccidentalEdit::sharp)      { key += 1; spelling = 1; }
        else if (edit == AccidentalEdit::flat)  { key -= 1; spelling = -1; }
        else
            key -= spell (n.key, k, n.spelling != 0 ? n.spelling : (preferFlats ? -1 : 0)).accidental;
        if (key < 0 || key > 127)
            return false;
        n.key = key;
        n.spelling = spelling;
        return true;
    }

    Pitch spell (int midiKey, Key k, int preference)
    {
        const auto fifths = std::clamp (k.fifths, -7, 7);
        const auto pc = mod (midiKey, 12);
        Pitch p;
        p.key = midiKey;

        // Scale notes as the key writes them.
        const auto tPc = tonicPc (fifths), tLetter = tonicLetter (fifths);
        bool found = false;
        for (size_t degree = 0; degree < 7 && ! found; ++degree)
            if (mod (tPc + majorSteps[degree], 12) == pc)
            {
                p.letter = mod (tLetter + static_cast<int> (degree), 7);
                p.accidental = accidentalBetween (pc, p.letter);
                found = true;
            }

        // In a minor key the raised seventh (the leading note) is written on the seventh letter.
        if (! found && k.minor)
        {
            const auto minorPc = mod (tPc + 9, 12), minorLetter = mod (tLetter + 5, 7);
            if (pc == mod (minorPc + 11, 12))
            {
                p.letter = mod (minorLetter + 6, 7);
                p.accidental = accidentalBetween (pc, p.letter);
                found = true;
            }
        }

        if (! found)
        {
            constexpr std::array<int, 12> sharpLetter { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
            constexpr std::array<int, 12> flatLetter { 0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };
            const bool sharps = preference != 0 ? preference > 0 : fifths >= 0;
            p.letter = (sharps ? sharpLetter : flatLetter)[static_cast<size_t> (pc)];
            p.accidental = accidentalBetween (pc, p.letter);
        }

        p.octave = (midiKey - p.accidental - naturalPc[static_cast<size_t> (p.letter)]) / 12 - 1;
        return p;
    }

    int staffPosition (const Pitch& p, Staff staff) noexcept
    {
        constexpr int trebleBottom = 4 * 7 + 2;   // E4
        constexpr int bassBottom = 2 * 7 + 4;     // G2
        return p.diatonic() - (staff == Staff::treble ? trebleBottom : bassBottom);
    }

    std::vector<Note> arrangedNotes (const Project& project, Id instrument, std::vector<NoteOrigin>* origins)
    {
        std::vector<NoteOrigin> from;
        std::vector<Note> out;
        for (const auto& track : project.tracks)
            for (const auto& clip : track.clips)
            {
                if (clip.kind != ClipKind::pattern)
                    continue;
                const auto* pattern = project.findPattern (clip.patternId);
                if (pattern == nullptr)
                    continue;
                const auto it = pattern->notes.find (instrument);
                const auto patternLength = pattern->lengthBeats();
                if (it == pattern->notes.end() || patternLength <= 0.0)
                    continue;
                const auto clipEnd = clip.endBeat();
                const auto offset = std::fmod (std::max (0.0, clip.patternOffsetBeats), patternLength);
                for (double repeat = clip.startBeat - offset; repeat < clipEnd - 1.0e-9 && out.size() < 100000; repeat += patternLength)
                    for (size_t index = 0; index < it->second.size(); ++index)
                    {
                        const auto& n = it->second[index];
                        if (n.startBeat >= patternLength)
                            continue;
                        const auto on = repeat + n.startBeat;
                        if (on >= clipEnd || on < clip.startBeat - 1.0e-9)
                            continue;
                        auto copy = n;
                        copy.startBeat = on;
                        copy.lengthBeats = std::min ({ on + std::max (0.01, n.lengthBeats), clipEnd, repeat + patternLength }) - on;
                        out.push_back (copy);
                        from.push_back ({ pattern->id, index });
                    }
            }
        std::vector<size_t> order (out.size());
        std::iota (order.begin(), order.end(), size_t { 0 });
        std::stable_sort (order.begin(), order.end(), [&out] (size_t a, size_t b) { return out[a].startBeat < out[b].startBeat; });
        std::vector<Note> sorted;
        sorted.reserve (out.size());
        if (origins != nullptr)
            origins->clear();
        for (const auto i : order)
        {
            sorted.push_back (out[i]);
            if (origins != nullptr)
                origins->push_back (from[i]);
        }
        return sorted;
    }

    Score layout (const std::vector<Note>& notes, int timeSigNumerator, int timeSigDenominator, double lengthBeats, const Options& options)
    {
        Score score;
        score.timeSigNumerator = std::clamp (timeSigNumerator, 1, 32);
        score.timeSigDenominator = timeSigDenominator == 2 || timeSigDenominator == 8 || timeSigDenominator == 16 ? timeSigDenominator : 4;
        score.sixteenthsPerBar = std::max (1, score.timeSigNumerator * 16 / score.timeSigDenominator);
        score.key = options.autoKey ? detectKey (notes) : options.key;
        if (! options.autoKey)
            for (const auto& [bar, k] : options.keyChanges)
                if (bar > 0 && (score.keyChanges.empty() || bar > score.keyChanges.back().first)
                    && ! (k == score.keyAtBar (bar)))
                    score.keyChanges.push_back ({ bar, { std::clamp (k.fifths, -7, 7), k.minor } });

        const auto lengthSixteenths = std::max (static_cast<int> (std::lround (std::max (0.0, lengthBeats) * 4.0)), 1);
        score.bars = std::clamp ((lengthSixteenths + score.sixteenthsPerBar - 1) / score.sixteenthsPerBar, 1, 2000);
        const auto total = score.bars * score.sixteenthsPerBar;

        // Notes per staff, snapped to sixteenths, as (start, end, key).
        struct Snapped { int start, end, key, source; int spelling; std::uint8_t artic; };
        std::array<std::vector<Snapped>, 2> perStaff;
        const bool useHands = options.rightHand.size() == notes.size();
        for (size_t i = 0; i < notes.size(); ++i)
        {
            const auto& n = notes[i];
            if (n.key < 0 || n.key > 127)
                continue;
            const auto start = static_cast<int> (std::lround (std::max (0.0, n.startBeat) * 4.0));
            if (start >= total)
                continue;
            const auto end = std::clamp (static_cast<int> (std::lround ((n.startBeat + n.lengthBeats) * 4.0)), start + 1, total);
            const bool right = useHands ? options.rightHand[i] : n.key >= options.splitKey;
            perStaff[right ? 0 : 1].push_back ({ start, end, n.key, static_cast<int> (i), n.spelling, n.articulations });
        }

        for (size_t s = 0; s < 2; ++s)
        {
            auto& list = perStaff[s];
            std::sort (list.begin(), list.end(), [] (const auto& a, const auto& b) { return a.start != b.start ? a.start < b.start : a.key < b.key; });

            // One voice: chords of notes that start together, cut at the next start.
            std::vector<Span> spans;
            int cursor = 0;
            for (size_t i = 0; i < list.size();)
            {
                const auto start = list[i].start;
                Span chord { start, start, {}, {}, {}, 0 };
                size_t j = i;
                for (; j < list.size() && list[j].start == start; ++j)
                {
                    chord.end = std::max (chord.end, list[j].end);
                    chord.artic |= list[j].artic;
                    if (std::find (chord.keys.begin(), chord.keys.end(), list[j].key) == chord.keys.end())
                    {
                        chord.keys.push_back (list[j].key);
                        chord.sources.push_back (list[j].source);
                        chord.spellings.push_back (list[j].spelling);
                    }
                }
                if (j < list.size())
                    chord.end = std::min (chord.end, list[j].start);
                if (start > cursor)
                    spans.push_back ({ cursor, start, {}, {}, {}, 0 });
                spans.push_back (chord);
                cursor = chord.end;
                i = j;
            }
            if (cursor < total)
                spans.push_back ({ cursor, total, {}, {}, {}, 0 });

            // Split into bars and written values.
            auto& events = score.staves[s];
            constexpr std::array<int, 8> values { 16, 12, 8, 6, 4, 3, 2, 1 };
            for (const auto& span : spans)
            {
                const bool rest = span.keys.empty();
                for (int pos = span.start; pos < span.end;)
                {
                    const auto bar = pos / score.sixteenthsPerBar;
                    const auto inBar = pos % score.sixteenthsPerBar;
                    const auto barEnd = (bar + 1) * score.sixteenthsPerBar;
                    const auto room = std::min (span.end, barEnd) - pos;

                    Event e;
                    e.bar = bar;
                    e.position = inBar;
                    e.rest = rest;
                    if (rest && inBar == 0 && room == score.sixteenthsPerBar)
                        e.sixteenths = score.sixteenthsPerBar;   // a whole-bar rest, whatever the metre
                    else
                        for (const auto v : values)
                            if (v <= room && allowed (v, inBar, score.sixteenthsPerBar, rest))
                            {
                                e.sixteenths = v;
                                break;
                            }
                    if (! rest)
                    {
                        std::vector<size_t> order (span.keys.size());
                        std::iota (order.begin(), order.end(), size_t { 0 });
                        std::sort (order.begin(), order.end(), [&span] (size_t a, size_t b) { return span.keys[a] < span.keys[b]; });
                        for (const auto k : order)
                        {
                            const auto pref = span.spellings[k] != 0 ? span.spellings[k] : (options.preferFlats ? -1 : 0);
                            auto pitch = spell (span.keys[k], score.keyAtBar (bar), pref);
                            pitch.source = span.sources[k];
                            e.pitches.push_back (pitch);
                        }
                        e.tiedToNext = pos + e.sixteenths < span.end;
                        if (pos == span.start)
                            e.articulations = span.artic;
                    }
                    events.push_back (std::move (e));
                    pos += events.back().sixteenths;
                }
            }

            // Accidentals: printed when a letter in that octave differs from the signature
            // or from an earlier note in the same bar. Tied continuations print none.
            std::map<int, int> state;
            int stateBar = -1;
            bool continuing = false;
            for (auto& e : events)
            {
                if (e.bar != stateBar)
                {
                    state.clear();
                    stateBar = e.bar;
                }
                e.shownAccidental.assign (e.pitches.size(), noAccidental);
                for (size_t i = 0; i < e.pitches.size(); ++i)
                {
                    const auto& p = e.pitches[i];
                    const auto it = state.find (p.diatonic());
                    const auto current = it != state.end() ? it->second : signatureAccidental (score.keyAtBar (e.bar), p.letter);
                    if (continuing)
                    {
                        state[p.diatonic()] = p.accidental;
                        continue;
                    }
                    if (p.accidental != current)
                        e.shownAccidental[i] = p.accidental;
                    state[p.diatonic()] = p.accidental;
                }
                continuing = e.tiedToNext;
            }
        }
        return score;
    }
}
