#include "BrowserLibrary.h"
#include "SampleLibraryFile.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <random>
#include <thread>

using namespace ms;
using model::samples::Category;

namespace
{
    /** A new folder named with decimal digits only. juce::TemporaryFile names are random hex, and the
        sorter reads folder names too: a "bd" or "sd" in one sorts every file under it as a drum. */
    juce::File freshFolder()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("ms-samples-" + juce::String (std::random_device {}()), {}, false);
    }

    void writeWav (const juce::File& file, double seconds, auto&& fn)
    {
        (void) file.getParentDirectory().createDirectory();
        (void) file.deleteFile();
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
    const auto root = freshFolder();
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

TEST_CASE ("Sample library file: groove voices take a starred sample of the right kind", "[samples]")
{
    const auto root = freshFolder();
    REQUIRE (root.createDirectory());
    app::sampleLibrary::Library lib;
    auto add = [&] (const juce::String& name, Category c, std::vector<std::string> styles = {}, int rootKey = -1)
    {
        const auto f = root.getChildFile (name);
        REQUIRE (f.replaceWithText ("x"));
        model::samples::Entry e;
        e.path = f.getFullPathName().toStdString();
        e.category = c;
        e.styles = std::move (styles);
        e.rootKey = rootKey;
        lib.put (e);
        return f.getFullPathName();
    };
    const auto kickA = add ("a kick.wav", Category::kick);
    const auto kickB = add ("b kick.wav", Category::kick);
    const auto snare = add ("snare.wav", Category::snare);
    const auto rim = add ("rim.wav", Category::snare, { "rim" });
    const auto highTom = add ("tom hi.wav", Category::tom, {}, 50);
    const auto lowTom = add ("tom lo.wav", Category::tom, {}, 40);
    const auto shaker = add ("Shaker 2.wav", Category::percussion);
    model::samples::Entry gone;
    gone.path = root.getChildFile ("gone.wav").getFullPathName().toStdString();
    gone.category = Category::clap;
    lib.put (gone);

    using V = model::grooves::Voice;
    const auto none = [] (const juce::String&) { return false; };
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::kick, none) == kickA);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::kick, [&] (const juce::String& p) { return p == kickB; }) == kickB);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::snare, none) == snare);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::crossStick, none) == rim);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::highTom, none) == highTom);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::lowTom, none) == lowTom);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::shaker, none) == shaker);
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::clap, none).isEmpty());      // the file is gone
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::pedalHat, none).isEmpty());
    CHECK (app::sampleLibrary::sampleForVoice (lib, V::ride, none).isEmpty());
    (void) root.deleteRecursively();
}

