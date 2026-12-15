#include <ms/model/Scales.h>

#include <ms/model/GeneralMidi.h>
#include <ms/model/Project.h>
#include <ms/model/SongInfo.h>

#include <algorithm>
#include <cctype>

namespace ms::model::scale
{
    namespace
    {
        constexpr std::array<int, 7> majorSteps { 0, 2, 4, 5, 7, 9, 11 };
        constexpr std::array<int, 7> minorSteps { 0, 2, 3, 5, 7, 8, 10 };
        constexpr std::array<std::array<int, 7>, modeCount> modeSteps { {
            majorSteps,
            minorSteps,
            { 0, 2, 3, 5, 7, 8, 11 },   // harmonic minor
            { 0, 2, 3, 5, 7, 9, 11 },   // melodic minor
            { 0, 2, 3, 5, 7, 9, 10 },   // Dorian
            { 0, 1, 3, 5, 7, 8, 10 },   // Phrygian
            { 0, 2, 4, 6, 7, 9, 11 },   // Lydian
            { 0, 2, 4, 5, 7, 9, 10 },   // Mixolydian
            { 0, 1, 3, 5, 6, 8, 10 },   // Locrian
            { 0, 1, 4, 5, 7, 8, 10 }    // Phrygian dominant
        } };
        constexpr const char* modeNames[modeCount] { "Major", "Minor", "Harmonic minor", "Melodic minor", "Dorian",
                                                     "Phrygian", "Lydian", "Mixolydian", "Locrian", "Phrygian dominant" };
        // How each name is written after the tonic in a key ("D Dorian", "A harmonic minor").
        constexpr const char* modeKeyNames[modeCount] { "major", "minor", "harmonic minor", "melodic minor", "Dorian",
                                                        "Phrygian", "Lydian", "Mixolydian", "Locrian", "Phrygian dominant" };

        int modeIndex (Mode m) noexcept
        {
            const auto i = static_cast<int> (m);
            return i >= 0 && i < modeCount ? i : 0;
        }

        // Key signatures of the 24 keys as songKeys() spells them (Gb major and D#m are written F# and Ebm).
        constexpr std::array<int, 12> majorFifths { 0, -5, 2, -3, 4, -1, 6, 1, -4, 3, -2, 5 };
        constexpr std::array<int, 12> minorFifths { -3, 4, -1, -6, 1, -4, 3, -2, 5, 0, -5, 2 };

        constexpr int pc (int midi) noexcept { return ((midi % 12) + 12) % 12; }

        int intoRange (int midi) noexcept
        {
            while (midi < 0) midi += 12;
            while (midi > 127) midi -= 12;
            return midi;
        }

        std::string lower (std::string_view s)
        {
            std::string out;
            for (const char c : s)
                out += static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
            return out;
        }
    }

    const std::array<int, 7>& intervals (Mode m) noexcept
    {
        return modeSteps[static_cast<size_t> (modeIndex (m))];
    }

    std::uint16_t pitchClassMask (std::optional<SongKey> key) noexcept
    {
        if (! key)
            return 0x0FFFu;
        std::uint16_t mask = 0;
        const int r = pc (key->tonic);
        for (const int iv : intervals (key->mode))
            mask |= static_cast<std::uint16_t> (1u << ((r + iv) % 12));
        return mask;
    }

    std::string modeName (Mode m) { return modeNames[modeIndex (m)]; }

    std::string modeMood (Mode m)
    {
        switch (m)
        {
            case Mode::major: return "Bright and settled";
            case Mode::minor: return "Dark and inward";
            case Mode::harmonicMinor: return "Minor with a raised 7th: a strong pull home, an exotic step";
            case Mode::melodicMinor: return "Minor with a raised 6th and 7th: smooth and modern";
            case Mode::dorian: return "Minor with a raised 6th: soulful, folk and funk";
            case Mode::phrygian: return "Minor with a lowered 2nd: dark and Spanish-tinged";
            case Mode::lydian: return "Major with a raised 4th: dreamy and floating";
            case Mode::mixolydian: return "Major with a lowered 7th: loose, rock and blues";
            case Mode::locrian: return "Diminished tonic: unstable, rarely a home";
            case Mode::phrygianDominant: return "Major third over a lowered 2nd: flamenco and Middle Eastern colour";
        }
        return {};
    }

