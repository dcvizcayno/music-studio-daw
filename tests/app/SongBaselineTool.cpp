// Records and compares songs for the factory routing work (ADR-0215). A developer tool, not a
// test and not shipped. It never starts the app, reads its settings or loads third-party plug-ins.
//
//   ms_song_baseline dump    <song.mssong> <out.txt>
//   ms_song_baseline render  <song.mssong> <out.wav> [soundfont.sf2]
//   ms_song_baseline compare <a.wav> <b.wav>
//   ms_song_baseline clip    <source> <phrase> <role> <chain|dry> <variant[:choice]|-> <out.wav> <soundfont.sf2> [kick] [tune] [return:[variant]]
//       source: gm:<bank>:<program>, or a song's channel as <song.mssong>#<channel>#<from beat>#<to beat>.
//       Every clip is set to -23 LUFS, so versions can be compared at the same loudness.
//   ms_song_baseline chains  <signal_chains.json> [other.json]   (without the second: the built-in set)

#include "SongBaseline.h"

#include "Export.h"
#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/engine/SoundFonts.h>
#include <ms/model/Routing.h>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <cmath>
#include <cstdio>
#include <memory>

using namespace ms;

namespace
{
    int fail (const std::string& why) { std::fprintf (stderr, "%s\n", why.c_str()); return 1; }

