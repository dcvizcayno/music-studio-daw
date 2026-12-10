#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <array>
#include <atomic>
#include <vector>

namespace ms::engine
{
    /** What arrives from MIDI input devices, for the Setup window's activity light and
        monitor. Written on the MIDI driver's thread (never the audio thread), read on the
        message thread. A short spin lock guards a fixed ring, so nothing allocates while
        holding it: a juce::String copy only bumps a reference count, and short messages
        live inside juce::MidiMessage itself. */
    class MidiMonitor
    {
    public:
        static constexpr int capacity = 256;

        struct Event
        {
            std::uint64_t serial = 0;   ///< 1, 2, 3... in arrival order
            double time = 0.0;          ///< juce::Time::getMillisecondCounterHiRes() at arrival
            juce::String device;        ///< the input's name
            juce::MidiMessage message;
            bool played = true;         ///< false when MIDI input was switched off
        };

        /** From the MIDI thread. */
        void push (const juce::String& device, const juce::MidiMessage& message, bool played) noexcept
        {
            const juce::SpinLock::ScopedLockType lock (guard);
            auto& e = ring[static_cast<size_t> (next % capacity)];
            e.serial = ++next;
            e.time = juce::Time::getMillisecondCounterHiRes();
            e.device = device;
            e.message = message;
            e.played = played;
            total.store (next, std::memory_order_release);
        }

        /** Events with a serial above `after`, oldest first (at most `capacity`). */
        [[nodiscard]] std::vector<Event> since (std::uint64_t after) const
        {
            std::vector<Event> out;
            const juce::SpinLock::ScopedLockType lock (guard);
            const auto first = std::max (after, next > capacity ? next - capacity : std::uint64_t { 0 });
            out.reserve (static_cast<size_t> (next - first));
            for (auto s = first; s < next; ++s)
                out.push_back (ring[static_cast<size_t> (s % capacity)]);
            return out;
        }

        /** How many messages have arrived since the app started (the activity light watches it). */
        [[nodiscard]] std::uint64_t count() const noexcept { return total.load (std::memory_order_acquire); }

    private:
        mutable juce::SpinLock guard;
        std::array<Event, capacity> ring;
        std::uint64_t next = 0;
        std::atomic<std::uint64_t> total { 0 };
    };
}