    bool hasMinorThird (Mode m) noexcept { return intervals (m)[2] == 3; }

    std::optional<SongKey> parseSongKey (std::string_view raw)
    {
        std::string s;
        for (size_t i = 0; i < raw.size(); ++i)
        {
            // The Unicode sharp (U+266F) and flat (U+266D) signs, as UTF-8.
            if (i + 2 < raw.size() && static_cast<unsigned char> (raw[i]) == 0xE2 && static_cast<unsigned char> (raw[i + 1]) == 0x99)
            {
                const auto third = static_cast<unsigned char> (raw[i + 2]);
                if (third == 0xAF) { s += '#'; i += 2; continue; }
                if (third == 0xAD) { s += 'b'; i += 2; continue; }
            }
            if (raw[i] != ' ' && raw[i] != '\t')
                s += raw[i];
        }
        if (s.empty())
            return std::nullopt;

        static constexpr int letterPc[] { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
        const auto letter = static_cast<char> (std::toupper (static_cast<unsigned char> (s[0])));
        if (letter < 'A' || letter > 'G')
            return std::nullopt;
        int tonic = letterPc[letter - 'A'];
        size_t at = 1;
        if (at < s.size() && s[at] == '#') { ++tonic; ++at; }
        else if (at < s.size() && s[at] == 'b') { --tonic; ++at; }

        const auto rest = s.substr (at);
        const auto low = lower (rest);
        Mode mode;
        if (rest.empty() || rest == "M" || low == "maj" || low == "major" || low == "ionian")
            mode = Mode::major;
        else if (rest == "m" || low == "min" || low == "minor" || low == "-" || low == "aeolian"
                 || low == "naturalminor" || low == "natminor")
            mode = Mode::minor;
        else
        {
            // The other modes, written out (spaces were removed above): "Dorian", "harmonic minor"...
            int found = -1;
            for (int i = 2; i < modeCount; ++i)
            {
                std::string name;
                for (const char* c = modeKeyNames[i]; *c != '\0'; ++c)
                    if (*c != ' ')
                        name += static_cast<char> (std::tolower (static_cast<unsigned char> (*c)));
                if (low == name)
                    found = i;
            }
            if (low == "harmonicm" || low == "harm" || low == "hm") found = static_cast<int> (Mode::harmonicMinor);
            if (low == "melodicm" || low == "mm") found = static_cast<int> (Mode::melodicMinor);
            if (found < 0)
                return std::nullopt;
            mode = static_cast<Mode> (found);
        }
        return SongKey { pc (tonic), mode };
    }

    int keySignatureFifths (SongKey k) noexcept
    {
        const auto t = pc (k.tonic);
        switch (k.mode)
        {
            case Mode::major: return majorFifths[static_cast<size_t> (t)];
            case Mode::minor:
            case Mode::harmonicMinor:
            case Mode::melodicMinor: return minorFifths[static_cast<size_t> (t)];
            case Mode::phrygianDominant: return minorFifths[static_cast<size_t> (pc (t + 5))];
            case Mode::dorian: return majorFifths[static_cast<size_t> (pc (t - 2))];
            case Mode::phrygian: return majorFifths[static_cast<size_t> (pc (t - 4))];
            case Mode::lydian: return majorFifths[static_cast<size_t> (pc (t - 5))];
            case Mode::mixolydian: return majorFifths[static_cast<size_t> (pc (t - 7))];
            case Mode::locrian: return majorFifths[static_cast<size_t> (pc (t - 11))];
        }
        return 0;
    }

    std::string songKeyText (SongKey k)
    {
        static constexpr const char* majors[] { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        static constexpr const char* minors[] { "Cm", "C#m", "Dm", "Ebm", "Em", "Fm", "F#m", "Gm", "G#m", "Am", "Bbm", "Bm" };
        if (k.mode == Mode::major) return majors[pc (k.tonic)];
        if (k.mode == Mode::minor) return minors[pc (k.tonic)];
        // Other modes: the tonic spelled for the mode's signature, then the mode written out.
        static constexpr const char* sharps[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        static constexpr const char* flats[] { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        const auto i = static_cast<size_t> (pc (k.tonic));
        return std::string (keySignatureFifths (k) < 0 ? flats[i] : sharps[i]) + " " + modeKeyNames[modeIndex (k.mode)];
    }

    std::string pitchClassName (int pitchClass, SongKey k)
    {
        static constexpr const char* sharps[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        static constexpr const char* flats[] { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        const auto i = static_cast<size_t> (pc (pitchClass));
        return keySignatureFifths (k) < 0 ? flats[i] : sharps[i];
    }

    std::string songKeyName (SongKey k)
    {
        // The tonic as the key itself writes it (so Ebm reads "Eb minor", C#m "C# minor").
        auto text = songKeyText (k);
        if (k.mode == Mode::minor)
            text.pop_back();
        if (k.mode != Mode::major && k.mode != Mode::minor)
            return text;
        return text + (k.mode == Mode::major ? " major" : " minor");
    }

    int degreeOf (int midiKey, SongKey k) noexcept
    {
        const auto rel = pc (midiKey - k.tonic);
        const auto& steps = intervals (k.mode);
        for (int d = 0; d < 7; ++d)
            if (steps[static_cast<size_t> (d)] == rel)
                return d;
        return -1;
    }

    bool inKey (int midiKey, SongKey k) noexcept { return degreeOf (midiKey, k) >= 0; }
    bool isTonic (int midiKey, SongKey k) noexcept { return pc (midiKey - k.tonic) == 0; }

    int snapToKey (int midiKey, SongKey k, bool preferUp) noexcept
    {
        midiKey = std::clamp (midiKey, 0, 127);
        if (inKey (midiKey, k))
            return midiKey;
        // The nearest key note, a semitone away in every scale here except at the ends of the
        // MIDI range next to a gap of three semitones (harmonic minor, Phrygian dominant).
        for (int d = 1; d <= 3; ++d)
        {
            const int first = preferUp ? midiKey + d : midiKey - d;
            const int second = preferUp ? midiKey - d : midiKey + d;
            if (first >= 0 && first <= 127 && inKey (first, k))
                return first;
            if (second >= 0 && second <= 127 && inKey (second, k))
                return second;
        }
        return midiKey;
    }

    int stepInKey (int midiKey, SongKey k, int steps) noexcept
    {
        int note = std::clamp (midiKey, 0, 127);
        const int dir = steps > 0 ? 1 : -1;
        for (int i = 0; i != steps; i += dir)
        {
            int next = note + dir;
            while (next >= 0 && next <= 127 && ! inKey (next, k))
                next += dir;
            if (next < 0 || next > 127)
                return note;
            note = next;
        }
        return note;
    }

    int moveToKey (int midiKey, SongKey from, SongKey to) noexcept
    {
        int shift = pc (to.tonic - from.tonic);
        if (shift > 6)
            shift -= 12;
        const auto degree = degreeOf (midiKey, from);
        if (degree < 0 || from.mode == to.mode)
            return intoRange (midiKey + shift);
        const auto rel = pc (midiKey - from.tonic);
        const auto tonicBelow = midiKey - rel;   // the old tonic at or below the note
        return intoRange (tonicBelow + shift + intervals (to.mode)[static_cast<size_t> (degree)]);
    }

    std::vector<int> chordOnDegree (int degree, SongKey k, int nearMidi, int notes)
    {
        degree = ((degree % 7) + 7) % 7;
        notes = std::clamp (notes, 1, 7);
        const auto& steps = intervals (k.mode);
        // The root: the note of this degree at or below nearMidi (within an octave).
        int root = std::clamp (nearMidi, 0, 127);
        while (root > 0 && pc (root - k.tonic) != steps[static_cast<size_t> (degree)])
            --root;
        if (pc (root - k.tonic) != steps[static_cast<size_t> (degree)])
            root += pc (k.tonic + steps[static_cast<size_t> (degree)] - root);

        std::vector<int> out;
        for (int i = 0; i < notes; ++i)
        {
            const int d = degree + 2 * i;   // every other scale note: stacked thirds
            const int octaves = d / 7;
            const int rel = steps[static_cast<size_t> (d % 7)] - steps[static_cast<size_t> (degree)] + 12 * octaves;
            out.push_back (root + rel);
        }
        while (! out.empty() && out.back() > 127)
            for (auto& n : out)
                n -= 12;
        while (! out.empty() && out.front() < 0)
            for (auto& n : out)
                n += 12;
        return out;
    }

    namespace
    {
        /** Semitones of the chord's third, fifth and seventh above its root. */
        struct Quality { int third, fifth, seventh; };

        Quality qualityOn (int degree, SongKey k)
        {
            const auto c = chordOnDegree (degree, k, 60, 4);
            return { c[1] - c[0], c[2] - c[0], c[3] - c[0] };
        }
    }

    std::string chordNameOnDegree (int degree, SongKey k, int notes)
    {
        degree = ((degree % 7) + 7) % 7;
        const auto q = qualityOn (degree, k);
        const auto root = pitchClassName (k.tonic + intervals (k.mode)[static_cast<size_t> (degree)], k);
        const bool minor3 = q.third == 3, dim5 = q.fifth == 6, aug5 = q.fifth == 8;
        if (notes < 4)
            return root + (dim5 ? (minor3 ? "dim" : "b5") : aug5 ? "aug" : minor3 ? "m" : "");
        if (dim5 && minor3)
            return root + (q.seventh == 9 ? "dim7" : "m7b5");
        if (aug5)
            return root + (q.seventh == 11 ? "maj7#5" : "7#5");
        if (minor3)
            return root + (q.seventh == 11 ? "mMaj7" : "m7");
        return root + (q.seventh == 11 ? "maj7" : "7");
    }

    std::string romanNumeral (int degree, SongKey k, int notes)
    {
        static constexpr const char* upper[] { "I", "II", "III", "IV", "V", "VI", "VII" };
        static constexpr const char* lowerCase[] { "i", "ii", "iii", "iv", "v", "vi", "vii" };
        degree = ((degree % 7) + 7) % 7;
        const auto q = qualityOn (degree, k);
        const bool minor3 = q.third == 3, dim5 = q.fifth == 6, aug5 = q.fifth == 8;
        std::string out = minor3 ? lowerCase[degree] : upper[degree];
        if (dim5 && minor3)
            out += notes < 4 ? "\xC2\xB0" : (q.seventh == 9 ? "\xC2\xB0" "7" : "\xC3\xB8" "7");   // diminished, or half-diminished slashed o
        else if (aug5)
            out += notes >= 4 ? (q.seventh == 11 ? "+maj7" : "+7") : "+";
        else if (notes >= 4)
            out += q.seventh == 11 ? "maj7" : "7";
        return out;
    }

    std::optional<SongKey> songKeyOf (const Project& p)
    {
        return parseSongKey (p.info[SongField::key]);
    }

    bool isPitched (const Project& p, Id instrumentId)
    {
        const auto* inst = p.findInstrument (instrumentId);
        if (inst == nullptr)
            return false;
        if (isDrum (inst->kind))
            return false;
        return ! (inst->kind == InstrumentKind::soundfont && inst->bank == gm::drumBank);
    }

    int moveSongToKey (Project& p, SongKey from, SongKey to)
    {
        int moved = 0;
        for (auto& pattern : p.patterns)
            for (auto& [inst, list] : pattern.notes)
            {
                if (! isPitched (p, inst))
                    continue;
                for (auto& n : list)
                {
                    const auto next = moveToKey (n.key, from, to);
                    if (next != n.key)
                    {
                        n.key = next;
                        ++moved;
                    }
                }
            }
        p.info[SongField::key] = songKeyText (to);
        return moved;
    }
}
