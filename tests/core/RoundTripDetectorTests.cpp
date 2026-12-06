#include <ms/core/RoundTripDetector.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <vector>

using namespace ms::core;
using State = RoundTripDetector::State;

namespace
{
    /** Simulates an audio interface loopback cable with a fixed delay.
        Real hardware always has delay >= one block, which this models: the input for
        absolute sample t is output[t - delay], produced by an earlier block. */
    SamplePosition runLoopback (RoundTripDetector& detector, int blockSize, int delaySamples, int maxBlocks, float gain = 0.5f)
    {
        std::vector<float> history;  // every output sample so far
        std::vector<float> in (static_cast<size_t> (blockSize)), out (static_cast<size_t> (blockSize));

        for (int b = 0; b < maxBlocks; ++b)
        {
            const auto blockStart = static_cast<SamplePosition> (b) * blockSize;

            for (int i = 0; i < blockSize; ++i)
            {
                const auto source = blockStart + i - delaySamples;
                in[static_cast<size_t> (i)] = source >= 0 ? history[static_cast<size_t> (source)] * gain : 0.0f;
            }

            std::fill (out.begin(), out.end(), 0.0f);
            detector.processBlock (in.data(), out.data(), blockSize);
            history.insert (history.end(), out.begin(), out.end());

            if (detector.state() != State::listening && detector.state() != State::armed)
                break;
        }

        return detector.lastMeasurementSamples();
    }
}

TEST_CASE ("Round-trip detector measures the loopback delay exactly", "[core][latency]")
{
    const auto blockSize = GENERATE (32, 64, 256, 512);
    const auto extra = GENERATE (0, 37, 1024, 2111);
    const auto delay = blockSize + extra;  // hardware delay is never shorter than one block

    RoundTripDetector detector;
    detector.arm (48000.0);
    const auto measured = runLoopback (detector, blockSize, delay, 1000);

    INFO ("block " << blockSize << " delay " << delay);
    CHECK (detector.state() == State::measured);
    CHECK (measured == delay);
}

TEST_CASE ("Round-trip detector times out without a loopback", "[core][latency]")
{
    RoundTripDetector detector;
    detector.arm (48000.0, 0.1f, 0.1);

    std::vector<float> silence (256, 0.0f), out (256, 0.0f);
    for (int i = 0; i < 100 && detector.state() != State::timedOut; ++i)
        detector.processBlock (silence.data(), out.data(), 256);

    CHECK (detector.state() == State::timedOut);
    CHECK (detector.lastMeasurementSamples() == -1);
}

TEST_CASE ("Round-trip detector ignores signal below threshold", "[core][latency]")
{
    RoundTripDetector detector;
    detector.arm (48000.0, 0.1f, 1.0);
    const auto measured = runLoopback (detector, 128, 500, 1000, 0.05f);  // loop too quiet

    CHECK (detector.state() == State::timedOut);
    CHECK (measured == -1);
}

TEST_CASE ("Round-trip detector emits exactly one impulse and can be cancelled", "[core][latency]")
{
    RoundTripDetector detector;
    std::vector<float> in (64, 0.0f), out (64, 0.0f);

    detector.processBlock (in.data(), out.data(), 64);
    CHECK (out[0] == 0.0f);  // idle: no output

    detector.arm (48000.0);
    detector.processBlock (in.data(), out.data(), 64);
    CHECK (out[0] == 1.0f);
    CHECK (detector.state() == State::listening);

    std::fill (out.begin(), out.end(), 0.0f);
    detector.processBlock (in.data(), out.data(), 64);
    CHECK (out[0] == 0.0f);

    detector.cancel();
    CHECK (detector.state() == State::idle);
}
