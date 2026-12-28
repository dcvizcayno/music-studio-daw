#include <ms/engine/ProjectPlayer.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/PadDrummer.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

using namespace ms;
namespace dr = ms::model::drummer;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    /** One-second tones as real sample files. */
    struct Samples
    {
        juce::File folder = juce::File::createTempFile ("drummer");
        Samples() { (void) folder.createDirectory(); }
        ~Samples() { (void) folder.deleteRecursively(); }
        std::string tone (const juce::String& name, float level)
        {
            const auto file = folder.getChildFile (name + ".wav");
            juce::AudioBuffer<float> b (1, static_cast<int> (sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (0, i, level * std::sin (static_cast<float> (i) * 0.1f));
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> out (file.createOutputStream());
            auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (sr).withNumChannels (1).withBitsPerSample (24));
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            return file.getFullPathName().toStdString();
        }
    };

    struct Rig
    {
        model::Project song;
        model::Id id;
        engine::ProjectPlayer player;

        Rig()
        {
           #ifdef MS_TEST_SOUNDFONT
            engine::setDefaultSoundFont (MS_TEST_SOUNDFONT);
           #endif
            id = song.addInstrument ("Mr Drummer", model::InstrumentKind::drummer);
            kit() = dr::makeKit ("empty");
            player.prepare (sr, block);
        }
        dr::Kit& kit() { return *song.findInstrument (id)->drummer; }
        dr::Pad& pad (int i) { return kit().pads[static_cast<size_t> (i)]; }
        void load() { player.setProject (song); }
        void hit (int i, int velocity) { player.previewNote (id, pad (i).note, static_cast<float> (velocity) / 127.0f, true); }
        void release (int i) { player.previewNote (id, pad (i).note, 0.0f, false); }
        /** The loudest left and right sample of the last block of `blocks`. */
        std::pair<float, float> run (int blocks)
        {
            std::vector<float> l (block), r (block);
            const juce::MidiBuffer none;
            for (int b = 0; b < blocks; ++b)
            {
                std::fill (l.begin(), l.end(), 0.0f);   // process() adds to what is there
                std::fill (r.begin(), r.end(), 0.0f);
                float* outs[] { l.data(), r.data() };
                player.process (outs, 2, block, none);
            }
            float a = 0.0f, c = 0.0f;
            for (int i = 0; i < block; ++i)
            {
                a = std::max (a, std::fabs (l[static_cast<size_t> (i)]));
                c = std::max (c, std::fabs (r[static_cast<size_t> (i)]));
            }
            return { a, c };
        }
    };
}

TEST_CASE ("Mr Drummer plays the layer for the velocity of the hit", "[drummer][player]")
{
    Samples files;
    Rig rig;
    dr::addSamples (rig.pad (0), { files.tone ("soft", 0.1f), files.tone ("hard", 0.4f) }, true);
    dr::spreadEven (rig.pad (0));
    rig.pad (0).scaleVolume = false;
    rig.load();
    CHECK (rig.player.problems().empty());

    rig.hit (0, 20);
    const auto soft = rig.run (8).first;
    rig.player.stop();
    Rig loud;
    loud.kit() = rig.kit();
    loud.load();
    loud.hit (0, 127);
    const auto hard = loud.run (8).first;
    CHECK (soft > 0.005f);
    CHECK (hard > soft * 3.0f);
    CHECK (hard < soft * 5.0f);
    CHECK (rig.player.drummerHits (rig.id).counts[0] == 1);
    CHECK (loud.player.drummerHits (loud.id).velocities[0] == 127);
}

TEST_CASE ("Mr Drummer: a closed hat cuts an open one, and only that", "[drummer][player]")
{
    Samples files;
    Rig rig;
    const auto tone = files.tone ("open", 0.3f);
    dr::addSamples (rig.pad (0), { tone }, true);
    dr::addSamples (rig.pad (1), { files.tone ("silent", 0.0f) }, true);
    rig.pad (0).cutBy = 1;
    rig.load();
    rig.hit (0, 100);
    CHECK (rig.run (6).first > 0.02f);
    rig.hit (1, 100);
    CHECK (rig.run (6).first > 0.02f);   // no cut group yet
    rig.pad (1).cut = 1;
    rig.player.updateDrummerLive (rig.id, rig.kit());
    CHECK (rig.run (6).first > 0.02f);   // a live edit does not stop a ringing drum
    rig.hit (1, 100);
    CHECK (rig.run (6).first < 0.001f);
}

