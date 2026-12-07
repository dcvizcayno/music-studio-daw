// The looper (ADR-0023): pads that play in time with the looper clock, quantized launch
// and stop, recording from the input with latency compensation, and overdubs.
#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace ms;
using PadState = engine::ProjectPlayer::PadState;
using Phase = engine::ProjectPlayer::LoopRecordPhase;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    constexpr int samplesPerBeat = 24000;   // 120 BPM at 48 kHz
    constexpr int samplesPerBar = 4 * samplesPerBeat;
    constexpr int clickOffset = 1000;   // clear of the first block, where channel gains ramp in

    struct TempDir
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-looper-test-" + juce::Uuid().toString());
        TempDir() { dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
    };

    juce::File writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
        REQUIRE (stream != nullptr);
        auto options = juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (audio.getNumChannels()).withBitsPerSample (32)
                           .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto writer = wav.createWriterFor (stream, options);
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        return file;
    }

    /** A one-bar loop with a single click, clickOffset samples in. */
    juce::File clickLoop (const TempDir& t, const juce::String& name, int frames = samplesPerBar)
    {
        juce::AudioBuffer<float> audio (2, frames);
        audio.clear();
        audio.setSample (0, clickOffset, 0.5f);
        audio.setSample (1, clickOffset, 0.5f);
        return writeWav (t.dir.getChildFile (name + ".wav"), audio);
    }

    /** Renders blocks, feeding `input` (mono, may be empty) as the audio input. */
    std::vector<float> run (engine::ProjectPlayer& player, int numBlocks, const std::vector<float>& input = {}, int inputFrom = 0)
    {
        std::vector<float> left (static_cast<size_t> (numBlocks * block)), right (left.size());
        std::vector<float> in (static_cast<size_t> (block));
        const juce::MidiBuffer none;
        for (int b = 0; b < numBlocks; ++b)
        {
            float* outs[2] { left.data() + b * block, right.data() + b * block };
            for (int i = 0; i < block; ++i)
            {
                const auto k = static_cast<size_t> (inputFrom + b * block + i);
                in[static_cast<size_t> (i)] = k < input.size() ? input[k] : 0.0f;
            }
            const float* ins[2] { in.data(), in.data() };
            player.process (outs, 2, block, none, input.empty() ? nullptr : ins, input.empty() ? 0 : 2);
        }
        return left;
    }

    std::vector<int> clicks (const std::vector<float>& audio, float threshold = 0.05f)
    {
        std::vector<int> at;
        for (size_t i = 0; i < audio.size(); ++i)
            if (std::fabs (audio[i]) > threshold && (at.empty() || static_cast<int> (i) - at.back() > 100))
                at.push_back (static_cast<int> (i));
        return at;
    }

    model::Project songWithPad (const juce::File& file, double lengthBeats)
    {
        model::Project p;
        p.loopEnabled = false;
        p.looper.pads[0].audioFile = file.getFullPathName().toStdString();
        p.looper.pads[0].lengthBeats = lengthBeats;
        return p;
    }
}

TEST_CASE ("A launched pad plays its loop in time, bar after bar", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (songWithPad (clickLoop (t, "a"), 4.0));
    REQUIRE (player.problems().empty());

    player.looperLaunch (0);
    REQUIRE (player.looperPadState (0) == PadState::queuedPlay);
    player.play();
    const auto out = run (player, (samplesPerBar * 3) / block);
    CHECK (player.looperPadState (0) == PadState::playing);

    const auto at = clicks (out);
    REQUIRE (at.size() == 3);
    CHECK (at[0] == clickOffset);
    CHECK (std::abs (at[1] - samplesPerBar - clickOffset) <= 1);
    CHECK (std::abs (at[2] - 2 * samplesPerBar - clickOffset) <= 1);
}

