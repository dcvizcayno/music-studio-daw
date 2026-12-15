#include "FrequencyAnalysis.h"

#include <ms/dsp/SingleCycleScope.h>
#include <ms/dsp/StudioEq.h>
#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace ms;

namespace
{
    constexpr double rate = 48000.0;

    struct Song
    {
        model::Project p;
        std::vector<juce::File> files;
        ~Song() { for (auto& f : files) f.deleteFile(); }

        /** A channel named `name` with a track playing a sine of `hz` for 4 seconds. */
        int add (const char* name, double hz)
        {
            const juce::File wav = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("ms-freq-" + juce::Uuid().toString() + ".wav");
            juce::AudioBuffer<float> b (2, static_cast<int> (rate * 4.0));
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const auto v = 0.3f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));
                b.setSample (0, i, v);
                b.setSample (1, i, v);
            }
            {
                std::unique_ptr<juce::OutputStream> stream = wav.createOutputStream();
                juce::WavAudioFormat format;
                auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
                REQUIRE (writer != nullptr);
                writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
            files.push_back (wav);
            if (p.mixer.empty())
                p.mixer.resize (1);
            model::MixerChannel m;
            m.name = name;
            m.volume = 1.0f;
            p.mixer.push_back (m);
            const auto c = static_cast<int> (p.mixer.size()) - 1;
            const auto t = p.addTrack (name, model::TrackKind::audio);
            p.findTrack (t)->mixerChannel = c;
            p.addAudioClip (t, wav.getFullPathName().toStdString(), 0.0, 8.0);
            return c;
        }
    };

    float bandLevel (const app::analysis::Clip& clip, double lowHz, double highHz)
    {
        for (const auto& b : app::analysis::frequencyBalance (clip))
            if (b.lowHz <= lowHz && b.highHz >= highHz)
                return b.db;
        return -200.0f;
    }
}

TEST_CASE ("Frequency analysis: one channel renders alone, and clashes are found where parts share a band", "[frequency]")
{
    Song s;
    s.p.bpm = 120.0;
    const auto vox = s.add ("Lead Vox", 400.0);
    const auto pad = s.add ("Pad", 420.0);
    const auto hat = s.add ("Hat", 10000.0);

    app::analysis::Clip clip;
    REQUIRE (app::frequency::renderChannel (s.p, hat, 0.0, 4.0, clip).ok());
    CHECK (app::analysis::levels (clip).peakDbfs > -15.0f);
    CHECK (bandLevel (clip, 250.0, 500.0) < -60.0f);          // the vocal and pad are muted

    std::vector<model::frequency::Clash> clashes;
    REQUIRE (app::frequency::findClashes (s.p, vox, 0.0, clashes).ok());
    REQUIRE (clashes.size() == 1);
    CHECK (clashes[0].a == vox);
    CHECK (clashes[0].b == pad);
    CHECK (clashes[0].band.lowHz <= 420.0);
    CHECK (clashes[0].band.highHz >= 400.0);
    CHECK (clashes[0].amount > 0.8f);
    CHECK (model::frequency::adviceFor (s.p, clashes[0]).find ("Dip Pad") == 0);

    CHECK (app::frequency::findClashes (s.p, 40, 0.0, clashes).failed());
}

TEST_CASE ("Frequency analysis: a Studio EQ low cut works in a rendered song", "[frequency][studioEq]")
{
    Song s;
    s.p.bpm = 120.0;
    const auto pad = s.add ("Pad", 60.0);
    app::analysis::Clip before;
    REQUIRE (app::frequency::renderChannel (s.p, pad, 0.0, 4.0, before).ok());
    REQUIRE (model::frequency::setLowCut (s.p, pad, 300.0f));
    s.p.mixer[static_cast<size_t> (pad)].effects.front().params["steep"] = 1.0f;
    app::analysis::Clip after;
    REQUIRE (app::frequency::renderChannel (s.p, pad, 0.0, 4.0, after).ok());
    const auto drop = app::analysis::levels (before).rmsDbfs - app::analysis::levels (after).rmsDbfs;
    CHECK (drop > 40.0f);   // 60 Hz is more than two octaves under a 24 dB per octave cut at 300 Hz

    // The model's guess of the Studio EQ bells matches the effect's defaults.
    const auto& specs = dsp::studioEq::specs();
    const std::vector<double> bells { 150.0, 350.0, 1000.0, 3000.0, 5000.0 };
    for (int b = 1; b <= 5; ++b)
        CHECK (specs[static_cast<size_t> (dsp::studioEq::freqIndex (b))].defaultValue == static_cast<float> (bells[static_cast<size_t> (b - 1)]));
}

