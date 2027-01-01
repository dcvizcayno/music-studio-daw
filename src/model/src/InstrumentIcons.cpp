#include <ms/model/InstrumentIcons.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <string>

namespace ms::model::icons
{
    namespace
    {
        using F = Family;

        constexpr std::array<Icon, 48> table { {
            { "lead-vocal", F::vocals, "Lead vocal" },
            { "backing-vocals", F::vocals, "Backing vocals" },
            { "vocal-double", F::vocals, "Vocal double" },
            { "vocal-stack", F::vocals, "Vocal stack" },
            { "harmony", F::vocals, "Harmony" },
            { "high-harmony", F::vocals, "High harmony" },
            { "low-harmony", F::vocals, "Low harmony" },
            { "duet", F::vocals, "Duet" },
            { "choir", F::vocals, "Choir" },
            { "ad-libs", F::vocals, "Ad-libs" },
            { "spoken-word", F::vocals, "Spoken word" },
            { "rap-vocal", F::vocals, "Rap vocal" },
            { "drum-kit", F::drums, "Drum kit" },
            { "kick", F::drums, "Kick" },
            { "snare", F::drums, "Snare" },
            { "clap", F::drums, "Clap" },
            { "closed-hi-hat", F::drums, "Closed hi-hat" },
            { "open-hi-hat", F::drums, "Open hi-hat" },
            { "rack-tom", F::drums, "Rack tom" },
            { "floor-tom", F::drums, "Floor tom" },
            { "crash", F::drums, "Crash" },
            { "ride", F::drums, "Ride" },
            { "tambourine", F::drums, "Tambourine" },
            { "shaker", F::drums, "Shaker" },
            { "acoustic-guitar", F::guitars, "Acoustic guitar" },
            { "electric-guitar", F::guitars, "Electric guitar" },
            { "banjo", F::guitars, "Banjo" },
            { "mandolin", F::guitars, "Mandolin" },
            { "ukulele", F::guitars, "Ukulele" },
            { "lyre", F::guitars, "Lyre" },
            { "harp", F::guitars, "Harp" },
            { "piano", F::keys, "Piano" },
            { "grand-piano", F::keys, "Grand piano" },
            { "electric-piano", F::keys, "Electric piano" },
            { "organ", F::keys, "Organ" },
            { "synth-lead", F::synths, "Synth lead" },
            { "synth-pad", F::synths, "Synth pad" },
            { "bass-guitar", F::bass, "Bass guitar" },
            { "upright-bass", F::bass, "Upright bass" },
            { "strings", F::strings, "Strings" },
            { "violin", F::strings, "Violin" },
            { "cello", F::strings, "Cello" },
            { "trumpet", F::brass, "Trumpet" },
            { "trombone", F::brass, "Trombone" },
            { "french-horn", F::brass, "French horn" },
            { "flute", F::winds, "Flute" },
            { "clarinet", F::winds, "Clarinet" },
            { "saxophone", F::winds, "Saxophone" },
        } };

        /** Lower case with separators turned into spaces, so "Hi-Hat_2" reads "hi hat 2". */
        std::string normalise (std::string_view s)
        {
            std::string out (s);
            for (auto& c : out)
            {
                c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
                if (c == '-' || c == '_' || c == '.' || c == '/')
                    c = ' ';
            }
            return out;
        }

        /** True when `word` (a word or a phrase) appears with no letter on either side. */
        bool hasWord (const std::string& text, std::string_view word)
        {
            for (auto at = text.find (word); at != std::string::npos; at = text.find (word, at + 1))
            {
                const bool startOk = at == 0 || ! std::isalpha (static_cast<unsigned char> (text[at - 1]));
                const auto end = at + word.size();
                const bool endOk = end >= text.size() || ! std::isalpha (static_cast<unsigned char> (text[end]));
                if (startOk && endOk)
                    return true;
            }
            return false;
        }

        struct Rule
        {
            std::initializer_list<std::string_view> words;
            std::string_view icon;
        };