TEST_CASE ("Pads launch and stop on the next bar", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (songWithPad (clickLoop (t, "a"), 4.0));

    // Start a beat into the song: the pad waits for bar 2.
    player.setPlayheadBeat (1.0);
    player.play();
    run (player, 4);
    player.looperLaunch (0);
    const auto out = run (player, (samplesPerBar * 2) / block, {}, 0);
    const auto at = clicks (out);
    REQUIRE_FALSE (at.empty());
    // Bar 2 starts 3 beats after the start, minus the 4 blocks already played.
    CHECK (std::abs (at[0] - (3 * samplesPerBeat - 4 * block + clickOffset)) <= 1);

    // Stopping waits for the next bar too: the loop's next click (on that bar) does not sound.
    player.looperStop (0);
    CHECK (player.looperPadState (0) == PadState::queuedStop);
    const auto after = run (player, (samplesPerBar * 2) / block);
    CHECK (clicks (after).empty());
    CHECK (player.looperPadState (0) == PadState::stopped);
}

TEST_CASE ("A pad's length is in beats: the file is stretched to fit", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    // A file of 1.5 bars set to loop over 2 bars plays its click every 2 bars.
    auto song = songWithPad (clickLoop (t, "a", samplesPerBar * 3 / 2), 8.0);
    song.looper.quantize = model::LaunchQuantize::off;
    player.setProject (song);
    player.looperLaunch (0);
    player.play();
    const auto at = clicks (run (player, (samplesPerBar * 5) / block));
    REQUIRE (at.size() == 3);
    const auto stretched = clickOffset * 4 / 3;
    CHECK (std::abs (at[0] - stretched) <= 2);
    CHECK (std::abs (at[1] - 2 * samplesPerBar - stretched) <= 2);
    CHECK (std::abs (at[2] - 4 * samplesPerBar - stretched) <= 2);
}

TEST_CASE ("The looper keeps time through arrangement loops and seeks", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = songWithPad (clickLoop (t, "a"), 4.0);
    song.loopEnabled = true;
    song.loopStartBeat = 0.0;
    song.loopEndBeat = 6.0;   // wraps mid-bar
    player.setProject (song);
    player.looperLaunch (0);
    player.play();
    const auto at = clicks (run (player, (samplesPerBar * 3) / block));
    REQUIRE (at.size() == 3);
    CHECK (std::abs (at[1] - samplesPerBar - clickOffset) <= 1);
    CHECK (std::abs (at[2] - 2 * samplesPerBar - clickOffset) <= 1);
}

TEST_CASE ("Recording a loop captures the input, removes the latency and plays at once", "[looper]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;
    song.loopEnabled = false;
    player.setProject (song);

    constexpr int latency = 300;
    REQUIRE (player.looperRecord (2, 4.0, latency));
    REQUIRE_FALSE (player.looperRecord (3, 4.0, 0));   // one recording at a time
    CHECK (player.looperRecordPhase() == Phase::armed);

    // The player hears a click played on beat 2 of the bar `latency` samples late.
    std::vector<float> input (static_cast<size_t> (samplesPerBar * 3), 0.0f);
    input[static_cast<size_t> (samplesPerBeat + latency)] = 0.8f;
    player.play();
    const auto out = run (player, (samplesPerBar * 2) / block, input);
    CHECK (player.looperRecordPhase() == Phase::done);
    CHECK (player.looperPadState (2) == PadState::playing);

    // The loop plays straight away in the second bar, with its click back on beat 2.
    const auto at = clicks (out);
    REQUIRE (at.size() == 1);
    CHECK (std::abs (at[0] - (samplesPerBar + samplesPerBeat)) <= 1);

    int pad = -1;
    double beats = 0.0, rate = 0.0;
    juce::AudioBuffer<float> loop;
    REQUIRE (player.copyFinishedLoop (pad, beats, loop, rate));
    CHECK (pad == 2);
    CHECK (beats == 4.0);
    CHECK (rate == sr);
    REQUIRE (loop.getNumSamples() == samplesPerBar);
    CHECK (loop.getSample (0, samplesPerBeat) > 0.7f);
    CHECK (loop.getMagnitude (0, 0, samplesPerBeat - 1) < 1.0e-6f);

    player.looperReleaseRecording();
    CHECK (player.looperRecordPhase() == Phase::none);
}

