// Records and compares songs for the factory routing work (ADR-0215). A developer tool, not a
// test and not shipped. It never starts the app, reads its settings or loads third-party plug-ins.
//
//   ms_song_baseline dump    <song.mssong> <out.txt>
//   ms_song_baseline render  <song.mssong> <out.wav> [soundfont.sf2]
//   ms_song_baseline compare <a.wav> <b.wav>
//   ms_song_baseline chains  <signal_chains.json> [other.json]   (without the second: the built-in set)

#include "SongBaseline.h"

#include "Export.h"
#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/engine/SoundFonts.h>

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
}

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juceRuntime;
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "chains" && (argc == 3 || argc == 4))
        return chains (path (argv[2]), argc == 4 ? path (argv[3]) : juce::File());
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
