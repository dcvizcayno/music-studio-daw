#include <ms/core/Paths.h>
#include <ms/engine/EngineProcessor.h>
#include <ms/engine/HostedPlugin.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

using namespace ms;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    std::filesystem::path testPlugin (const char* utf8Path) { return core::pathFromUtf8 (utf8Path); }

    struct Rendered
    {
        std::vector<float> left, right;
    };

    /** Plays one note for `seconds`, then releases it and renders one more block. */
    Rendered playNote (engine::HostedPlugin& plugin, int key, double seconds)
    {
        Rendered out;
        std::vector<float> l (blockSize), r (blockSize);
        float* channels[] = { l.data(), r.data() };

        juce::MidiBuffer noteOn;
        noteOn.addEvent (juce::MidiMessage::noteOn (1, key, (juce::uint8) 100), 0);
        const juce::MidiBuffer none;

        const auto blocks = static_cast<int> (seconds * sampleRate / blockSize);
        for (int b = 0; b < blocks; ++b)
        {
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            plugin.process (channels, 2, blockSize, b == 0 ? noteOn : none);
            out.left.insert (out.left.end(), l.begin(), l.end());
            out.right.insert (out.right.end(), r.begin(), r.end());
        }

        juce::MidiBuffer noteOff;
        noteOff.addEvent (juce::MidiMessage::noteOff (1, key), 0);
        plugin.process (channels, 2, blockSize, noteOff);
        out.left.insert (out.left.end(), l.begin(), l.end());
        return out;
    }

    int zeroCrossingsUp (const float* data, size_t count)
    {
        int crossings = 0;
        for (size_t i = 1; i < count; ++i)
            if (data[i - 1] <= 0.0f && data[i] > 0.0f)
                ++crossings;
        return crossings;
    }

    float rms (const float* data, size_t count)
    {
        double sum = 0.0;
        for (size_t i = 0; i < count; ++i)
            sum += static_cast<double> (data[i]) * data[i];
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    }

    void checkSineInstrument (engine::HostedPlugin& plugin)
    {
        std::string error;
        REQUIRE (plugin.prepare (sampleRate, blockSize, error));

        const auto rendered = playNote (plugin, 69, 1.0);  // A4 = 440 Hz
        const auto oneSecond = static_cast<size_t> (sampleRate / blockSize) * blockSize;
        REQUIRE (rendered.left.size() == oneSecond + blockSize);

        const auto crossings = zeroCrossingsUp (rendered.left.data(), oneSecond);
        INFO ("upward zero crossings in ~1 s: " << crossings);
        CHECK (std::abs (crossings - 440) <= 3);
        CHECK (std::abs (rms (rendered.left.data(), oneSecond) - 0.3536f) < 0.01f);
        CHECK (rendered.right == std::vector<float> (rendered.right.begin(), rendered.right.end()));

        // The block after note-off is silent (both fixtures stop immediately).
        CHECK (rms (rendered.left.data() + oneSecond, blockSize) < 1.0e-6f);

        plugin.release();
    }
}

TEST_CASE ("CLAP instrument loads, reports info and plays the right pitch", "[plugins][clap]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (MS_TEST_CLAP_PLUGIN), sampleRate, blockSize, error);
    INFO (error);
    REQUIRE (plugin != nullptr);

    const auto info = plugin->info();
    CHECK (info.name == "MS Test Sine");
    CHECK (info.format == "CLAP");
    CHECK (info.isInstrument);
    CHECK_FALSE (info.hasEditor);

    checkSineInstrument (*plugin);
}

TEST_CASE ("VST3 instrument loads, reports info and plays the right pitch", "[plugins][vst3]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (MS_TEST_VST3_PLUGIN), sampleRate, blockSize, error);
    INFO (error);
    REQUIRE (plugin != nullptr);

    const auto info = plugin->info();
    CHECK (info.name == "MS Test Sine VST3");
    CHECK (info.format == "VST3");
    CHECK (info.isInstrument);

    checkSineInstrument (*plugin);
}