        // Most specific first: "rap vox" before "vox", "floor tom" before "tom", "bass guitar"
        // before "guitar", "upright bass" before "bass". "double bass" comes before the vocal
        // "double" (audit M9).
        const Rule rules[] {
            { { "double bass", "contrabass" }, "upright-bass" },
            { { "rap", "rapper", "mc", "verse rap" }, "rap-vocal" },
            { { "ad lib", "ad libs", "adlib", "adlibs" }, "ad-libs" },
            { { "spoken", "spoken word", "narration", "voiceover", "voice over", "talk" }, "spoken-word" },
            { { "high harmony", "harmony high", "harm hi", "hi harm" }, "high-harmony" },
            { { "low harmony", "harmony low", "harm lo", "lo harm" }, "low-harmony" },
            { { "harmony", "harmonies", "harm", "harms" }, "harmony" },
            { { "double", "dbl", "vox dbl", "doubles" }, "vocal-double" },
            { { "stack", "stacks", "vocal stack" }, "vocal-stack" },
            { { "duet" }, "duet" },
            { { "choir", "chorus vox", "gospel" }, "choir" },
            { { "bgv", "bgvs", "backing", "backings", "backing vocal", "backing vocals", "bvs", "oohs", "aahs" }, "backing-vocals" },
            { { "vox", "vocal", "vocals", "voice", "lead vox", "lead vocal", "singer", "vln vox" }, "lead-vocal" },
            { { "floor tom", "floor" }, "floor-tom" },
            { { "tom", "toms", "rack tom", "hi tom", "mid tom" }, "rack-tom" },
            { { "open hat", "open hh", "ohh", "open hi hat", "open hihat", "hat open", "hi hat open", "hh open" }, "open-hi-hat" },
            { { "hat", "hats", "hh", "hi hat", "hihat", "hihats", "chh", "closed hat" }, "closed-hi-hat" },
            { { "crash", "cymbal", "cymbals", "overhead", "overheads", "oh", "china", "splash" }, "crash" },
            { { "ride" }, "ride" },
            { { "tambourine", "tamb", "tambo" }, "tambourine" },
            { { "shaker", "shakers", "maraca", "maracas", "cabasa" }, "shaker" },
            { { "clap", "claps", "snap", "snaps" }, "clap" },
            { { "snare", "snr", "sd", "rim", "rimshot" }, "snare" },
            { { "kick", "kik", "bd", "bass drum", "808 kick" }, "kick" },
            { { "drums", "drum", "kit", "drum kit", "beat", "breakbeat", "loop" }, "drum-kit" },
            { { "upright bass", "acoustic bass" }, "upright-bass" },   // after "bass drum": "Acoustic Bass Drum" is a kick
            { { "bass", "bass guitar", "sub", "808", "synth bass", "bassline" }, "bass-guitar" },
            { { "grand", "grand piano", "concert piano" }, "grand-piano" },
            { { "electric piano", "e piano", "epiano", "rhodes", "wurli", "wurlitzer" }, "electric-piano" },
            { { "piano", "pno", "upright piano" }, "piano" },
            { { "ukulele", "uke" }, "ukulele" },
            { { "banjo" }, "banjo" },
            { { "mandolin", "mando" }, "mandolin" },
            { { "lyre" }, "lyre" },
            { { "harp" }, "harp" },
            { { "electric guitar", "elec guitar", "e guitar", "egtr", "lead guitar", "rhythm guitar", "dist guitar", "strat", "tele" }, "electric-guitar" },
            { { "guitar", "guitars", "gtr", "acoustic", "ac gtr", "nylon", "steel" }, "acoustic-guitar" },
            { { "ep", "keys" }, "electric-piano" },   // after "piano": "Piano Keys" is a piano
            { { "organ", "hammond", "b3" }, "organ" },
            { { "pad", "pads", "atmos", "ambient", "texture" }, "synth-pad" },
            { { "synth", "lead", "pluck", "arp", "saw", "synths" }, "synth-lead" },
            { { "violin", "violins", "vln", "fiddle", "viola" }, "violin" },
            { { "cello", "cellos", "vc" }, "cello" },
            { { "strings", "string", "orchestra", "ensemble", "str" }, "strings" },
            { { "trumpet", "trumpets", "tpt", "flugelhorn" }, "trumpet" },
            { { "trombone", "trombones", "tbn", "bone" }, "trombone" },
            { { "horn", "horns", "french horn", "brass" }, "french-horn" },
            { { "flute", "flutes", "fl", "piccolo", "whistle" }, "flute" },
            { { "clarinet", "clarinets", "cl" }, "clarinet" },
            { { "sax", "saxophone", "alto", "tenor", "bari" }, "saxophone" },
        };
    }

    std::span<const Icon> all() noexcept { return table; }

    Icon find (std::string_view id) noexcept
    {
        // Six icons were first named with a "daw-" prefix; the old ids still resolve.
        if (id.starts_with ("daw-"))
            id.remove_prefix (4);
        for (const auto& icon : table)
            if (icon.id == id)
                return icon;
        return {};
    }

