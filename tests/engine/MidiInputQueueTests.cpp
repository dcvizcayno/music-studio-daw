#include <ms/engine/MidiInputQueue.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>
#include <vector>

using ms::engine::MidiInputQueue;

TEST_CASE ("MIDI queue delivers messages in order and drops SysEx", "[engine][midi]")
{
    MidiInputQueue queue;
    CHECK (queue.push (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100)));
    CHECK (queue.push (juce::MidiMessage::controllerEvent (2, 7, 64)));
    CHECK (queue.push (juce::MidiMessage::noteOff (1, 60)));

    const juce::uint8 sysex[] = { 0x7e, 0x7f, 0x09, 0x01 };
    CHECK_FALSE (queue.push (juce::MidiMessage::createSysExMessage (sysex, sizeof (sysex))));

    std::vector<MidiInputQueue::Event> received;
    queue.popAll ([&] (const MidiInputQueue::Event& e) { received.push_back (e); });

    REQUIRE (received.size() == 3);
    CHECK (received[0].data[0] == 0x90);
    CHECK (received[0].data[1] == 60);
    CHECK (received[1].data[0] == 0xb1);
    CHECK (received[2].data[0] == 0x80);

    int more = 0;
    queue.popAll ([&] (const MidiInputQueue::Event&) { ++more; });
    CHECK (more == 0);
}

TEST_CASE ("MIDI queue reports overflow instead of blocking", "[engine][midi]")
{
    MidiInputQueue queue;
    int accepted = 0;
    for (int i = 0; i < 5000; ++i)
        accepted += queue.push (juce::MidiMessage::noteOn (1, i % 128, (juce::uint8) 1)) ? 1 : 0;

    CHECK (accepted > 1000);
    CHECK (accepted < 5000);
}

TEST_CASE ("MIDI queue is safe with several producers and one consumer", "[engine][midi]")
{
    MidiInputQueue queue;
    constexpr int perProducer = 20000;
    std::atomic<bool> done { false };
    std::atomic<int> pushed { 0 };
    int consumed = 0;

    std::vector<std::thread> producers;
    for (int p = 0; p < 3; ++p)
        producers.emplace_back ([&]
        {
            for (int i = 0; i < perProducer; ++i)
                while (! queue.push (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 1)))
                    std::this_thread::yield();
            pushed += perProducer;
        });

    std::thread consumer ([&]
    {
        while (! done.load() || consumed < pushed.load())
            queue.popAll ([&] (const MidiInputQueue::Event& e) { if (e.data[0] == 0x90) ++consumed; });
    });

    for (auto& t : producers)
        t.join();
    done = true;
    consumer.join();

    CHECK (consumed == 3 * perProducer);
}

#include <ms/engine/MidiMonitor.h>

TEST_CASE ("The MIDI monitor keeps the newest messages in order", "[engine][midi]")
{
    ms::engine::MidiMonitor monitor;
    CHECK (monitor.count() == 0);
    CHECK (monitor.since (0).empty());

    monitor.push ("Keys", juce::MidiMessage::noteOn (1, 60, 0.8f), true);
    monitor.push ("Pads", juce::MidiMessage::controllerEvent (10, 7, 100), false);
    REQUIRE (monitor.count() == 2);
    auto events = monitor.since (0);
    REQUIRE (events.size() == 2);
    CHECK (events[0].device == "Keys");
    CHECK (events[0].message.isNoteOn());
    CHECK (events[0].played);
    CHECK (events[1].device == "Pads");
    CHECK_FALSE (events[1].played);
    CHECK (monitor.since (1).size() == 1);
    CHECK (monitor.since (2).empty());

    // Past its capacity only the newest are kept, still oldest first.
    for (int i = 0; i < ms::engine::MidiMonitor::capacity + 10; ++i)
        monitor.push ("Keys", juce::MidiMessage::noteOn (1, i % 128, 0.5f), true);
    events = monitor.since (0);
    REQUIRE (static_cast<int> (events.size()) == ms::engine::MidiMonitor::capacity);
    CHECK (events.front().serial == monitor.count() - ms::engine::MidiMonitor::capacity + 1);
    CHECK (events.back().serial == monitor.count());
}

TEST_CASE ("P2-3 MidiInputQueue preserves hardware timestamps and maps them to exact intra-block sample offsets",
           "[p2-3][engine][midi]")
{
    MidiInputQueue queue;
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr double blockStart = 100.0;

    auto m1 = juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100);
    m1.setTimeStamp (blockStart + 137.0 / sr);
    auto m2 = juce::MidiMessage::noteOn (1, 64, (juce::uint8) 110);
    m2.setTimeStamp (blockStart + 412.0 / sr);
    auto mEarly = juce::MidiMessage::noteOn (1, 67, (juce::uint8) 90);
    mEarly.setTimeStamp (blockStart - 0.010);
    auto mLate = juce::MidiMessage::noteOff (1, 60);
    mLate.setTimeStamp (blockStart + 0.050);

    REQUIRE (queue.push (m1));
    REQUIRE (queue.push (m2));
    REQUIRE (queue.push (mEarly));
    REQUIRE (queue.push (mLate));

    std::vector<int> offsets;
    queue.popAll ([&] (const MidiInputQueue::Event& e)
    {
        offsets.push_back (MidiInputQueue::sampleOffsetForTimestamp (e.timestampSeconds, blockStart, sr, block));
    });
    REQUIRE (offsets.size() == 4);
    CHECK (offsets[0] == 137);
    CHECK (offsets[1] == 412);
    CHECK (offsets[2] == 0);
    CHECK (offsets[3] == block - 1);
}
