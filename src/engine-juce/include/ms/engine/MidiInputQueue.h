#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ms::engine
{
    /** Short MIDI messages from any number of producer threads (UI keyboard, MIDI
        devices) to the audio thread, preserving hardware timestamps for sample-accurate
        intra-block placement (P2-3, ADR-0177).

        Consumer side (audio thread) is wait-free: AbstractFifo, no locks, no allocation.
        Producers serialise on a spin lock among themselves, never with the consumer.
        Messages longer than 3 bytes (SysEx) are dropped. */
    class MidiInputQueue
    {
    public:
        struct Event
        {
            std::uint8_t data[3] {};
            std::uint8_t size = 0;
            double timestampSeconds = 0.0;   ///< hi-res hardware or steady-clock timestamp (seconds)
        };

        /** Converts an event timestamp to a clamped sample offset [0, numSamples - 1] inside an audio block. */
        [[nodiscard]] static int sampleOffsetForTimestamp (double eventTimestampSec, double blockStartSec,
                                                           double sampleRate, int numSamples) noexcept
        {
            if (numSamples <= 1 || sampleRate <= 0.0 || eventTimestampSec <= 0.0 || blockStartSec <= 0.0)
                return 0;
            const double deltaSec = eventTimestampSec - blockStartSec;
            const auto offset = static_cast<long long> (std::llround (deltaSec * sampleRate));
            return static_cast<int> (std::clamp<long long> (offset, 0, numSamples - 1));
        }

        /** Any thread except the audio thread. Preserves message.getTimeStamp() when set, otherwise
            stamps with JUCE's high-resolution steady clock. Returns false if full or unsupported. */
        bool push (const juce::MidiMessage& message) noexcept
        {
            const auto numBytes = message.getRawDataSize();
            if (numBytes <= 0 || numBytes > 3)
                return false;

            const double rawTs = message.getTimeStamp();
            const double ts = (rawTs > 0.0 && std::isfinite (rawTs))
                                  ? rawTs
                                  : (juce::Time::getMillisecondCounterHiRes() * 0.001);

            const juce::SpinLock::ScopedLockType lock (producerLock);
            const auto scope = fifo.write (1);
            if (scope.blockSize1 + scope.blockSize2 != 1)
                return false;

            auto& event = events[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)];
            event.size = static_cast<std::uint8_t> (numBytes);
            event.timestampSeconds = ts;
            for (int i = 0; i < numBytes; ++i)
                event.data[i] = message.getRawData()[i];
            return true;
        }

        /** Audio thread. Calls fn (const Event&) for every queued event, oldest first. */
        template <typename Fn>
        void popAll (Fn&& fn) noexcept
        {
            const auto ready = fifo.getNumReady();
            if (ready <= 0)
                return;

            const auto scope = fifo.read (ready);
            for (int i = 0; i < scope.blockSize1; ++i) fn (events[static_cast<size_t> (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i) fn (events[static_cast<size_t> (scope.startIndex2 + i)]);
        }

    private:
        static constexpr int capacity = 1024;
        juce::AbstractFifo fifo { capacity };
        std::array<Event, capacity> events {};
        juce::SpinLock producerLock;
    };
}
