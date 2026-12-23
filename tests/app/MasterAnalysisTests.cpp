#include "MasterAnalysis.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <random>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;

    juce::AudioBuffer<float> tone (double hz, float peak, double seconds, bool invertRight = false)
    {
        juce::AudioBuffer<float> b (2, static_cast<int> (rate * seconds));
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const auto v = peak * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));
            b.setSample (0, i, v);
            b.setSample (1, i, invertRight ? -v : v);
        }
        return b;
    }

    struct TempFile
    {
        juce::File file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("ms-master-" + juce::Uuid().toString() + ".wav");
        ~TempFile() { file.deleteFile(); }
    };
}

TEST_CASE ("Master measure: loudness, peaks, bands and the short-term curve of a tone", "[mastering]")
{
    const auto m = app::mastering::measureAudio (tone (1000.0, 0.5f, 6.0), rate);
    REQUIRE (m.valid);
    CHECK_THAT (m.seconds, WithinAbs (6.0, 0.001));
    CHECK_THAT (m.samplePeakDbfs, WithinAbs (-6.02, 0.05));
    CHECK (m.truePeakDbtp >= m.samplePeakDbfs - 0.1f);
    // A 1 kHz sine at -6 dBFS in both channels reads about -6 LUFS (K-weighting is flat there, +3 dB for two channels).
    CHECK_THAT (m.integratedLufs, WithinAbs (-6.0, 0.6));
    CHECK (m.shortTerm.size() == 6);
    CHECK (m.monoLossDb < 0.1f);
    CHECK (m.lowMonoShare > 0.99f);
    CHECK (m.endLevelDbfs > -20.0f);   // still sounding at the end

    // The tone sits in the mids band (500 Hz - 2 kHz).
    const auto loudest = std::max_element (m.bandDb.begin(), m.bandDb.end()) - m.bandDb.begin();
    CHECK (loudest == 3);
    CHECK (m.bandDb[3] > -1.5f);
    CHECK (m.bandDb[0] < -30.0f);
}

TEST_CASE ("Master measure: out-of-phase bass is not mono and loses level in mono", "[mastering]")
{
    const auto m = app::mastering::measureAudio (tone (60.0, 0.5f, 3.0, true), rate);
    CHECK (m.lowMonoShare < 0.05f);
    CHECK (m.monoLossDb > 20.0f);

    juce::AudioBuffer<float> silence (2, static_cast<int> (rate));
    silence.clear();
    const auto quiet = app::mastering::measureAudio (silence, rate);
    CHECK (quiet.endLevelDbfs <= -119.0f);
    CHECK_FALSE (app::mastering::measureAudio (juce::AudioBuffer<float> {}, rate).valid);
}

