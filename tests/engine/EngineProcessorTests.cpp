#include <ms/core/Paths.h>
#include <ms/engine/EngineProcessor.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <thread>
#include <vector>

using namespace ms;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr double twoPi = 6.283185307179586;

    float testSignal (int channel, juce::int64 n)
    {
        // Different frequency per channel so a channel swap would be caught.
        const double freq = channel == 0 ? 440.0 : 660.0;
        return static_cast<float> (0.5 * std::sin (twoPi * freq * static_cast<double> (n) / sampleRate));
    }

    struct TempDir
    {
        juce::File dir = juce::File::createTempFile ("ms-engine-test");
        TempDir()  { dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
        [[nodiscard]] std::filesystem::path path (const char* name) const
        {
            return core::pathFromUtf8 (dir.getChildFile (name).getFullPathName().toStdString());
        }
    };

    struct Fixture
    {
        juce::TimeSliceThread disk { "test disk" };
        engine::EngineProcessor processor { disk };
        std::vector<float> inL, inR, outL, outR;
        std::vector<const float*> inputs;
        std::vector<float*> outputs;

        Fixture()
            : inL (blockSize), inR (blockSize), outL (blockSize), outR (blockSize)
        {
            disk.startThread();
            inputs = { inL.data(), inR.data() };
            outputs = { outL.data(), outR.data() };
        }

        ~Fixture()
        {
            processor.release();
            disk.stopThread (2000);
        }

        void process (int numInputs = 2)
        {
            processor.process (inputs.data(), numInputs, outputs.data(), 2, blockSize);
        }
    };
}

TEST_CASE ("With nothing playing the output is silent, whatever the buffer held", "[engine][playback]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    std::fill (f.outL.begin(), f.outL.end(), 1.0f);
    f.process();
    CHECK (juce::FloatVectorOperations::findMaximum (f.outL.data(), blockSize) == 0.0f);
}

TEST_CASE ("Recording writes the exact input to a 24-bit WAV", "[engine][recording]")
{
    TempDir tmp;
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);

    const auto target = tmp.path ("take \xf0\x9f\x8e\xa4 01.wav");  // non-ASCII name on purpose
    REQUIRE (f.processor.startRecording (target).ok());
    CHECK (f.processor.isRecording());

    constexpr int blocks = 40;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto n = static_cast<juce::int64> (b) * blockSize + i;
            f.inL[(size_t) i] = testSignal (0, n);
            f.inR[(size_t) i] = testSignal (1, n);
        }
        f.process();
        juce::Thread::sleep (1);  // let the disk thread drain, like a real device would
    }

    f.processor.stopRecording();
    CHECK_FALSE (f.processor.isRecording());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const juce::File written (juce::String::fromUTF8 (core::pathToUtf8 (target).c_str()));
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (written));
    REQUIRE (reader != nullptr);
    CHECK (reader->sampleRate == sampleRate);
    CHECK (reader->numChannels == 2);
    CHECK (reader->bitsPerSample == 24);
    REQUIRE (reader->lengthInSamples == blocks * blockSize);

    juce::AudioBuffer<float> readBack (2, blocks * blockSize);
    REQUIRE (reader->read (&readBack, 0, blocks * blockSize, 0, true, true));

    float maxError = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blocks * blockSize; ++i)
            maxError = std::max (maxError, std::abs (readBack.getSample (ch, i) - testSignal (ch, i)));

    INFO ("max abs error " << maxError);
    CHECK (maxError < 1.0e-6f);  // 24-bit quantisation step is about 1.2e-7
}

TEST_CASE ("Recording refuses unsafe situations", "[engine][recording]")
{
    TempDir tmp;
    Fixture f;

    SECTION ("no device prepared")
    {
        CHECK (f.processor.startRecording (tmp.path ("a.wav")).failed());
    }

    SECTION ("device without inputs")
    {
        f.processor.prepare (sampleRate, blockSize, 0, 2);
        CHECK (f.processor.startRecording (tmp.path ("a.wav")).failed());
    }

    SECTION ("never overwrites an existing file")
    {
        f.processor.prepare (sampleRate, blockSize, 2, 2);
        tmp.dir.getChildFile ("existing.wav").replaceWithText ("keep me");
        CHECK (f.processor.startRecording (tmp.path ("existing.wav")).failed());
        CHECK (tmp.dir.getChildFile ("existing.wav").loadFileAsString() == "keep me");
    }
}

TEST_CASE ("Input monitoring mixes input into output only when enabled", "[engine][monitoring]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    std::fill (f.inL.begin(), f.inL.end(), 0.25f);
    std::fill (f.inR.begin(), f.inR.end(), -0.25f);

    f.process();
    CHECK (f.outL[10] == 0.0f);

    f.processor.setInputMonitoring (true);
    f.process();
    CHECK (f.outL[10] == 0.25f);
    CHECK (f.outR[10] == -0.25f);
}

