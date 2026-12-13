#include <ms/engine/ProjectPlayer.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/GeneralMidi.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace ms;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    bool haveSoundFont()
    {
       #ifdef MS_TEST_SOUNDFONT
        engine::setDefaultSoundFont (MS_TEST_SOUNDFONT);
        return true;
       #else
        return false;
       #endif
    }

    /** One instrument playing a C major chord for a beat, then a single note, on one track. */
    model::Project songWith (int bank, int program, const std::string& soundFont = {})
    {
        model::Project p;
        p.bpm = 120.0;
        const auto inst = p.addInstrument ("GM", model::InstrumentKind::soundfont);
        auto* i = p.findInstrument (inst);
        i->bank = bank;
        i->program = program;
        i->soundFont = soundFont;
        const auto pattern = p.addPattern ("A");
        auto& notes = p.findPattern (pattern)->notes[inst];
        for (const int key : { 60, 64, 67, bank == model::gm::drumBank ? 38 : 72 })
            notes.push_back ({ p.newId(), 0.0, 1.0, bank == model::gm::drumBank && key == 60 ? 36 : key, 0.9f });
        const auto track = p.addTrack ("T");
        model::Clip c;
        c.id = p.newId();
        c.patternId = pattern;
        c.lengthBeats = 4.0;
        p.findTrack (track)->clips.push_back (c);
        p.loopEnabled = false;
        return p;
    }

    std::vector<float> play (const model::Project& song, double seconds, std::vector<std::string>* problems = nullptr)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        if (problems != nullptr)
            *problems = player.problems();
        player.play();
        std::vector<float> l (static_cast<size_t> (seconds * sr) / block * block), r (l.size());
        const juce::MidiBuffer none;
        for (size_t at = 0; at < l.size(); at += block)
        {
            float* outs[] { l.data() + at, r.data() + at };
            player.process (outs, 2, block, none);
        }
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = 0.5f * (l[i] + r[i]);
        return l;
    }

    float peak (const std::vector<float>& v)
    {
        float p = 0.0f;
        for (const auto s : v)
            p = std::max (p, std::fabs (s));
        return p;
    }

    bool finite (const std::vector<float>& v)
    {
        return std::all_of (v.begin(), v.end(), [] (float s) { return std::isfinite (s); });
    }
}

TEST_CASE ("General MIDI instruments play from the SoundFont", "[gm][soundfont]")
{
    if (! haveSoundFont())
        SKIP ("built without the General MIDI SoundFont");

    const auto piano = play (songWith (0, 0), 1.0);
    CHECK (finite (piano));
    CHECK (peak (piano) > 0.02f);
    CHECK (peak (piano) < 4.0f);

    // A different program is a different sound.
    const auto strings = play (songWith (0, 48), 1.0);
    CHECK (peak (strings) > 0.005f);
    double diff = 0.0;
    for (size_t i = 0; i < piano.size(); ++i)
        diff += std::fabs (piano[i] - strings[i]);
    CHECK (diff / static_cast<double> (piano.size()) > 1.0e-3);

    // Drum kits play the percussion map.
    const auto kit = play (songWith (model::gm::drumBank, 0), 1.0);
    CHECK (finite (kit));
    CHECK (peak (kit) > 0.02f);

    // A kit the bank does not have falls back to the standard kit instead of silence.
    CHECK (peak (play (songWith (model::gm::drumBank, 77), 1.0)) > 0.02f);
}

TEST_CASE ("The SoundFont's presets can be listed", "[gm][soundfont]")
{
    if (! haveSoundFont())
        SKIP ("built without the General MIDI SoundFont");

    const auto presets = engine::soundFontPresets();
    CHECK (presets.size() >= 128);
    const auto has = [&] (int bank, int program)
    {
        return std::any_of (presets.begin(), presets.end(), [&] (const auto& p) { return p.bank == bank && p.program == program; });
    };
    CHECK (has (0, 0));
    CHECK (has (0, 127));
    CHECK (has (model::gm::drumBank, 0));
    std::string error;
    CHECK (engine::soundFontAvailable ({}, error));
}

TEST_CASE ("A missing SoundFont is reported, not fatal", "[gm][soundfont]")
{
    std::vector<std::string> problems;
    const auto out = play (songWith (0, 0, "/no/such/file.sf2"), 0.25, &problems);
    CHECK (peak (out) == 0.0f);
    REQUIRE (problems.size() == 1);
    CHECK (problems.front().find ("missing") != std::string::npos);

    std::string error;
    CHECK_FALSE (engine::soundFontAvailable ("/no/such/file.sf2", error));
    CHECK_FALSE (error.empty());

    // Not a SoundFont at all.
    const auto junk = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-not-a-soundfont-" + juce::Uuid().toString() + ".sf2");
    REQUIRE (junk.replaceWithText ("hello"));
    CHECK_FALSE (engine::soundFontAvailable (junk.getFullPathName().toStdString(), error));
    CHECK (error.find ("not a SoundFont") != std::string::npos);
    junk.deleteFile();
}

TEST_CASE ("A program lane changes the sound when the instrument follows it", "[gm][soundfont][program]")
{
    if (! haveSoundFont())
        SKIP ("built without the General MIDI SoundFont");

    auto withLane = [] (bool follow)
    {
        auto song = songWith (0, 0);   // piano
        const auto inst = song.instruments.back().id;
        song.findInstrument (inst)->followProgramChanges = follow;
        song.patterns.back().controls[inst][model::programLane] = { { 0.0, 48.0f / 127.0f } };   // strings from the start
        return song;
    };
    auto distance = [] (const std::vector<float>& a, const std::vector<float>& b)
    {
        double d = 0.0;
        for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
            d += std::fabs (a[i] - b[i]);
        return d / static_cast<double> (a.size());
    };

    const auto piano = play (songWith (0, 0), 1.0);
    const auto strings = play (songWith (0, 48), 1.0);
    const auto following = play (withLane (true), 1.0);
    const auto fixed = play (withLane (false), 1.0);
    CHECK (distance (following, strings) < 1.0e-4);   // the lane switched it to strings
    CHECK (distance (fixed, piano) < 1.0e-4);         // not following: it stays a piano
    CHECK (distance (following, piano) > 1.0e-3);
}

#ifdef MS_TEST_SOUNDFONT
TEST_CASE ("A SoundFont that was missing loads once the file is back, without a restart", "[gm][soundfont]")
{
    // Audit M7: a failed load was remembered for the life of the app, so restoring the .sf2 or
    // plugging the drive back in did not help until Music Studio was restarted.
    REQUIRE (haveSoundFont());
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-sf-back-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto copy = folder.getChildFile ("Restored.sf2");
    const auto path = copy.getFullPathName().toStdString();

    std::string error;
    CHECK_FALSE (engine::soundFontAvailable (path, error));
    CHECK_FALSE (engine::soundFontAvailable (path, error));   // still missing: the remembered answer

    REQUIRE (juce::File (MS_TEST_SOUNDFONT).copyFileTo (copy));
    error.clear();
    CHECK (engine::soundFontAvailable (path, error));
    CHECK (error.empty());
    folder.deleteRecursively();
}
#endif
