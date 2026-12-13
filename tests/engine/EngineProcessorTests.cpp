#include <ms/core/Paths.h>
#include <ms/engine/EngineProcessor.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cmath>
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

    /** Writes a stereo 32-bit float WAV of the test signal, so reading it back is lossless. */
    void writeTestWav (const juce::File& file, int numSamples)
    {
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (sampleRate)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);

        juce::AudioBuffer<float> buffer (2, numSamples);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < numSamples; ++i)
                buffer.setSample (ch, i, testSignal (ch, i));

        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, numSamples));
    }

    struct Fixture
    {
        juce::TimeSliceThread disk { "test disk" };
        engine::EngineProcessor processor { disk, false };  // synchronous reads: deterministic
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

TEST_CASE ("Playback output matches the source file (null test)", "[engine][playback]")
{
    TempDir tmp;
    const auto file = tmp.dir.getChildFile ("source.wav");
    constexpr int totalSamples = blockSize * 20;
    writeTestWav (file, totalSamples);

    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    REQUIRE (f.processor.loadFile (tmp.path ("source.wav")).ok());
    CHECK (std::abs (f.processor.lengthSeconds() - totalSamples / sampleRate) < 1e-9);

    f.processor.play();

    float maxError = 0.0f;
    for (int b = 0; b < 16; ++b)
    {
        f.process();
        for (int i = 0; i < blockSize; ++i)
        {
            const auto n = static_cast<juce::int64> (b) * blockSize + i;
            maxError = std::max (maxError, std::abs (f.outL[(size_t) i] - testSignal (0, n)));
            maxError = std::max (maxError, std::abs (f.outR[(size_t) i] - testSignal (1, n)));
        }
    }

    INFO ("max abs error " << maxError);
    CHECK (maxError < 1.0e-6f);
}

TEST_CASE ("Stopped transport outputs silence", "[engine][playback]")
{
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);
    std::fill (f.outL.begin(), f.outL.end(), 1.0f);
    f.process();
    CHECK (juce::FloatVectorOperations::findMaximum (f.outL.data(), blockSize) == 0.0f);
}

TEST_CASE ("Loading a missing or invalid file fails cleanly", "[engine][playback]")
{
    TempDir tmp;
    Fixture f;
    f.processor.prepare (sampleRate, blockSize, 2, 2);

    CHECK (f.processor.loadFile (tmp.path ("does-not-exist.wav")).failed());

    tmp.dir.getChildFile ("garbage.wav").replaceWithText ("not audio");
    CHECK (f.processor.loadFile (tmp.path ("garbage.wav")).failed());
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