TEST_CASE ("The output guard keeps broken audio from the speakers (ADR-0122)", "[engine][outputguard]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    f.processor.setInputMonitoring (true);

    // Hot but sane: held at 0 dBFS, no trip.
    std::fill (f.inL.begin(), f.inL.end(), 3.0f);
    std::fill (f.inR.begin(), f.inR.end(), -3.0f);
    f.process();
    CHECK (f.outL[10] == 1.0f);
    CHECK (f.outR[10] == -1.0f);
    CHECK (f.processor.outputGuardTrips() == 0);

    // A NaN reaching the output: silenced, counted, meters stay finite.
    std::fill (f.inL.begin(), f.inL.end(), 0.25f);
    std::fill (f.inR.begin(), f.inR.end(), 0.25f);
    f.inL[0] = std::numeric_limits<float>::quiet_NaN();
    f.process();
    CHECK (f.processor.outputGuardTrips() == 1);
    CHECK (std::all_of (f.outL.begin(), f.outL.end(), [] (float x) { return std::isfinite (x) && std::abs (x) <= 1.0f; }));
    CHECK (f.outL[blockSize - 1] == 0.0f);
    const auto peak = f.processor.takeOutputPeak();
    CHECK (std::isfinite (peak.left));
    CHECK (peak.left <= 1.0f);
}

TEST_CASE ("Round-trip measurement through the processor with a one-block loopback", "[engine][latency]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    f.processor.startRoundTripMeasurement();

    std::vector<float> previousOut (blockSize, 0.0f);
    for (int b = 0; b < 10 && f.processor.roundTripState() != engine::RoundTripState::measured; ++b)
    {
        std::copy (previousOut.begin(), previousOut.end(), f.inL.begin());  // loopback: last block's output
        f.process();
        std::copy (f.outL.begin(), f.outL.end(), previousOut.begin());
    }

    REQUIRE (f.processor.roundTripState() == engine::RoundTripState::measured);
    CHECK (std::abs (f.processor.lastRoundTripMilliseconds() - blockSize * 1000.0 / sampleRate) < 1e-9);
}

TEST_CASE ("Peak meters report and reset", "[engine][meters]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    std::fill (f.inL.begin(), f.inL.end(), 0.5f);
    std::fill (f.inR.begin(), f.inR.end(), 0.0f);
    f.inR[100] = -0.75f;

    f.process();
    const auto peak = f.processor.takeInputPeak();
    CHECK (peak.left == 0.5f);
    CHECK (peak.right == 0.75f);

    const auto afterReset = f.processor.takeInputPeak();
    CHECK (afterReset.left == 0.0f);
}

TEST_CASE ("Recording can take one input of a pair, and refuses inputs the device lacks", "[engine][recording][inputs]")
{
    TempDir tmp;
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);

    CHECK (f.processor.startRecording (tmp.path ("none.wav"), 0, 0).failed());
    CHECK (f.processor.startRecording (tmp.path ("three.wav"), 2, 1).failed());

    const auto target = tmp.path ("input-2.wav");
    REQUIRE (f.processor.startRecording (target, 1, 1).ok());
    constexpr int blocks = 10;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto n = static_cast<juce::int64> (b) * blockSize + i;
            f.inL[(size_t) i] = testSignal (0, n);
            f.inR[(size_t) i] = testSignal (1, n);
        }
        f.process();
        juce::Thread::sleep (1);
    }
    f.processor.stopRecording();

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (
        juce::File (juce::String::fromUTF8 (core::pathToUtf8 (target).c_str()))));
    REQUIRE (reader != nullptr);
    CHECK (reader->numChannels == 1);
    REQUIRE (reader->lengthInSamples == blocks * blockSize);
    juce::AudioBuffer<float> readBack (1, blocks * blockSize);
    REQUIRE (reader->read (&readBack, 0, blocks * blockSize, 0, true, false));
    float maxError = 0.0f;
    for (int i = 0; i < blocks * blockSize; ++i)
        maxError = std::max (maxError, std::abs (readBack.getSample (0, i) - testSignal (1, i)));
    CHECK (maxError < 1.0e-6f);   // input 2, not input 1
}

