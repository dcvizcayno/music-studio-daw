#include "SampleLibraryFile.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ms;
using model::samples::Category;

namespace
{
    void writeWav (const juce::File& file, double seconds, auto&& fn)
    {
        (void) file.getParentDirectory().createDirectory();
        juce::AudioBuffer<float> buffer (1, static_cast<int> (seconds * 48000.0));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, static_cast<float> (fn (i / 48000.0)));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = file.createOutputStream();
        REQUIRE (out != nullptr);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()));
    }

    double kickAt (double t)
    {
        static double phase = 0.0;
        if (t == 0.0) phase = 0.0;
        phase += 6.283185307179586 * (50.0 + 110.0 * std::exp (-t * 30.0)) / 48000.0;
        return 0.9 * std::sin (phase) * std::exp (-t * 7.0);
    }

    app::sampleLibrary::Library scan (const juce::Array<juce::File>& roots, app::sampleLibrary::Library previous)
    {
        app::sampleLibrary::Scanner scanner (roots, std::move (previous));
        scanner.begin();
        for (int i = 0; i < 1000 && ! scanner.finished(); ++i)
            juce::Thread::sleep (10);
        REQUIRE (scanner.finished());
        return scanner.take();
    }
}

TEST_CASE ("Sample library file: a scan sorts files, keeps corrections and saves", "[samples]")
{
    juce::TemporaryFile tempDir;
    const auto root = tempDir.getFile();
    REQUIRE (root.createDirectory());
    const auto named = root.getChildFile ("Kicks").getChildFile ("hit 1.wav");
    const auto unnamed = root.getChildFile ("Misc").getChildFile ("thing.wav");
    writeWav (named, 0.8, kickAt);
    writeWav (unnamed, 0.8, kickAt);
    (void) root.getChildFile ("notes.txt").replaceWithText ("not audio");

    auto lib = scan ({ root }, {});
    REQUIRE (lib.entries().size() == 2);
    const auto* a = lib.find (named.getFullPathName());
    REQUIRE (a != nullptr);
    CHECK (a->category == Category::kick);
    CHECK (a->source == model::samples::Source::name);
    CHECK (a->analysed);
    CHECK (a->rootKey > 0);
    const auto* b = lib.find (unnamed.getFullPathName());
    REQUIRE (b != nullptr);
    CHECK (b->category == Category::kick);
    CHECK (b->source == model::samples::Source::sound);
    CHECK (lib.count (Category::kick) == 2);

    // A correction survives a rescan; a deleted file drops out; the file round-trips.
    REQUIRE (lib.correct (unnamed.getFullPathName(), Category::tom));
    REQUIRE (named.deleteFile());
    lib = scan ({ root }, lib);
    CHECK (lib.entries().size() == 1);
    CHECK (lib.find (unnamed.getFullPathName())->category == Category::tom);
    CHECK (lib.scannedAt() > 0);

    const auto saved = root.getChildFile ("library.json");
    REQUIRE (lib.save (saved));
    const auto loaded = app::sampleLibrary::Library::load (saved);
    CHECK (loaded.entries() == lib.entries());
    CHECK (app::sampleLibrary::Library::fromJson (juce::var ("nonsense")).empty());
    (void) root.deleteRecursively();
}

TEST_CASE ("Sample library file: an unplugged folder keeps its files", "[samples]")
{
    app::sampleLibrary::Library previous;
    model::samples::Entry e;
    const auto missingRoot = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-no-such-drive-4821");
    e.path = missingRoot.getChildFile ("Kicks/a.wav").getFullPathName().toStdString();
    model::samples::correct (e, Category::snare);
    previous.put (e);
    const auto merged = app::sampleLibrary::merge (previous, {}, { missingRoot });
    REQUIRE (merged.entries().size() == 1);
    CHECK (merged.entries().begin()->second.category == Category::snare);
}