    const char* familyName (Family f) noexcept
    {
        switch (f)
        {
            case F::vocals: return "Vocals";
            case F::drums: return "Drums";
            case F::guitars: return "Guitars";
            case F::keys: return "Keys";
            case F::synths: return "Synths";
            case F::bass: return "Bass";
            case F::strings: return "Strings";
            case F::brass: return "Brass";
            case F::winds: return "Winds";
        }
        return "";
    }

    Icon forName (std::string_view name) noexcept
    {
        const auto text = normalise (name);
        if (text.empty())
            return {};
        for (const auto& rule : rules)
            if (std::any_of (rule.words.begin(), rule.words.end(), [&] (auto w) { return hasWord (text, w); }))
                return find (rule.icon);
        return {};
    }

    Icon forRole (roles::Role role) noexcept
    {
        using R = roles::Role;
        switch (role)
        {
            case R::leadVocal: return find ("lead-vocal");
            case R::backingVocal: return find ("backing-vocals");
            case R::kick: return find ("kick");
            case R::snare: return find ("snare");
            case R::clap: case R::snap: return find ("clap");
            case R::hiHat: return find ("closed-hi-hat");
            case R::openHat: return find ("open-hi-hat");
            case R::toms: return find ("rack-tom");
            case R::ride: return find ("ride");
            case R::cymbals: return find ("crash");
            case R::percussion: case R::tambourine: return find ("tambourine");
            case R::shaker: return find ("shaker");
            case R::conga: return find ("floor-tom");
            case R::bongo: return find ("rack-tom");
            case R::room: case R::drumBus: return find ("drum-kit");
            case R::bass: case R::sub: case R::synthBass: return find ("bass-guitar");
            case R::piano: return find ("piano");
            case R::keys: return find ("electric-piano");
            case R::organ: return find ("organ");
            case R::pad: return find ("synth-pad");
            case R::synthLead: case R::pluck: return find ("synth-lead");
            case R::acousticGuitar: return find ("acoustic-guitar");
            case R::electricGuitar: case R::leadGuitar: return find ("electric-guitar");
            case R::strings: return find ("strings");
            case R::brass: return find ("trumpet");
            case R::woodwind: return find ("flute");
            case R::acousticPiano: return find ("grand-piano");
            case R::classicalNylon: case R::dreadnoughtSteel: case R::auditoriumGuitar:
            case R::concertGuitar: case R::parlorGuitar: return find ("acoustic-guitar");
            case R::mutedGuitar: case R::electricGuitarS: case R::electricGuitarT: return find ("electric-guitar");
            case R::violins: case R::violas: return find ("violin");
            case R::cellos: return find ("cello");
            case R::trumpets: return find ("trumpet");
            case R::trombones: return find ("trombone");
            case R::saxophones: return find ("saxophone");
            case R::flutes: return find ("flute");
            case R::clarinets: case R::oboes: case R::bassoons: return find ("clarinet");
            case R::fx: case R::none: break;
        }
        return {};
    }

    Icon forSampleCategory (samples::Category category) noexcept
    {
        using C = samples::Category;
        switch (category)
        {
            case C::kick: return find ("kick");
            case C::snare: return find ("snare");
            case C::clap: return find ("clap");
            case C::closedHat: return find ("closed-hi-hat");
            case C::openHat: return find ("open-hi-hat");
            case C::tom: return find ("rack-tom");
            case C::cymbal: return find ("crash");
            case C::ride: return find ("ride");
            case C::percussion: case C::cowbell: return find ("tambourine");
            case C::loop: return find ("drum-kit");
            case C::other: break;
        }
        return {};
    }

    Icon forPart (std::string_view name, roles::Role role) noexcept
    {
        if (const auto byName = forName (name); byName.valid())
            return byName;
        return forRole (role);
    }

    Icon forChannel (const Project& project, int channel)
    {
        if (channel <= 0 || channel >= static_cast<int> (project.mixer.size()))
            return {};
        const auto& ch = project.mixer[static_cast<size_t> (channel)];
        // A role set by hand says what the user meant; it wins over a name guess.
        const auto role = roles::channelRole (project, channel);
        if (! role.guessed)
            if (const auto byRole = forRole (role.role); byRole.valid())
                return byRole;
        return forPart (ch.name, role.role);
    }

    Icon forTrack (const Project& project, const Track& track)
    {
        if (const auto byName = forName (track.name); byName.valid())
            return byName;
        if (track.kind == TrackKind::folder)
            return {};
        return forChannel (project, track.mixerChannel);
    }

    Icon forInstrument (const Instrument& instrument, RoleRules roleRules)
    {
        return forPart (instrument.name, roles::guessFromInstrument (instrument, roleRules));
    }
}