namespace
{
    /** A plugin whose process() can be held, to stand in for a stalled audio device. */
    struct StallingPlugin final : engine::HostedPlugin
    {
        std::atomic<bool>* hold = nullptr;
        std::atomic<bool>* inside = nullptr;
        std::atomic<int>* released = nullptr;
        std::atomic<int>* destroyed = nullptr;
        ~StallingPlugin() override { if (destroyed != nullptr) ++*destroyed; }
        engine::PluginInfo info() const override { engine::PluginInfo i; i.name = "Stall"; i.isInstrument = true; return i; }
        bool prepare (double, int, std::string&) override { return true; }
        void release() override { if (released != nullptr) ++*released; }
        void process (float* const*, int, int, const juce::MidiBuffer&) noexcept override
        {
            if (hold == nullptr)
                return;
            inside->store (true);
            while (hold->load())
                std::this_thread::yield();
            inside->store (false);
        }
        std::unique_ptr<juce::Component> createEditor() override { return nullptr; }
        bool saveState (std::vector<std::uint8_t>&) override { return false; }
        bool loadState (const std::vector<std::uint8_t>&) override { return false; }
    };
}

TEST_CASE ("An instrument swapped out during a stalled callback is not freed under it", "[engine][rtsafety]")
{
    // Audit H9: after a 2 s wait the old instrument was released and freed even if the audio
    // thread was still inside process() using it.
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    std::atomic<bool> hold { true }, inside { false };
    std::atomic<int> released { 0 }, destroyed { 0 };
    auto stalling = std::make_unique<StallingPlugin>();
    stalling->hold = &hold;
    stalling->inside = &inside;
    stalling->released = &released;
    stalling->destroyed = &destroyed;
    REQUIRE (f.processor.setInstrument (std::move (stalling)).ok());

    std::thread audio ([&f] { f.process(); });
    while (! inside.load())
        std::this_thread::yield();

    REQUIRE (f.processor.setInstrument (nullptr).ok());   // gives up waiting after 2 s
    CHECK (released.load() == 0);
    CHECK (destroyed.load() == 0);

    hold.store (false);
    audio.join();
    REQUIRE (f.processor.setInstrument (nullptr).ok());   // the audio thread has left: now it goes
    CHECK (released.load() == 1);
    CHECK (destroyed.load() == 1);
}

TEST_CASE ("P3-F01: Retrospective input history captures only selected physical input with arm and monitoring off, leaving master log independent",
           "[p3-f01][engine][retrospective]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);

    // 1. Default OFF: zero samples retained even when physical inputs carry audio.
    CHECK_FALSE (f.processor.inputHistory().isEnabled());
    std::fill (f.inL.begin(), f.inL.end(), 0.4f);
    std::fill (f.inR.begin(), f.inR.end(), -0.3f);
    f.process();
    CHECK (f.processor.inputHistory().heldFrames() == 0);

    // 2. Turn ON for physical input 1 (mono), keep track arm OFF and monitoring OFF,
    //    while backing audio plays on the master output and master AudioLog is active.
    model::Project song;
    song.bpm = 120.0;
    const auto synth = song.addInstrument ("Backing", model::InstrumentKind::synth);
    const auto pat = song.addPattern ("P1");
    song.addNote (pat, synth, { model::invalidId, 0.0, 4.0, 69, 0.9f });
    const auto track = song.addTrack ("Backing");
    song.addPatternClip (track, pat, 0.0);
    f.processor.projectPlayer().setProject (song);
    f.processor.projectPlayer().audioLog().setCapacity (static_cast<std::int64_t> (sampleRate * 2.0));
    f.processor.projectPlayer().play();

    f.processor.configureInputHistory (true, 0, 1, 5.0);
    REQUIRE (f.processor.inputHistory().isEnabled());
    REQUIRE_FALSE (f.processor.isRecording());
    REQUIRE_FALSE (f.processor.isInputMonitoring());

    constexpr int blocks = 24;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto n = static_cast<double> (b * blockSize + i);
            // Distinct known vocal test signal on input 1; unrelated signal on input 2.
            f.inL[static_cast<size_t> (i)] = 0.5f * std::sin (2.0 * 3.14159265358979323846 * 440.0 * n / sampleRate);
            f.inR[static_cast<size_t> (i)] = 0.25f;
        }
        f.process();
    }

    // Master output and master AudioLog captured the backing synth independently.
    CHECK (f.processor.projectPlayer().audioLog().held() == blocks * blockSize);

    // Recovered physical input history matches input 1 verbatim (zero backing synth bleed, zero input 2 bleed).
    const auto snap = f.processor.inputHistory().snapshot();
    REQUIRE (snap.totalFrames == blocks * blockSize);
    REQUIRE (snap.segments.size() == 1);
    CHECK_FALSE (snap.hasGaps());
    const auto ex = snap.extractRange (0, snap.totalFrames);
    REQUIRE (ex.valid);
    CHECK (ex.unambiguousOriginalPlacement);
    CHECK (ex.numChannels == 1);
    float maxErr = 0.0f;
    for (int i = 0; i < blocks * blockSize; ++i)
    {
        const float expected = 0.5f * std::sin (2.0 * 3.14159265358979323846 * 440.0 * static_cast<double> (i) / sampleRate);
        maxErr = std::max (maxErr, std::abs (ex.left[static_cast<size_t> (i)] - expected));
    }
    CHECK (maxErr < 1.0e-6f);

    // 3. Dropped & restarted device flags a visible gap without losing pre-drop audio.
    f.processor.release();
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    f.process();
    const auto afterDrop = f.processor.inputHistory().snapshot();
    CHECK (afterDrop.hasGaps());
    CHECK (afterDrop.segments.size() == 2);

    // 4. Opt-out clears volatile history immediately and never silently re-enables on prepare().
    f.processor.configureInputHistory (false, 0, 1, 5.0);
    CHECK_FALSE (f.processor.inputHistory().isEnabled());
    CHECK (f.processor.inputHistory().snapshot().empty());
    f.processor.release();
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    CHECK_FALSE (f.processor.inputHistory().isEnabled());
}