    juce::File path (const char* text) { return juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (text)); }

    double db (double v) { return v > 0.0 ? 20.0 * std::log10 (v) : -999.0; }

    int compare (const juce::File& a, const juce::File& b)
    {
        juce::WavAudioFormat wav;
        const std::unique_ptr<juce::AudioFormatReader> ra (wav.createReaderFor (a.createInputStream().release(), true));
        const std::unique_ptr<juce::AudioFormatReader> rb (wav.createReaderFor (b.createInputStream().release(), true));
        if (ra == nullptr || rb == nullptr)
            return fail ("Cannot read both files");
        if (ra->lengthInSamples != rb->lengthInSamples || ra->numChannels != rb->numChannels || ! juce::exactlyEqual (ra->sampleRate, rb->sampleRate))
            return fail ("Different length, channels or sample rate");
        constexpr int block = 65536;
        juce::AudioBuffer<float> ba (static_cast<int> (ra->numChannels), block), bb (static_cast<int> (ra->numChannels), block);
        double peak = 0.0, worst = 0.0, sum = 0.0;
        juce::int64 worstAt = 0;
        for (juce::int64 pos = 0; pos < ra->lengthInSamples; pos += block)
        {
            const int n = static_cast<int> (std::min<juce::int64> (block, ra->lengthInSamples - pos));
            ra->read (&ba, 0, n, pos, true, true);
            rb->read (&bb, 0, n, pos, true, true);
            for (int c = 0; c < ba.getNumChannels(); ++c)
                for (int i = 0; i < n; ++i)
                {
                    const double x = static_cast<double> (ba.getSample (c, i)), d = std::abs (x - static_cast<double> (bb.getSample (c, i)));
                    peak = std::max (peak, std::abs (x));
                    sum += d * d;
                    if (d > worst) { worst = d; worstAt = pos + i; }
                }
        }
        const double count = static_cast<double> (ra->lengthInSamples) * static_cast<double> (ra->numChannels);
        std::printf ("%s peak=%.2f dBFS difference: max=%.1f dBFS at %.2f s, rms=%.1f dBFS\n", worst <= 0.0 ? "IDENTICAL" : "DIFFERENT",
                     db (peak), db (worst), static_cast<double> (worstAt) / ra->sampleRate, db (std::sqrt (sum / std::max (1.0, count))));
        return 0;
    }

    int chains (const juce::File& file, const juce::File& other)
    {
        model::chains::ChainSet user;
        const auto problems = app::signalChains::parse (file.loadFileAsString(), user);
        for (const auto& p : problems)
            std::printf ("problem: %s\n", p.toRawUTF8());
        auto factory = app::signalChains::builtIn();
        if (other != juce::File())
        {
            factory = {};
            (void) app::signalChains::parse (other.loadFileAsString(), factory);
        }
        const auto one = [] (const model::chains::Chain& c) { model::chains::ChainSet s; s.chains = { c }; return app::signalChains::toJson (s); };
        for (const auto& c : factory.chains)
        {
            const auto* mine = user.chainFor (c.role);
            std::printf ("%s\t%s\n", c.role.c_str(), mine == nullptr ? "missing" : one (*mine) == one (c) ? "same" : "different");
        }
        for (const auto& b : factory.buses)
        {
            const auto* mine = user.bus (b.id);
            const auto bus = [] (const model::chains::BusSpec& x) { model::chains::ChainSet s; s.buses = { x }; return app::signalChains::toJson (s); };
            std::printf ("bus %s\t%s\n", b.id.c_str(), mine == nullptr ? "missing" : bus (*mine) == bus (b) ? "same" : "different");
        }
        return 0;
    }

    /** One phrase per kind of part, two bars at 100 bpm. */
    std::vector<model::Note> phrase (const std::string& kind)
    {
        std::vector<model::Note> out;
        const auto note = [&out] (double at, double length, int key, float velocity = 0.75f) { out.push_back ({ model::invalidId, at, length, key, velocity }); };
        if (kind == "bass")
            for (const auto& [at, key] : { std::pair { 0.0, 33 }, { 1.0, 33 }, { 1.5, 36 }, { 2.0, 38 }, { 3.0, 38 }, { 4.0, 29 }, { 5.0, 29 }, { 5.5, 33 }, { 6.0, 31 }, { 7.0, 35 } })
                note (at, 0.9, key, 0.85f);
        else if (kind == "mute")
            for (int i = 0; i < 16; ++i) note (i * 0.5, 0.2, i < 8 ? 45 : 41, i % 4 == 0 ? 0.95f : 0.7f);
        else if (kind == "strum")
            for (int i = 0; i < 16; ++i)
            {
                int n = 0;
                for (const auto key : i < 8 ? std::vector<int> { 45, 52, 57, 60, 64 } : std::vector<int> { 41, 48, 53, 57, 60, 65 })
                    note (i * 0.5 + 0.012 * n++, 0.45, key, i % 2 == 0 ? 0.8f : 0.55f);
            }
        else if (kind == "lead")
            for (const auto& [at, length, key] : { std::tuple { 0.0, 1.0, 69 }, { 1.0, 0.5, 72 }, { 1.5, 1.5, 76 }, { 3.0, 1.0, 74 }, { 4.0, 0.5, 72 }, { 4.5, 0.5, 71 }, { 5.0, 3.0, 69 } })
                note (at, length, key);
        else if (kind == "low")
            for (const auto& [at, length, key] : { std::tuple { 0.0, 1.5, 45 }, { 1.5, 0.5, 48 }, { 2.0, 2.0, 50 }, { 4.0, 1.0, 48 }, { 5.0, 3.0, 45 } })
                note (at, length, key);
        else if (kind == "drums")
            for (int beat = 0; beat < 8; ++beat)
            {
                note (beat, 0.2, beat % 2 == 0 ? 36 : 38, 0.9f);
                note (beat, 0.2, 42, 0.6f);
                note (beat + 0.5, 0.2, 42, 0.5f);
            }
        else if (kind.rfind ("hits:", 0) == 0)   // "hits:62,63": a sixteenth-note groove on these drum keys
        {
            const auto keys = juce::StringArray::fromTokens (juce::String (kind).fromFirstOccurrenceOf (":", false, false), ",", "");
            for (int i = 0; i < 32 && ! keys.isEmpty(); ++i)
                note (i * 0.25, 0.2, keys[i % keys.size()].getIntValue(), i % 4 == 0 ? 0.95f : i % 2 == 0 ? 0.75f : 0.55f);
        }
        else if (kind.rfind ("beats:", 0) == 0)   // "beats:39": on beats two and four
            for (int i = 1; i < 8; i += 2)
                note (i, 0.25, juce::String (kind).getTrailingIntValue(), i % 4 == 1 ? 0.95f : 0.75f);
        else if (kind == "hit")
            note (0.0, 4.0, 48, 0.95f);
        else   // chords
            for (const auto& [at, keys] : { std::pair { 0.0, std::vector<int> { 57, 60, 64, 69 } }, { 4.0, std::vector<int> { 53, 57, 60, 65 } } })
                for (const auto key : keys)
                    note (at, 3.8, key, 0.65f);
        return out;
    }

    int clip (int argc, char** argv)
    {
        const std::string source = argv[2], kind = argv[3], role = argv[4], chain = argv[5], variant = argv[6];
        engine::setDefaultSoundFont (path (argv[8]).getFullPathName().toStdString());
        app::ExportOptions options;
        model::Project song;
        int channel = -1;
        if (source.rfind ("gm:", 0) == 0)
        {
            const auto parts = juce::StringArray::fromTokens (juce::String (source), ":", "");
            song.bpm = 100.0;
            const auto id = song.addInstrument ("Part", model::InstrumentKind::soundfont);
            song.findInstrument (id)->bank = parts[1].getIntValue();
            song.findInstrument (id)->program = parts[2].getIntValue();
            const auto pattern = song.addPattern ("Part");
            song.findPattern (pattern)->lengthSteps = 32;
            for (const auto& n : phrase (kind))
                song.addNote (pattern, id, n);
            song.addPatternClip (song.addTrack ("Part"), pattern, 0.0);
            channel = song.findInstrument (id)->mixerChannel;
            options.toBeat = 8.0;
        }
        else
        {
            const auto parts = juce::StringArray::fromTokens (juce::String::fromUTF8 (source.c_str()), "#", "");
            if (parts.size() != 4)
                return fail ("A song source needs a channel and two beats");
            if (const auto r = app::loadProject (path (parts[0].toRawUTF8()), song); r.failed())
                return fail (r.message());
            channel = parts[1].getIntValue();
            options.fromBeat = parts[2].getDoubleValue();
            options.toBeat = parts[3].getDoubleValue();
            for (auto& t : song.tracks)
                t.muted = t.mixerChannel != channel;
        }
        if (channel <= 0 || channel >= static_cast<int> (song.mixer.size()))
            return fail ("No such channel");
        song.mixer[static_cast<size_t> (channel)].role = role;

        model::chains::Options wanted;
        for (int i = 9; i < argc; ++i)
            if (std::string (argv[i]) == "kick")
            {
                const auto kick = song.addInstrument ("Kick", model::InstrumentKind::kick);
                const auto beat = song.addPattern ("Beat");
                song.findPattern (beat)->lengthSteps = 32;
                for (int b = 0; b < 8; ++b)
                    song.addNote (beat, kick, { model::invalidId, static_cast<double> (b), 0.25, 36, 0.9f });
                song.addPatternClip (song.addTrack ("Beat"), beat, 0.0);
                wanted.keys["kick"] = song.findInstrument (kick)->mixerChannel;
            }
        const auto& set = app::signalChains::factory();
        if (chain != "dry")
        {
            const auto colon = variant.find (':');
            const auto id = variant == "-" ? std::string() : variant.substr (0, colon);
            const auto r = model::chains::switchChain (song, set, channel, { chain, id, colon == std::string::npos ? std::string() : variant.substr (colon + 1) },
                                                       true, wanted, {}, app::signalChains::effectFacts());
            if (r.refused)
                return fail (r.notices.empty() ? "Refused" : r.notices.front());
            for (int i = 9; i < argc; ++i)
                if (const std::string a = argv[i]; a.find (':') != std::string::npos)
                {
                    const auto name = a.substr (0, a.find (':')), version = a.substr (a.find (':') + 1);
                    // A send that is silent until the user raises it is opened here, or there is nothing to hear.
                    const auto to = model::chains::factoryChannel (song, "return." + name);
                    for (auto& send : song.mixer[static_cast<size_t> (channel)].sends)
                        if (send.target == to && send.level == 0.0f)
                            send.level = juce::Decibels::decibelsToGain (-12.0f);
                    if (version.empty())
                        continue;
                    if (const auto s = model::chains::switchReturn (song, set, name, version, true, {}, app::signalChains::effectFacts()); s.refused)
                        return fail (s.notices.empty() ? "Refused" : s.notices.front());
                }
        }
        for (int i = 9; i < argc; ++i)   // Vocal PitchTune loads switched off; this turns it on, in the song's key
            if (std::string (argv[i]) == "tune")
                for (auto& m : song.mixer)
                    for (auto& e : m.effects)
                        if (e.type == "mrAutoPitch")
                            e.bypassed = false;
        options.pluginPolicy.skipAllThirdParty = true;
        options.normalize = app::Normalize::loudness;
        options.targetLufs = -23.0f;
        const auto done = app::exportSong (song, path (argv[7]), options);
        if (done.result.failed())
            return fail (done.result.message());
        std::printf ("%.2f LUFS, gain %.2f dB%s\n", static_cast<double> (done.report.integratedLufs), static_cast<double> (done.report.gainDb),
                     done.report.heldByCeiling ? ", HELD BY CEILING" : "");
        return 0;
    }
}

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juceRuntime;
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "chains" && (argc == 3 || argc == 4))
        return chains (path (argv[2]), argc == 4 ? path (argv[3]) : juce::File());
    if (mode == "clip" && argc >= 9)
        return clip (argc, argv);
    if (mode == "compare" && argc == 4)
        return compare (path (argv[2]), path (argv[3]));
    if ((mode != "dump" && mode != "render") || argc < 4)
        return fail ("Use: dump|render <song> <out>, compare <a.wav> <b.wav>, chains <file> [other]");

    model::Project song;
    if (const auto r = app::loadProject (path (argv[2]), song); r.failed())
        return fail (r.message());
    if (mode == "dump")
        return path (argv[3]).replaceWithText (juce::String::fromUTF8 (testing::describeSong (song).c_str()), false, false, "\n") ? 0 : fail ("Cannot write");

    if (argc > 4)
        engine::setDefaultSoundFont (path (argv[4]).getFullPathName().toStdString());
    app::ExportOptions options;
    options.bitDepth = 32;
    options.dither = false;
    options.pluginPolicy.skipAllThirdParty = true;
    const auto result = app::exportSong (song, path (argv[3]), options);
    for (const auto& w : result.warnings)
        std::printf ("warning: %s\n", w.c_str());
    if (result.result.failed())
        return fail (result.result.message());
    std::printf ("rendered %.1f s, %.2f LUFS, %.2f dBTP\n", result.report.seconds, static_cast<double> (result.report.integratedLufs),
                 static_cast<double> (result.report.truePeakDbtp));
    return 0;
}