TEST_CASE ("Plugin loading fails cleanly for bad files", "[plugins]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto dir = juce::File::createTempFile ("ms-plugin-test");
    dir.createDirectory();

    std::string error;
    CHECK (engine::loadPluginFile (core::pathFromUtf8 (dir.getChildFile ("missing.clap").getFullPathName().toStdString()),
                                   sampleRate, blockSize, error) == nullptr);
    CHECK_FALSE (error.empty());

    const auto fake = dir.getChildFile ("not-a-plugin.clap");
    fake.replaceWithText ("hello");
    error.clear();
    CHECK (engine::loadPluginFile (core::pathFromUtf8 (fake.getFullPathName().toStdString()), sampleRate, blockSize, error) == nullptr);
    CHECK_FALSE (error.empty());

    const auto fakeVst3 = dir.getChildFile ("not-a-plugin.vst3");
    fakeVst3.replaceWithText ("hello");
    error.clear();
    CHECK (engine::loadPluginFile (core::pathFromUtf8 (fakeVst3.getFullPathName().toStdString()), sampleRate, blockSize, error) == nullptr);
    CHECK_FALSE (error.empty());

    dir.deleteRecursively();
}

TEST_CASE ("Engine plays queued notes through the instrument slot", "[plugins][engine]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto file = GENERATE (as<const char*> {}, MS_TEST_CLAP_PLUGIN, MS_TEST_VST3_PLUGIN);
    INFO (file);

    juce::TimeSliceThread disk ("test disk");
    disk.startThread();
    engine::EngineProcessor processor (disk);
    processor.prepare (sampleRate, blockSize, 0, 2);

    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (file), sampleRate, blockSize, error);
    REQUIRE (plugin != nullptr);
    REQUIRE (processor.setInstrument (std::move (plugin)).ok());

    std::vector<float> l (blockSize), r (blockSize);
    float* outs[] = { l.data(), r.data() };

    processor.process (nullptr, 0, outs, 2, blockSize);
    CHECK (rms (l.data(), blockSize) == 0.0f);  // nothing played yet

    REQUIRE (processor.queueMidi (juce::MidiMessage::noteOn (1, 69, (juce::uint8) 100)));
    processor.process (nullptr, 0, outs, 2, blockSize);
    CHECK (rms (l.data(), blockSize) > 0.3f);
    CHECK (rms (r.data(), blockSize) > 0.3f);

    REQUIRE (processor.queueMidi (juce::MidiMessage::noteOff (1, 69)));
    processor.process (nullptr, 0, outs, 2, blockSize);
    processor.process (nullptr, 0, outs, 2, blockSize);
    CHECK (rms (l.data(), blockSize) < 1.0e-6f);

    REQUIRE (processor.setInstrument (nullptr).ok());
    processor.release();
    disk.stopThread (2000);
}

TEST_CASE ("Instruments can be swapped while the audio thread is running", "[plugins][engine][threads]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    juce::TimeSliceThread disk ("test disk");
    disk.startThread();
    engine::EngineProcessor processor (disk);
    processor.prepare (sampleRate, blockSize, 0, 2);

    std::atomic<bool> running { true };
    std::atomic<int> callbacks { 0 };

    std::thread audioThread ([&]
    {
        std::vector<float> l (blockSize), r (blockSize);
        float* outs[] = { l.data(), r.data() };
        while (running.load())
        {
            processor.process (nullptr, 0, outs, 2, blockSize);
            ++callbacks;
        }
    });

    const char* files[] = { MS_TEST_CLAP_PLUGIN, MS_TEST_VST3_PLUGIN };
    for (int i = 0; i < 20; ++i)
    {
        processor.queueMidi (juce::MidiMessage::noteOn (1, 60 + i, (juce::uint8) 100));

        std::string error;
        auto plugin = i % 3 == 2 ? nullptr
                                 : engine::loadPluginFile (testPlugin (files[i % 2]), sampleRate, blockSize, error);
        if (i % 3 != 2)
            REQUIRE (plugin != nullptr);
        REQUIRE (processor.setInstrument (std::move (plugin)).ok());
    }

    REQUIRE (processor.setInstrument (nullptr).ok());
    running = false;
    audioThread.join();
    CHECK (callbacks.load() > 0);

    processor.release();
    disk.stopThread (2000);
}

