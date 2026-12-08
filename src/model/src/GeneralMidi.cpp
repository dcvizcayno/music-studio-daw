#include <ms/model/GeneralMidi.h>

#include <algorithm>
#include <array>
#include <cctype>

namespace ms::model::gm
{
    namespace
    {
        constexpr std::array<std::string_view, 128> programs { {
            "Acoustic Grand Piano", "Bright Acoustic Piano", "Electric Grand Piano", "Honky-tonk Piano",
            "Electric Piano 1", "Electric Piano 2", "Harpsichord", "Clavinet",
            "Celesta", "Glockenspiel", "Music Box", "Vibraphone", "Marimba", "Xylophone", "Tubular Bells", "Dulcimer",
            "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ", "Reed Organ", "Accordion", "Harmonica", "Tango Accordion",
            "Acoustic Guitar (nylon)", "Acoustic Guitar (steel)", "Electric Guitar (jazz)", "Electric Guitar (clean)",
            "Electric Guitar (muted)", "Overdriven Guitar", "Distortion Guitar", "Guitar Harmonics",
            "Acoustic Bass", "Electric Bass (finger)", "Electric Bass (pick)", "Fretless Bass",
            "Slap Bass 1", "Slap Bass 2", "Synth Bass 1", "Synth Bass 2",
            "Violin", "Viola", "Cello", "Contrabass", "Tremolo Strings", "Pizzicato Strings", "Orchestral Harp", "Timpani",
            "String Ensemble 1", "String Ensemble 2", "Synth Strings 1", "Synth Strings 2",
            "Choir Aahs", "Voice Oohs", "Synth Voice", "Orchestra Hit",
            "Trumpet", "Trombone", "Tuba", "Muted Trumpet", "French Horn", "Brass Section", "Synth Brass 1", "Synth Brass 2",
            "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax", "Oboe", "English Horn", "Bassoon", "Clarinet",
            "Piccolo", "Flute", "Recorder", "Pan Flute", "Blown Bottle", "Shakuhachi", "Whistle", "Ocarina",
            "Lead 1 (square)", "Lead 2 (sawtooth)", "Lead 3 (calliope)", "Lead 4 (chiff)",
            "Lead 5 (charang)", "Lead 6 (voice)", "Lead 7 (fifths)", "Lead 8 (bass + lead)",
            "Pad 1 (new age)", "Pad 2 (warm)", "Pad 3 (polysynth)", "Pad 4 (choir)",
            "Pad 5 (bowed)", "Pad 6 (metallic)", "Pad 7 (halo)", "Pad 8 (sweep)",
            "FX 1 (rain)", "FX 2 (soundtrack)", "FX 3 (crystal)", "FX 4 (atmosphere)",
            "FX 5 (brightness)", "FX 6 (goblins)", "FX 7 (echoes)", "FX 8 (sci-fi)",
            "Sitar", "Banjo", "Shamisen", "Koto", "Kalimba", "Bagpipe", "Fiddle", "Shanai",
            "Tinkle Bell", "Agogo", "Steel Drums", "Woodblock", "Taiko Drum", "Melodic Tom", "Synth Drum", "Reverse Cymbal",
            "Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone Ring", "Helicopter", "Applause", "Gunshot" } };

        constexpr std::array<std::string_view, 16> families { {
            "Piano", "Chromatic Percussion", "Organ", "Guitar", "Bass", "Strings", "Ensemble", "Brass",
            "Reed", "Pipe", "Synth Lead", "Synth Pad", "Synth Effects", "Ethnic", "Percussive", "Sound Effects" } };

        constexpr std::array<std::string_view, 47> drums { {
            "Acoustic Bass Drum", "Bass Drum 1", "Side Stick", "Acoustic Snare", "Hand Clap", "Electric Snare",
            "Low Floor Tom", "Closed Hi-Hat", "High Floor Tom", "Pedal Hi-Hat", "Low Tom", "Open Hi-Hat",
            "Low-Mid Tom", "Hi-Mid Tom", "Crash Cymbal 1", "High Tom", "Ride Cymbal 1", "Chinese Cymbal",
            "Ride Bell", "Tambourine", "Splash Cymbal", "Cowbell", "Crash Cymbal 2", "Vibraslap",
            "Ride Cymbal 2", "Hi Bongo", "Low Bongo", "Mute Hi Conga", "Open Hi Conga", "Low Conga",
            "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa", "Maracas",
            "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "Hi Wood Block",
            "Low Wood Block", "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle" } };

        std::string squash (std::string_view s)
        {
            std::string out;
            for (const auto c : s)
                if (std::isalnum (static_cast<unsigned char> (c)))
                    out.push_back (static_cast<char> (std::tolower (static_cast<unsigned char> (c))));
            return out;
        }
    }

    std::string_view programName (int program) noexcept
    {
        return program >= 0 && program < 128 ? programs[static_cast<size_t> (program)] : std::string_view {};
    }

    std::string_view familyName (int family) noexcept
    {
        return family >= 0 && family < 16 ? families[static_cast<size_t> (family)] : std::string_view {};
    }

    std::string_view drumName (int key) noexcept
    {
        return key >= 35 && key <= 81 ? drums[static_cast<size_t> (key - 35)] : std::string_view {};
    }

    const std::vector<Kit>& kits()
    {
        // Every kit in the bundled GeneralUser GS set (bank 128).
        static const std::vector<Kit> list { { 0, "Standard kit" }, { 1, "Standard 2 kit" }, { 2, "Standard 3 kit" },
                                             { 8, "Room kit" }, { 16, "Power kit" }, { 24, "Electronic kit" },
                                             { 25, "TR-808 kit" }, { 26, "Dance kit" }, { 32, "Jazz kit" },
                                             { 40, "Brush kit" }, { 48, "Orchestra kit" }, { 56, "SFX kit" },
                                             { 127, "CM-64 kit" } };
        return list;
    }

    std::string kitName (int program)
    {
        for (const auto& k : kits())
            if (k.program == program)
                return std::string (k.name);
        return "Drum kit " + std::to_string (program + 1);
    }

    std::string soundName (int bank, int program)
    {
        return bank == drumBank ? kitName (program) : std::string (programName (std::clamp (program, 0, 127)));
    }

    std::optional<int> findProgram (std::string_view name)
    {
        const auto wanted = squash (name);
        if (wanted.empty())
            return std::nullopt;
        for (int i = 0; i < 128; ++i)
            if (squash (programs[static_cast<size_t> (i)]) == wanted)
                return i;

        static const std::array<std::pair<std::string_view, int>, 20> words { {
            { "piano", 0 }, { "grandpiano", 0 }, { "electricpiano", 4 }, { "rhodes", 4 }, { "organ", 16 },
            { "guitar", 25 }, { "acousticguitar", 25 }, { "electricguitar", 27 }, { "bass", 33 },
            { "violin", 40 }, { "cello", 42 }, { "strings", 48 }, { "choir", 52 }, { "trumpet", 56 },
            { "brass", 61 }, { "sax", 65 }, { "saxophone", 65 }, { "flute", 73 }, { "pad", 89 }, { "harp", 46 } } };
        for (const auto& [word, program] : words)
            if (word == wanted)
                return program;

        // A unique program whose name contains the words.
        std::optional<int> found;
        for (int i = 0; i < 128; ++i)
            if (squash (programs[static_cast<size_t> (i)]).find (wanted) != std::string::npos)
            {
                if (found)
                    return std::nullopt;
                found = i;
            }
        return found;
    }
}