TEST_CASE ("F11 Single-Cycle Scope engine tap: bit-identical audio open vs closed and pre/post comparison", "[frequency][scope][f11]")
{
    Song s;
    s.p.bpm = 120.0;
    const auto bass = s.add ("Bass", 110.0);
    // Insert a saturator on channel `bass` so pre-FX (clean sine) differs measurably from post-FX (driven bass).
    auto fxId = s.p.addEffect (bass, "saturator");
    REQUIRE (fxId != model::invalidId);
    auto& fx = s.p.mixer[static_cast<size_t> (bass)].effects.back();
    fx.params["drive"] = 8.0f;
    fx.params["mix"] = 1.0f;

    auto runPass = [&] (int tapChannel, std::vector<float>& preOut, std::vector<float>& postOut)
    {
        engine::ProjectPlayer player;
        player.prepare (rate, 256);
        player.setProject (s.p);
        player.setSpectrumChannel (tapChannel);
        player.setPlayheadBeat (0.0);
        player.play();

        constexpr int total = 16384;
        std::vector<float> outL (static_cast<size_t> (total), 0.0f);
        std::vector<float> outR (static_cast<size_t> (total), 0.0f);
        juce::MidiBuffer midi;
        for (int pos = 0; pos < total; pos += 256)
        {
            float* chans[2] { outL.data() + pos, outR.data() + pos };
            player.process (chans, 2, 256, midi);
        }

        if (tapChannel >= 0)
        {
            preOut.resize (static_cast<size_t> (engine::ProjectPlayer::spectrumCapacity));
            postOut.resize (static_cast<size_t> (engine::ProjectPlayer::spectrumCapacity));
            preOut.resize (static_cast<size_t> (player.readPreSpectrum (preOut.data(), static_cast<int> (preOut.size()))));
            postOut.resize (static_cast<size_t> (player.readSpectrum (postOut.data(), static_cast<int> (postOut.size()))));
        }
        return outL;
    };

    std::vector<float> preClosed, postClosed;
    std::vector<float> preOpen, postOpen;
    const auto audioClosed = runPass (-1, preClosed, postClosed);
    const auto audioOpen   = runPass (bass, preOpen, postOpen);

    REQUIRE (audioClosed.size() == audioOpen.size());
    float maxDelta = 0.0f;
    for (size_t i = 0; i < audioClosed.size(); ++i)
        maxDelta = std::max (maxDelta, std::fabs (audioClosed[i] - audioOpen[i]));
    CHECK (maxDelta == 0.0f);   // Strictly read-only tap: bit-identical audio output open vs closed.

    REQUIRE (preOpen.size() >= 4096);
    REQUIRE (postOpen.size() >= 4096);

    dsp::scope::Options opt;
    opt.averageCycles = true;
    const auto pair = dsp::scope::analyzePair (preOpen.data(), static_cast<int> (preOpen.size()),
                                               postOpen.data(), static_cast<int> (postOpen.size()),
                                               rate, opt);
    REQUIRE (pair.hasBefore);
    REQUIRE (pair.after.state == dsp::scope::LockState::locked);
    REQUIRE (pair.before.state == dsp::scope::LockState::locked);
    CHECK (pair.after.frequencyHz == Catch::Approx (110.0).margin (1.0));
    float maxWaveDiff = 0.0f;
    for (size_t i = 0; i < pair.after.cycle.size(); ++i)
        maxWaveDiff = std::max (maxWaveDiff, std::fabs (pair.after.cycle[i] - pair.before.cycle[i]));
    CHECK (maxWaveDiff > 0.05f);   // Post-FX driven wave visibly differs from pre-FX clean sine.
}