namespace
{
    std::vector<std::uint8_t> levelState (float level)
    {
        std::vector<std::uint8_t> bytes { 'M', 'S', 'v', '1', 0, 0, 0, 0 };
        std::memcpy (bytes.data() + 4, &level, 4);
        return bytes;
    }

    float noteRms (engine::HostedPlugin& plugin)
    {
        std::string error;
        REQUIRE (plugin.prepare (sampleRate, blockSize, error));
        const auto rendered = playNote (plugin, 69, 0.5);
        plugin.release();
        const auto n = static_cast<size_t> (0.5 * sampleRate / blockSize) * blockSize;
        return rms (rendered.left.data(), n);
    }
}

TEST_CASE ("CLAP plugin state saves and restores", "[plugins][clap][state]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (MS_TEST_CLAP_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (plugin != nullptr);

    std::vector<std::uint8_t> saved;
    REQUIRE (plugin->saveState (saved));
    CHECK (saved == levelState (0.5f));

    // A fresh instance takes a stored state and sounds like it.
    auto other = engine::loadPluginFile (testPlugin (MS_TEST_CLAP_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (other != nullptr);
    REQUIRE (other->loadState (levelState (0.25f)));
    CHECK (std::abs (noteRms (*other) - 0.25f * 0.7071f) < 0.005f);
    REQUIRE (other->saveState (saved));
    CHECK (saved == levelState (0.25f));

    // Rejected states leave the plugin as it was.
    CHECK_FALSE (other->loadState ({ 'x', 'y' }));
    CHECK_FALSE (other->loadState ({}));
    REQUIRE (other->saveState (saved));
    CHECK (saved == levelState (0.25f));
}

TEST_CASE ("VST3 plugin state round-trips through the host", "[plugins][vst3][state]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (MS_TEST_VST3_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (plugin != nullptr);

    std::vector<std::uint8_t> saved;
    REQUIRE (plugin->saveState (saved));
    CHECK_FALSE (saved.empty());

    auto other = engine::loadPluginFile (testPlugin (MS_TEST_VST3_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (other != nullptr);
    CHECK (other->loadState (saved));
    CHECK (std::abs (noteRms (*other) - 0.5f * 0.7071f) < 0.005f);
    CHECK_FALSE (other->loadState ({}));
}

TEST_CASE ("Plugin parameters are listed and automatable on both hosts", "[plugins][parameters]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const char* paths[] = { MS_TEST_CLAP_PLUGIN, MS_TEST_VST3_PLUGIN };
    for (const auto* path : paths)
    {
        std::string error;
        auto plugin = engine::loadPluginFile (testPlugin (path), sampleRate, blockSize, error);
        INFO (path << " " << error);
        REQUIRE (plugin != nullptr);

        const auto params = plugin->parameters();
        REQUIRE (params.size() >= 1);
        int gainIndex = -1;
        for (size_t i = 0; i < params.size(); ++i)
            if (juce::String (params[i].name).equalsIgnoreCase ("Gain"))
                gainIndex = static_cast<int> (i);
        REQUIRE (gainIndex >= 0);
        CHECK (std::abs (params[static_cast<size_t> (gainIndex)].defaultValue - 0.5f) < 1.0e-3f);   // 1 of 0..2
        CHECK (std::abs (plugin->parameterValue (gainIndex) - 0.5f) < 1.0e-3f);

        REQUIRE (plugin->prepare (sampleRate, blockSize, error));
        const auto normal = playNote (*plugin, 69, 0.2);
        plugin->setParameter (gainIndex, 0.25f);   // gain 0.5: half the level
        const auto quiet = playNote (*plugin, 69, 0.2);
        const auto count = normal.left.size() - blockSize;
        CHECK (std::abs (rms (quiet.left.data() + blockSize, count - blockSize) / rms (normal.left.data() + blockSize, count - blockSize) - 0.5f) < 0.02f);
        CHECK (std::abs (plugin->parameterValue (gainIndex) - 0.25f) < 1.0e-3f);
        plugin->release();
    }
}

TEST_CASE ("A CLAP parameter can be set from another thread while the plugin plays", "[plugins][parameters][rtsafety]")
{
    // Audit M6: setParameter() wrote an unguarded list the audio thread read, so a call from any
    // thread other than the audio thread raced with process(). ThreadSanitizer checks this in CI.
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (MS_TEST_CLAP_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (plugin != nullptr);
    const auto params = plugin->parameters();
    REQUIRE (! params.empty());
    REQUIRE (plugin->prepare (sampleRate, blockSize, error));

    std::atomic<bool> stop { false };
    std::thread audio ([&]
    {
        std::vector<float> l (blockSize), r (blockSize);
        float* outs[2] { l.data(), r.data() };
        const juce::MidiBuffer none;
        while (! stop.load())
            plugin->process (outs, 2, blockSize, none);
    });
    for (int i = 0; i < 20000; ++i)
        for (int p = 0; p < static_cast<int> (params.size()); ++p)
            plugin->setParameter (p, static_cast<float> (i % 100) / 100.0f);
    for (int p = 0; p < static_cast<int> (params.size()); ++p)
        plugin->setParameter (p, 0.25f);
    std::this_thread::sleep_for (std::chrono::milliseconds (50));   // a few blocks take the last values
    stop.store (true);
    audio.join();

    for (int p = 0; p < static_cast<int> (params.size()); ++p)
        if (params[static_cast<size_t> (p)].steps == 0)   // stepped ones round to a step
            CHECK (std::abs (plugin->parameterValue (p) - 0.25f) < 1.0e-2f);
    plugin->release();
}

TEST_CASE ("A CLAP instrument hears per-note fine pitch as a note expression", "[plugins][clap][expression]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    auto plugin = engine::loadPluginFile (testPlugin (MS_TEST_CLAP_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (plugin != nullptr);
    REQUIRE (plugin->prepare (sampleRate, blockSize, error));
    CHECK (plugin->takesNoteExpressions());

    // The player's message for "the next A4 is one semitone up" (fine pitch 1.0), then the note.
    std::vector<float> l (blockSize), r (blockSize);
    float* channels[] = { l.data(), r.data() };
    juce::MidiBuffer first;
    const std::uint8_t up[] { 0xf0, 0x7d, 0x4d, 2, 69, 64, 0x7f, 0x7f, 0xf7 };
    first.addEvent (up, 9, 0);
    first.addEvent (juce::MidiMessage::noteOn (1, 69, (juce::uint8) 100), 0);
    const juce::MidiBuffer none;
    std::vector<float> left;
    const auto blocks = static_cast<int> (sampleRate / blockSize);
    for (int b = 0; b < blocks; ++b)
    {
        plugin->process (channels, 2, blockSize, b == 0 ? first : none);
        left.insert (left.end(), l.begin(), l.end());
    }
    const auto crossings = zeroCrossingsUp (left.data(), left.size());
    INFO ("upward zero crossings in ~1 s: " << crossings);
    CHECK (std::abs (crossings - 466) <= 4);   // A#4 = 466.2 Hz

    // VST3 plugins never take them (JUCE hosts them with MIDI 1.0).
    auto vst3 = engine::loadPluginFile (testPlugin (MS_TEST_VST3_PLUGIN), sampleRate, blockSize, error);
    REQUIRE (vst3 != nullptr);
    CHECK_FALSE (vst3->takesNoteExpressions());
    plugin->release();
}
