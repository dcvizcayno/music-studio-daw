#include "AnalysisTools.h"
#include "MixAnalysis.h"

#include <ms/assistant/SongTools.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <random>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;

    /** A folder of test WAVs, removed afterwards (unique, so parallel tests never collide). */
    struct Folder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-analysis-" + juce::Uuid().toString());
        Folder() { dir.createDirectory(); }
        ~Folder() { dir.deleteRecursively(); }

        std::string write (const juce::String& name, const juce::AudioBuffer<float>& audio) const
        {
            const auto f = dir.getChildFile (name);
            std::unique_ptr<juce::OutputStream> stream = f.createOutputStream();
            juce::WavAudioFormat wav;
            auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (rate)
                                                           .withNumChannels (audio.getNumChannels()).withBitsPerSample (24));
            REQUIRE (writer != nullptr);
            writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
            return f.getFullPathName().toStdString();
        }
    };

    /** Two bars at 120 BPM (4 s). */
    juce::AudioBuffer<float> sine (double hz, float peak, bool stereoSame = true)
    {
        juce::AudioBuffer<float> b (2, static_cast<int> (rate * 4));
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const auto v = peak * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));
            b.setSample (0, i, v);
            b.setSample (1, i, stereoSame ? v : -v);
        }
        return b;
    }

    juce::AudioBuffer<float> wideNoise()
    {
        juce::AudioBuffer<float> b (2, static_cast<int> (rate * 4));
        std::mt19937 rng (7);
        std::uniform_real_distribution<float> uni (-0.3f, 0.3f);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, uni (rng));
        return b;
    }

    juce::AudioBuffer<float> clicksEveryBeat()
    {
        juce::AudioBuffer<float> b (2, static_cast<int> (rate * 4));
        b.clear();
        for (int beat = 0; beat < 8; ++beat)
            for (int i = 0; i < 480; ++i)   // 10 ms bursts, decaying
            {
                const auto v = 0.8f * std::exp (-i / 80.0f) * (i % 2 == 0 ? 1.0f : -1.0f);
                b.setSample (0, beat * 24000 + i, v);
                b.setSample (1, beat * 24000 + i, v);
            }
        return b;
    }

    /** A 120 BPM song with one audio track per file, each clip covering bars 1-2. */
    model::Project songWith (const std::vector<std::pair<std::string, std::string>>& tracks)
    {
        model::Project p;
        p.bpm = 120.0;
        for (const auto& [name, file] : tracks)
        {
            const auto t = p.addTrack (name, model::TrackKind::audio);
            p.addAudioClip (t, file, 0.0, 8.0);
        }
        return p;
    }

    const std::atomic<bool> noCancel { false };

    juce::var run (const model::Project& p, const char* tool, const juce::String& json)
    {
        auto r = app::runAnalysisTool (p, tool, juce::JSON::parse (json), noCancel);
        INFO (r.error);
        REQUIRE (r.ok);
        return r.data;
    }
}

TEST_CASE ("Analysis reads levels, bands and a mono image from a low sine", "[analysis]")
{
    Folder folder;
    const auto p = songWith ({ { "Bass", folder.write ("bass.wav", sine (80.0, 0.5f)) } });
    const auto id = juce::String (static_cast<juce::int64> (p.tracks[0].id));

    app::analysis::Clip clip;
    REQUIRE (app::analysis::render (p, p.tracks[0].id, 0.0, 8.0, clip).ok());
    REQUIRE (clip.audio.getNumSamples() == static_cast<int> (rate * 4));
    const auto l = app::analysis::levels (clip);
    const auto expectedPeak = l.peakDbfs;   // the channel's pan law may lower it; RMS sits 3 dB under a sine's peak
    CHECK_THAT (l.peakDbfs - l.rmsDbfs, WithinAbs (3.01, 0.2));
    CHECK (expectedPeak < -3.0f);

    const auto bands = run (p, "analyze_frequency", "{\"track_id\": " + id + "}");
    CHECK (bands["strongest_band"].toString() == "bass");
    CHECK (static_cast<double> (bands["bands"][1]["share_percent"]) > 80.0);

    const auto stereo = run (p, "analyze_stereo", "{}");
    CHECK (stereo["reads_as"].toString() == "mono");
    CHECK (static_cast<double> (stereo["correlation"]) > 0.99);

    const auto levels = run (p, "analyze_levels", "{}");
    REQUIRE (levels["mix"].isObject());
    REQUIRE (levels["tracks"].size() == 1);
    CHECK_THAT (static_cast<double> (levels["tracks"][0]["peak_dbfs"]), WithinAbs (static_cast<double> (levels["mix"]["peak_dbfs"]), 0.2));
}