TEST_CASE ("An overdub layers onto the loop from its start", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    const auto file = clickLoop (t, "base");
    player.setProject (songWithPad (file, 4.0));
    player.looperLaunch (0);
    player.play();
    run (player, 8);   // the loop is playing, part-way into bar 1

    REQUIRE (player.looperRecord (0, 4.0, 0, player.loadAudio (file.getFullPathName().toStdString())));
    CHECK (player.looperRecordIsOverdub());
    // A new click on beat 3 (counted from the overdub's start on bar 2).
    const auto startsAt = samplesPerBar - 8 * block;
    std::vector<float> input (static_cast<size_t> (samplesPerBar * 3), 0.0f);
    input[static_cast<size_t> (startsAt + 2 * samplesPerBeat)] = 0.6f;
    run (player, (samplesPerBar * 2) / block + 4, input);   // ends a little after the second loop
    REQUIRE (player.looperRecordPhase() == Phase::done);

    int pad = -1;
    double beats = 0.0, rate = 0.0;
    juce::AudioBuffer<float> loop;
    REQUIRE (player.copyFinishedLoop (pad, beats, loop, rate));
    CHECK (pad == 0);
    CHECK (loop.getSample (0, clickOffset) > 0.45f);         // the old click
    CHECK (loop.getSample (0, 2 * samplesPerBeat) > 0.55f);  // the new one
    CHECK (player.looperPadState (0) == PadState::playing);
    player.looperReleaseRecording();
}

TEST_CASE ("Stopping the transport drops a running recording and stops the pads", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (songWithPad (clickLoop (t, "a"), 4.0));
    player.looperLaunch (0);
    REQUIRE (player.looperRecord (1, 4.0, 0));
    std::vector<float> input (static_cast<size_t> (samplesPerBar), 0.1f);
    player.play();
    run (player, 20, input);
    CHECK (player.looperRecordPhase() == Phase::recording);
    CHECK (player.looperRecordProgress() > 0.0f);

    player.stop();
    run (player, 2);
    CHECK (player.looperRecordPhase() == Phase::cancelled);
    CHECK (player.looperPadState (0) == PadState::stopped);
    CHECK (player.looperPadState (1) == PadState::stopped);
    player.looperReleaseRecording();
    CHECK (player.looperRecordPhase() == Phase::none);

    // Cancelling an armed recording works too.
    REQUIRE (player.looperRecord (1, 4.0, 0));
    player.looperCancelRecording();
    CHECK (player.looperRecordPhase() == Phase::cancelled);
    player.looperReleaseRecording();
}

TEST_CASE ("Pad level and mixer channel apply", "[looper]")
{
    TempDir t;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = songWithPad (clickLoop (t, "a"), 4.0);
    song.looper.quantize = model::LaunchQuantize::off;   // restarts begin at once
    player.setProject (song);
    player.looperLaunch (0);
    player.play();
    const auto full = run (player, 4);
    float fullPeak = 0.0f;
    for (const auto v : full)
        fullPeak = std::max (fullPeak, std::fabs (v));
    REQUIRE (fullPeak > 0.1f);

    player.stop();
    song.looper.pads[0].gain = 0.5f;
    player.setProject (song);
    player.looperLaunch (0);
    player.play();
    const auto half = run (player, 4);
    float halfPeak = 0.0f;
    for (const auto v : half)
        halfPeak = std::max (halfPeak, std::fabs (v));
    CHECK (std::abs (halfPeak - fullPeak * 0.5f) < 0.01f);

    // A muted channel silences the pad routed to it.
    player.stop();
    song.mixer.push_back ({ "Loops", 1.0f, 0.0f, true, false, {}, {}, 0 });
    song.looper.pads[0].mixerChannel = 1;
    player.setProject (song);
    player.looperLaunch (0);
    player.play();
    float mutedPeak = 0.0f;
    for (const auto v : run (player, 4))
        mutedPeak = std::max (mutedPeak, std::fabs (v));
    CHECK (mutedPeak < 1.0e-6f);
}

TEST_CASE ("A missing pad file is reported, not played", "[looper]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;
    song.looper.pads[5].audioFile = "/no/such/loop.wav";
    song.looper.pads[5].lengthBeats = 4.0;
    player.setProject (song);
    const auto problems = player.problems();
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].find ("Looper pad 6") != std::string::npos);

    player.looperLaunch (5);
    player.play();
    run (player, 2);
    CHECK (player.looperPadState (5) == PadState::stopped);
}