TEST_CASE ("P2-1 Control Room mutes and EQs live speakers while leaving Master AudioLog and ProjectPlayer completely isolated",
           "[p2-1][controlroom][engine]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);

    auto song = model::Project::createDemo();
    song.loopEnabled = false;
    f.processor.projectPlayer().setProject (song);
    f.processor.projectPlayer().audioLog().setCapacity (static_cast<std::int64_t> (sampleRate * 2.0));
    f.processor.projectPlayer().play();

    // Enable Control Room with MUTE + heavy Room-EQ: live speakers must go silent while Master stays full level!
    dsp::ControlRoomState cr;
    cr.enabled = true;
    cr.mute = true;
    cr.roomEqEnabled = true;
    cr.lowGainDb = 12.0f;
    f.processor.setControlRoom (cr);

    float livePeakAfterSettling = 0.0f;
    for (int b = 0; b < 32; ++b)
    {
        f.process();
        if (b >= 16)
            for (int i = 0; i < blockSize; ++i)
                livePeakAfterSettling = std::max ({ livePeakAfterSettling, std::abs (f.outL[static_cast<size_t> (i)]),
                                                    std::abs (f.outR[static_cast<size_t> (i)]) });
    }

    // Live speakers are muted by Control Room
    CHECK (livePeakAfterSettling < 1.0e-4f);

    // Master bus (captured in AudioLog before Control Room, identical to offline Export) stays full-level audible!
    std::vector<float> masterL, masterR;
    REQUIRE (f.processor.projectPlayer().audioLog().copyLast (32 * blockSize, masterL, masterR) == 32 * blockSize);
    float masterPeak = 0.0f;
    for (size_t i = 0; i < masterL.size(); ++i)
        masterPeak = std::max ({ masterPeak, std::abs (masterL[i]), std::abs (masterR[i]) });
    CHECK (masterPeak > 0.01f);
}

TEST_CASE ("P2-3 EngineProcessor delivers hardware MIDI messages at their exact intra-block sample timestamp",
           "[p2-3][engine][midi]")
{
    struct TimestampProbePlugin final : engine::HostedPlugin
    {
        std::vector<int> seenOffsets;
        engine::PluginInfo info() const override { engine::PluginInfo i; i.name = "Probe"; i.isInstrument = true; return i; }
        bool prepare (double, int, std::string&) override { return true; }
        void release() override {}
        void process (float* const*, int, int, const juce::MidiBuffer& midi) noexcept override
        {
            for (const auto meta : midi)
                seenOffsets.push_back (meta.samplePosition);
        }
        std::unique_ptr<juce::Component> createEditor() override { return nullptr; }
        bool saveState (std::vector<std::uint8_t>&) override { return false; }
        bool loadState (const std::vector<std::uint8_t>&) override { return false; }
    };

    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    auto probe = std::make_unique<TimestampProbePlugin>();
    auto* probePtr = probe.get();
    REQUIRE (f.processor.setInstrument (std::move (probe)).ok());

    constexpr double blockStart = 42.0;
    auto mA = juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100);
    mA.setTimeStamp (blockStart + 73.0 / sampleRate);
    auto mB = juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100);
    mB.setTimeStamp (blockStart + 189.0 / sampleRate);
    REQUIRE (f.processor.queueMidi (mA));
    REQUIRE (f.processor.queueMidi (mB));

    const float* ins[2] { f.inL.data(), f.inR.data() };
    float* outs[2] { f.outL.data(), f.outR.data() };
    f.processor.processWithBlockTime (ins, 2, outs, 2, blockSize, blockStart);

    REQUIRE (probePtr->seenOffsets.size() == 2);
    CHECK (probePtr->seenOffsets[0] == 73);
    CHECK (probePtr->seenOffsets[1] == 189);
}