TEST_CASE ("Analysis reads wide noise as wide and inverted channels as a phase problem", "[analysis]")
{
    Folder folder;
    const auto p = songWith ({ { "Pad", folder.write ("noise.wav", wideNoise()) },
                               { "Flip", folder.write ("flip.wav", sine (440.0, 0.3f, false)) } });
    const auto pad = juce::String (static_cast<juce::int64> (p.tracks[0].id));
    const auto flip = juce::String (static_cast<juce::int64> (p.tracks[1].id));

    const auto wide = run (p, "analyze_stereo", "{\"track_id\": " + pad + "}");
    CHECK (static_cast<double> (wide["width_percent"]) > 35.0);
    CHECK (std::abs (static_cast<double> (wide["correlation"])) < 0.1);

    const auto inverted = run (p, "analyze_stereo", "{\"track_id\": " + flip + "}");
    CHECK (static_cast<double> (inverted["correlation"]) < -0.9);
    CHECK (inverted.hasProperty ("warning"));
}

TEST_CASE ("Analysis finds one attack per beat in a click track", "[analysis]")
{
    Folder folder;
    const auto p = songWith ({ { "Clicks", folder.write ("clicks.wav", clicksEveryBeat()) } });
    const auto t = run (p, "analyze_transients", "{}");
    CHECK (static_cast<int> (t["count"]) == 8);
    CHECK_THAT (static_cast<double> (t["average_spacing_beats"]), WithinAbs (1.0, 0.02));
    CHECK (t["regularity"].toString() == "steady");
    CHECK (t["at"][0].toString() == "bar 1, beat 1");
    CHECK (t["at"][4].toString() == "bar 2, beat 1");
}

TEST_CASE ("Masking is high for two parts in one band and falls when one is muted", "[analysis]")
{
    Folder folder;
    auto p = songWith ({ { "Keys", folder.write ("a.wav", sine (400.0, 0.4f)) },
                         { "Guitar", folder.write ("b.wav", sine (420.0, 0.4f)) } });
    const auto ids = "{\"track_id_a\": " + juce::String (static_cast<juce::int64> (p.tracks[0].id))
                   + ", \"track_id_b\": " + juce::String (static_cast<juce::int64> (p.tracks[1].id)) + "}";

    const auto both = run (p, "analyze_masking", ids);
    CHECK (static_cast<double> (both["score"]) > 0.5);
    CHECK (both["carve_near"].size() >= 1);

    p.tracks[1].muted = true;
    const auto one = run (p, "analyze_masking", ids);
    CHECK (static_cast<double> (one["score"]) < 0.05);
}

TEST_CASE ("Analysis tools check their input", "[analysis]")
{
    const auto p = model::Project::createDemo();
    const auto fails = [&p] (const char* tool, const char* json)
    {
        return ! app::runAnalysisTool (p, tool, juce::JSON::parse (juce::String (json)), noCancel).ok;
    };
    CHECK (fails ("analyze_levels", R"({"from_bar": 0})"));
    CHECK (fails ("analyze_levels", R"({"from_bar": 5, "to_bar": 3})"));
    CHECK (fails ("analyze_levels", R"({"track_ids": 4})"));
    CHECK (fails ("analyze_stereo", R"({"track_id": 999999})"));
    CHECK (fails ("analyze_masking", R"({"track_id_a": 1})"));
    CHECK (fails ("analyze_transients", R"({"sensitivity_db": 100})"));
    CHECK (fails ("analyze_everything", "{}"));

    std::atomic<bool> cancelled { true };
    CHECK_FALSE (app::runAnalysisTool (p, "analyze_levels", juce::JSON::parse ("{}"), cancelled).ok);
}

TEST_CASE ("A peak target is measured, applied with adjust_track_level and lands on target", "[analysis]")
{
    Folder folder;
    auto p = songWith ({ { "Lead", folder.write ("lead.wav", sine (440.0, 0.5f)) } });
    p.mixer.push_back ({ "Lead", 0.8f, 0.0f, false, false, {}, {}, 0 });
    p.tracks[0].mixerChannel = 1;
    const auto id = juce::String (static_cast<juce::int64> (p.tracks[0].id));

    const auto plan = run (p, "measure_peak_target", "{\"track_id\": " + id + ", \"peak_dbfs\": -12}");
    REQUIRE (plan["next"].isObject());
    CHECK (plan["next"]["tool"].toString() == "adjust_track_level");
    CHECK (static_cast<double> (plan["change_db"]) < 0.0);

    const auto applied = assistant::SongTools::run (p, "adjust_track_level", plan["next"]["input"]);
    INFO (applied.error);
    REQUIRE (applied.ok);
    const auto after = run (p, "measure_peak_target", "{\"track_id\": " + id + ", \"peak_dbfs\": -12}");
    CHECK_THAT (static_cast<double> (after["peak_dbfs"]), WithinAbs (-12.0, 0.15));
    CHECK_FALSE (after["next"].isObject());   // already on target

    CHECK_FALSE (app::runAnalysisTool (p, "measure_peak_target", juce::JSON::parse ("{\"track_id\": " + id + ", \"peak_dbfs\": 3}"), noCancel).ok);
    CHECK_FALSE (app::runAnalysisTool (p, "measure_peak_target", juce::JSON::parse ("{\"peak_dbfs\": -6}"), noCancel).ok);
}