TEST_CASE ("A reference file is read, measured and kept for playback", "[mastering]")
{
    TempFile temp;
    {
        const auto audio = tone (440.0, 0.25f, 3.0);
        std::unique_ptr<juce::OutputStream> stream = temp.file.createOutputStream();
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    model::mastering::Measure m;
    juce::AudioBuffer<float> audio;
    double sr = 0.0;
    REQUIRE (app::mastering::measureFile (temp.file, m, audio, sr).isEmpty());
    CHECK (sr == 44100.0);
    CHECK (audio.getNumChannels() == 2);
    CHECK (audio.getNumSamples() == static_cast<int> (rate * 3.0));
    CHECK (m.valid);
    CHECK_THAT (m.samplePeakDbfs, WithinAbs (-12.04, 0.1));

    const auto missing = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-no-such-reference.wav");
    CHECK (app::mastering::measureFile (missing, m, audio, sr).isNotEmpty());
    CHECK_FALSE (m.valid);
}

TEST_CASE ("Measuring an empty song is refused in words", "[mastering]")
{
    model::Project empty;
    model::mastering::Measure m;
    CHECK (app::mastering::measureSong (empty, m).isNotEmpty());
    CHECK_FALSE (m.valid);
}

TEST_CASE ("Measuring a song renders it through the master chain and without it", "[mastering]")
{
    // One audio clip of a 1 kHz tone at -6 dBFS, and a limiter on the master at -12 dB.
    const juce::File wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-master-song-" + juce::Uuid().toString() + ".wav");
    {
        const auto audio = tone (1000.0, 0.5f, 4.0);
        std::unique_ptr<juce::OutputStream> stream = wav.createOutputStream();
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    model::Project p;
    p.bpm = 120.0;
    const auto t = p.addTrack ("Tone", model::TrackKind::audio);
    p.addAudioClip (t, wav.getFullPathName().toStdString(), 0.0, 8.0);
    model::Effect limiter;
    limiter.type = "limiter";
    limiter.params["ceiling"] = -12.0f;
    p.mixer.front().effects.push_back (limiter);

    model::mastering::Measure m;
    const auto error = app::mastering::measureSong (p, m);
    wav.deleteFile();
    INFO (error.toStdString());
    REQUIRE (error.isEmpty());
    REQUIRE (m.valid);
    CHECK_THAT (m.seconds, WithinAbs (6.0, 0.05));      // 4 s of song and the 2 s tail
    CHECK (m.endLevelDbfs < -100.0f);                  // the tail is silent
    CHECK (m.preMasterPeakDbfs > m.samplePeakDbfs);    // the master's effects lowered the level
    CHECK (m.shortTerm.size() == 6);
}

namespace
{
    /** A song of four seconds: a tone with a loud click every half second, so a limiter has work. */
    struct ClickSong
    {
        ClickSong (float level, float click)
        {
            auto audio = tone (1000.0, level, 4.0);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < audio.getNumSamples(); ++i)
                    if (i % 24000 < 240)
                        audio.setSample (c, i, audio.getSample (c, i) / level * click);
            std::unique_ptr<juce::OutputStream> stream = temp.file.createOutputStream();
            juce::WavAudioFormat format;
            auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
            REQUIRE (writer != nullptr);
            writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
            writer.reset();
            song.bpm = 120.0;
            const auto t = song.addTrack ("Clicks", model::TrackKind::audio);
            song.addAudioClip (t, temp.file.getFullPathName().toStdString(), 0.0, 8.0);
        }
        TempFile temp;
        model::Project song;
    };
}

TEST_CASE ("Auto match brings a song to each target and keeps peaks under the ceiling", "[mastering][match]")
{
    for (const auto& [level, click] : { std::pair { 0.05f, 0.5f }, { 0.6f, 0.9f } })   // too quiet, too loud
        for (const float target : { -14.0f, -16.0f, -9.0f })
        {
            INFO ("level " << level << ", target " << target);
            ClickSong c (level, click);
            app::mastering::Match match;
            model::mastering::Measure m;
            float last = 0.0f;
            bool forward = true;
            int heard = 0;   // the worker's edits must not reach whoever listens to the open song
            (void) c.song.addListener ([&] { ++heard; });
            const auto error = app::mastering::matchSong (c.song, target, -1.0f, match, m, nullptr,
                                                          [&] (float p) { forward = forward && p >= last - 1.0e-4f; last = p; });
            INFO (error.toStdString());
            REQUIRE (error.isEmpty());
            REQUIRE (m.valid);
            CHECK_THAT (m.integratedLufs, WithinAbs (target, 0.15));
            CHECK (m.truePeakDbtp <= -0.9f);
            CHECK (heard == 0);
            CHECK (match.passes <= 6);
            CHECK_THAT (model::mastering::masterGainDb (c.song), WithinAbs (match.gainDb, 0.01));
            CHECK (forward);
            CHECK (last <= 1.0f);

            // The gain it reports is the one an ordinary measure then finds.
            model::mastering::Measure again;
            REQUIRE (app::mastering::measureSong (c.song, again).isEmpty());
            CHECK_THAT (again.integratedLufs, WithinAbs (m.integratedLufs, 0.02));
        }
}

TEST_CASE ("Auto match stops when asked and refuses an empty song", "[mastering][match]")
{
    app::mastering::Match match;
    model::mastering::Measure m;
    model::Project empty;
    CHECK (app::mastering::matchSong (empty, -14.0f, -1.0f, match, m).isNotEmpty());

    ClickSong c (0.2f, 0.5f);
    std::atomic<bool> cancel { true };
    CHECK (app::mastering::matchSong (c.song, -14.0f, -1.0f, match, m, &cancel).isNotEmpty());
    CHECK_FALSE (m.valid);
}