TEST_CASE ("Sample library file: F08 background similarity job caches, invalidates, cancels and preserves tags", "[samples][f08]")
{
    const auto root = freshFolder();
    REQUIRE (root.createDirectory());

    auto writeSnare = [&] (const juce::File& file, double gain)
    {
        std::mt19937 rng (42);
        std::uniform_real_distribution<double> noise (-1.0, 1.0);
        const double a = 1.0 - std::exp (-6.283185307179586 * 1500.0 / 48000.0);
        double lp1 = 0.0, lp2 = 0.0, phase = 0.0;
        writeWav (file, 0.45, [&] (double t)
        {
            const double x = noise (rng);
            lp1 += a * (x - lp1);
            const double h1 = x - lp1;
            lp2 += a * (h1 - lp2);
            const double y = h1 - lp2;
            phase += 6.283185307179586 * 190.0 / 48000.0;
            return gain * (0.55 * y + 0.35 * std::sin (phase)) * std::exp (-t * 14.0);
        });
    };
    auto writeCymbal = [&] (const juce::File& file)
    {
        std::mt19937 rng (99);
        std::uniform_real_distribution<double> noise (-1.0, 1.0);
        const double a = 1.0 - std::exp (-6.283185307179586 * 7500.0 / 48000.0);
        double lp1 = 0.0, lp2 = 0.0;
        writeWav (file, 0.9, [&] (double t)
        {
            const double x = noise (rng);
            lp1 += a * (x - lp1);
            const double h1 = x - lp1;
            lp2 += a * (h1 - lp2);
            return 0.6 * (h1 - lp2) * std::exp (-t * 4.5);
        });
    };

    // Randomized filenames with no hints.
    const auto snareRef = root.getChildFile ("p9x2_one.wav");
    const auto snareQuiet = root.getChildFile ("k4m7_two.wav");
    const auto kickFile = root.getChildFile ("r8n1_three.wav");
    const auto cymbalFile = root.getChildFile ("v3b6_four.wav");
    writeSnare (snareRef, 0.8);
    writeSnare (snareQuiet, 0.3);
    writeWav (kickFile, 0.7, kickAt);
    writeCymbal (cymbalFile);

    // Existing browser tags and stars must remain completely untouched.
    app::browser::Library browserLib;
    const auto quietKey = "audio:" + snareQuiet.getFullPathName();
    browserLib.toggleStarred (quietKey);
    browserLib.setTags (quietKey, { "fav", "punchy" });

    // Run similarity search while simulating concurrent real-time audio block rendering.
    std::atomic<bool> stopAudio { false };
    std::atomic<int> blocksRendered { 0 };
    std::atomic<bool> nonFiniteAudio { false };
    std::thread audioSim ([&]
    {
        double phase = 0.0;
        while (! stopAudio.load (std::memory_order_relaxed))
        {
            float block[256];
            for (int i = 0; i < 256; ++i)
            {
                phase += 6.283185307179586 * 220.0 / 48000.0;
                block[i] = static_cast<float> (0.25 * std::sin (phase));
                if (! std::isfinite (block[i]))
                    nonFiniteAudio.store (true, std::memory_order_relaxed);
            }
            blocksRendered.fetch_add (1, std::memory_order_relaxed);
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
    });

    app::sampleLibrary::SimilarityJob job (snareRef, { root }, {});
    job.begin();
    for (int i = 0; i < 1000 && ! job.finished(); ++i)
        juce::Thread::sleep (10);
    REQUIRE (job.finished());
    stopAudio.store (true, std::memory_order_relaxed);
    audioSim.join();

    CHECK (! nonFiniteAudio.load());
    CHECK (blocksRendered.load() >= 1);

    const auto res = job.take();
    CHECK (! res.cancelled);
    CHECK (res.error.isEmpty());
    REQUIRE (res.matches.size() == 3);
    CHECK (res.matches[0].path == snareQuiet.getFullPathName().toStdString());
    CHECK (res.matches[0].score > 0.99);
    CHECK (res.matches[0].score > res.matches[1].score + 0.15);

    // Stars & tags untouched.
    CHECK (browserLib.isStarred (quietKey));
    CHECK (browserLib.tags (quietKey) == juce::StringArray { "fav", "punchy" });

    // Cache persists across sessions with features intact.
    const auto cacheFile = root.getChildFile ("sample-library.json");
    REQUIRE (res.updatedLibrary.save (cacheFile));
    const auto reloaded = app::sampleLibrary::Library::load (cacheFile);
    const auto* cachedSnare = reloaded.find (snareQuiet.getFullPathName());
    REQUIRE (cachedSnare != nullptr);
    REQUIRE (cachedSnare->features.has_value());
    CHECK (cachedSnare->features->brightHz > 0.0);

    // Modifying a file invalidates its cache entry (explicitly bump mtime by +5 s to avoid NTFS 1 s granularity).
    writeWav (snareQuiet, 0.7, kickAt);
    REQUIRE (snareQuiet.setLastModificationTime (snareQuiet.getLastModificationTime() + juce::RelativeTime::seconds (5.0)));
    app::sampleLibrary::SimilarityJob afterChange (snareRef, { root }, reloaded);
    afterChange.begin();
    for (int i = 0; i < 1000 && ! afterChange.finished(); ++i)
        juce::Thread::sleep (10);
    REQUIRE (afterChange.finished());
    const auto changedRes = afterChange.take();
    REQUIRE (changedRes.matches.size() == 3);
    // Now that snareQuiet was overwritten with a kick, its similarity to snareRef must drop sharply.
    double changedScore = 1.0;
    for (const auto& m : changedRes.matches)
        if (m.path == snareQuiet.getFullPathName().toStdString())
            changedScore = m.score;
    CHECK (changedScore < 0.85);

    // Missing target file reports error cleanly; missing candidate file is skipped cleanly.
    REQUIRE (cymbalFile.deleteFile());
    {
        app::sampleLibrary::SimilarityJob missingTarget (root.getChildFile ("does_not_exist.wav"), { root }, changedRes.updatedLibrary);
        missingTarget.begin();
        for (int i = 0; i < 500 && ! missingTarget.finished(); ++i)
            juce::Thread::sleep (10);
        REQUIRE (missingTarget.finished());
        const auto mtRes = missingTarget.take();
        CHECK (mtRes.error.isNotEmpty());
        CHECK (mtRes.matches.empty());
    }
    {
        app::sampleLibrary::SimilarityJob missingCandidate (snareRef, { root }, changedRes.updatedLibrary);
        missingCandidate.begin();
        for (int i = 0; i < 500 && ! missingCandidate.finished(); ++i)
            juce::Thread::sleep (10);
        REQUIRE (missingCandidate.finished());
        const auto mcRes = missingCandidate.take();
        CHECK (mcRes.error.isEmpty());
        CHECK (mcRes.matches.size() == 2);
    }

    // Cooperative cancellation exits cleanly without crashing or corrupting existing cache.
    {
        app::sampleLibrary::SimilarityJob cancelJob (snareRef, { root }, changedRes.updatedLibrary);
        cancelJob.cancel();
        cancelJob.begin();
        for (int i = 0; i < 500 && ! cancelJob.finished(); ++i)
            juce::Thread::sleep (10);
        REQUIRE (cancelJob.finished());
        const auto cancelRes = cancelJob.take();
        CHECK (cancelRes.cancelled);
        CHECK (! cancelRes.updatedLibrary.empty());
    }

    (void) root.deleteRecursively();
}