TEST_CASE ("Mr Drummer: mute, solo and the volume envelope", "[drummer][player]")
{
    Samples files;
    Rig rig;
    const auto tone = files.tone ("tone", 0.3f);
    for (int i = 0; i < 2; ++i)
        dr::addSamples (rig.pad (i), { tone }, true);

    rig.pad (0).muted = true;
    rig.load();
    rig.hit (0, 100);
    CHECK (rig.run (4).first < 1.0e-4f);

    rig.pad (0).muted = false;
    rig.pad (1).solo = true;
    rig.load();
    rig.hit (0, 100);
    CHECK (rig.run (4).first < 1.0e-4f);

    rig.pad (1).solo = false;
    auto& e = rig.pad (0).volumeEnv;
    e.on = true;
    e.attack = 0.0f;
    e.decay = 0.02f;
    e.sustain = 0.5f;
    e.release = 0.02f;
    rig.load();
    rig.hit (0, 100);
    const auto first = rig.run (1).first;
    const auto held = rig.run (20).first;
    CHECK (held > first * 0.35f);
    CHECK (held < first * 0.65f);
    rig.release (0);
    CHECK (rig.run (12).first < 1.0e-3f);
}

TEST_CASE ("Mr Drummer: a pad can go to its own mixer channel", "[drummer][player]")
{
    Samples files;
    Rig rig;
    dr::addSamples (rig.pad (0), { files.tone ("tone", 0.3f) }, true);
    while (rig.song.mixer.size() < 8)
        rig.song.mixer.push_back ({});
    rig.pad (0).output = 7;
    rig.song.mixer[7].muted = true;
    rig.load();
    rig.hit (0, 100);
    CHECK (rig.run (4).first < 1.0e-4f);
    rig.song.mixer[7].muted = false;
    rig.load();
    rig.hit (0, 100);
    CHECK (rig.run (8).first > 0.02f);
}

TEST_CASE ("Mr Drummer: a missing sample is reported and the rest plays", "[drummer][player]")
{
    Rig rig;
    dr::addSamples (rig.pad (0), { "/nowhere/gone.wav" }, true);
    rig.load();
    CHECK_FALSE (rig.player.problems().empty());
    rig.hit (0, 100);
    CHECK (rig.run (2).first < 1.0e-6f);
}

TEST_CASE ("Mr Drummer: kits can be edited while the audio thread plays them", "[drummer][player][rtsafety][threads]")
{
    Samples files;
    Rig rig;
    dr::addSamples (rig.pad (0), { files.tone ("tone", 0.2f) }, true);
    rig.load();
    std::atomic<bool> stop { false };
    std::thread audio ([&]
    {
        std::vector<float> l (block), r (block);
        const juce::MidiBuffer none;
        while (! stop.load())
        {
            float* outs[] { l.data(), r.data() };
            rig.player.process (outs, 2, block, none);
        }
    });
    for (int i = 0; i < 300; ++i)
    {
        rig.pad (0).pan = static_cast<float> (i % 20) / 10.0f - 1.0f;
        rig.hit (0, 1 + i % 127);
        rig.player.updateDrummerLive (rig.id, rig.kit());
        if (i % 50 == 0)
            rig.load();
    }
    stop.store (true);
    audio.join();
    SUCCEED();
}

#ifdef MS_TEST_SOUNDFONT
TEST_CASE ("Mr Drummer: every pad of every starter kit makes a sound", "[drummer][player][gm]")
{
    Rig rig;
    for (const auto& preset : dr::kitPresets())
    {
        rig.kit() = dr::makeKit (preset.id);
        rig.load();
        const auto& kit = rig.kit();
        CHECK (rig.player.problems().empty());
        for (const auto& pad : kit.pads)
            for (const auto& l : pad.layers)
            {
                INFO (preset.id << " / " << pad.name << " / " << l.sound);
                std::string error;
                const auto sound = rig.player.drummerSound (l, error);
                REQUIRE (sound != nullptr);
                const auto peak = sound->buffer.getMagnitude (0, sound->buffer.getNumSamples());
                CHECK (peak > 0.01f);
                CHECK (peak < 4.0f);
                CHECK (sound->lengthSeconds() < 12.0);
            }
    }
}

TEST_CASE ("Mr Drummer: the starter kit plays a written beat", "[drummer][player][gm]")
{
    Rig rig;
    rig.kit() = dr::makeKit ("studio");
    const auto pattern = rig.song.addPattern ("Beat");
    int steps = 0;
    const auto hits = dr::hitsOf (dr::beats().front(), steps);
    REQUIRE (dr::writeHits (rig.song, pattern, rig.id, hits, steps) > 0);
    rig.song.addPatternClip (rig.song.addTrack ("Drums"), pattern, 0.0);
    rig.load();
    CHECK (rig.player.problems().empty());
    rig.player.play();
    float loudest = 0.0f;
    for (int i = 0; i < 300; ++i)
        loudest = std::max (loudest, rig.run (1).first);
    CHECK (loudest > 0.05f);
    CHECK (loudest < 1.0f);
    std::uint32_t played = 0;
    for (const auto c : rig.player.drummerHits (rig.id).counts)
        played += c;
    CHECK (played > 4);
}
#endif
