#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cstdint>

namespace ms::engine
{
    /** Short MIDI messages from any number of producer threads (UI keyboard, MIDI
        devices) to the audio thread.

        Consumer side (audio thread) is wait-free: AbstractFifo, no locks, no allocation.
        Producers serialise on a spin lock among themselves, never with the consumer.
        Messages longer than 3 bytes (SysEx) are dropped in this spike. */
    class MidiInputQueue
    {
    public:
        struct Event
        {
            std::uint8_t data[3] {};
            std::uint8_t size = 0;
        };

        /** Any thread except the audio thread. Returns false if full or unsupported. */
        bool push (const juce::MidiMessage& message) noexcept
        {
            const auto numBytes = message.getRawDataSize();
            if (numBytes <= 0 || numBytes > 3)
                return false;

            const juce::SpinLock::ScopedLockType lock (producerLock);
            const auto scope = fifo.write (1);
            if (scope.blockSize1 + scope.blockSize2 != 1)
                return false;

            auto& event = events[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)];
            event.size = static_cast<std::uint8_t> (numBytes);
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
