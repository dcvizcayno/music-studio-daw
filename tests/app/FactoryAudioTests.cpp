#include "Export.h"
#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/dsp/MrAutoPitch.h>
#include <ms/model/Project.h>
#include <ms/model/Routing.h>
#include <ms/model/SignalChains.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

// Renders the factory chains (ADR-0215) offline, with the built-in synth as the source.
using namespace ms;
using Sound = std::vector<float>;   // left and right, one after the other

namespace
{
    constexpr double rate = 48000.0;

    /** A song with one part on a channel of this role. `notes` off = nothing plays. */
    model::Project songWith (const std::string& role, int& channel, bool notes, double length = 0.25)
    {
        model::Project p;
        p.bpm = 120.0;
        const auto synth = p.addInstrument ("Part", model::InstrumentKind::synth);
        p.findInstrument (synth)->preset = "keys";
        const auto pattern = p.addPattern ("Part");
        if (notes)
            p.addNote (pattern, synth, model::Note { model::invalidId, 0.0, length, 57, 0.8f });
        p.addPatternClip (p.addTrack ("Part"), pattern, 0.0);
        channel = p.findInstrument (synth)->mixerChannel;
        p.mixer[static_cast<size_t> (channel)].role = role;
        return p;
    }

    void give (model::Project& p, int channel, const std::string& chain, const std::string& variant = {}, const std::string& choice = {})
    {
        const auto r = model::chains::switchChain (p, app::signalChains::factory(), channel, { chain, variant, choice }, true, {}, {}, app::signalChains::effectFacts());
        INFO (chain << " " << variant << " " << (r.notices.empty() ? std::string() : r.notices.front()));
        REQUIRE_FALSE (r.refused);
    }

    Sound render (const model::Project& p, double beats = 2.0, double tail = 1.0)
    {
        Sound out;
        REQUIRE (app::renderSong (p, 0.0, beats, tail, rate, [&out] (juce::AudioBuffer<float>& b, int n)
        {
            for (int i = 0; i < n; ++i)
            {
                out.push_back (b.getSample (0, i));
                out.push_back (b.getSample (1, i));
            }
            return true;
        }));
        return out;
    }

    float peak (const Sound& s, double fromSecond = 0.0, double toSecond = 1.0e9)
    {
        float top = 0.0f;
        const auto from = static_cast<size_t> (fromSecond * rate) * 2;
        const auto to = std::min (s.size(), static_cast<size_t> (std::min (toSecond, 3600.0) * rate) * 2);
        for (size_t i = from; i < to; ++i)
            top = std::isfinite (s[i]) ? std::max (top, std::abs (s[i])) : 1.0e9f;
        return top;
    }
}

TEST_CASE ("Every factory chain is silent with nothing playing, and settles after a note", "[chains][factory][audio]")
{
    // 0.0001 is -80 dBFS.
    for (const auto& chain : app::signalChains::factory().chains)
    {
        INFO (chain.role);
        int c = 0;
        auto quiet = songWith (chain.role, c, false);
        give (quiet, c, chain.id);
        CHECK (peak (render (quiet, 1.0, 0.5)) < 0.0001f);

        auto note = songWith (chain.role, c, true);
        give (note, c, chain.id);
        const auto sound = render (note, 2.0, 7.0);
        CHECK (peak (sound) < 4.0f);                       // finite, and no runaway gain
        const auto early = peak (sound, 0.0, 1.0), late = peak (sound, 7.0);
        CHECK (late < 0.01f);
        CHECK ((early < 0.0001f || late < early * 0.05f)); // it dies away: nothing feeds back
    }
}

TEST_CASE ("Every variant renders without a runaway or a dead channel", "[chains][factory][audio]")
{
    for (const auto& chain : app::signalChains::factory().chains)
        for (const auto& v : chain.variants)
        {
            const auto choice = v.choices.empty() ? std::string() : v.choices.front().id;
            INFO (chain.role << " " << v.id);
            int c = 0;
            auto p = songWith (chain.role, c, true, 1.0);
            give (p, c, chain.id, v.id, choice);
            const auto top = peak (render (p));
            CHECK (top < 4.0f);
            CHECK (top > 0.0005f);
        }
}

TEST_CASE ("A silent send makes no sound", "[chains][factory][audio]")
{
    int tried = 0;
    for (const auto& chain : app::signalChains::factory().chains)
    {
        int c = 0;
        auto with = songWith (chain.role, c, true);
        give (with, c, chain.id);
        auto without = with;
        auto& sends = without.mixer[static_cast<size_t> (c)].sends;
        const auto before = sends.size();
        std::erase_if (sends, [] (const model::Send& s) { return s.level == 0.0f; });
        if (sends.size() == before)
            continue;
        ++tried;
        INFO (chain.role);
        CHECK (render (with) == render (without));
    }
    CHECK (tried > 0);
}

TEST_CASE ("Every factory return is all effect, so the dry part is never doubled", "[chains][factory][audio]")
{
    int spaces = 0;
    for (const auto& r : app::signalChains::factory().returns)
        for (const auto& s : r.inserts)
            if (s.effect == "spaceReverb" || s.effect == "echoDelay")
            {
                ++spaces;
                INFO (r.id << " " << s.effect);
                REQUIRE (s.params.count ("mix") == 1);
                CHECK (s.params.at ("mix") == 1.0f);
            }
    CHECK (spaces >= 26);   // the 26 approved ones, and those the app already had
}

TEST_CASE ("Vocal PitchTune in slot 10 changes nothing until the user turns it on", "[chains][factory][audio]")
{
    int c = 0;
    auto off = songWith ("leadVocal", c, true, 2.0);
    give (off, c, "factory.leadVocal");
    auto& effects = off.mixer[static_cast<size_t> (c)].effects;
    REQUIRE (effects.size() == 10);
    REQUIRE (effects.back().type == "mrAutoPitch");
    REQUIRE (effects.back().bypassed);
    auto gone = off;
    gone.mixer[static_cast<size_t> (c)].effects.pop_back();
    CHECK (render (off) == render (gone));

    // Saved and opened, it is still off and still follows the song's key.
    model::Project opened;
    REQUIRE (app::projectFromJson (app::projectToJson (off, {}), opened).ok());
    CHECK (opened.mixer[static_cast<size_t> (c)].effects.back().bypassed);
    CHECK (opened.mixer[static_cast<size_t> (c)].effects.back().params.at ("followSongKey") == 1.0f);

    // On, it is heard, and its 768 samples are made up for: another channel does not move.
    auto on = off;
    on.mixer[static_cast<size_t> (c)].effects.back().bypassed = false;
    CHECK_FALSE (render (on) == render (off));
    STATIC_REQUIRE (dsp::mrAutoPitch::reportedLatencySamples == 768);
    const auto start = [] (const Sound& s) { return std::find_if (s.begin(), s.end(), [] (float v) { return std::abs (v) > 0.001f; }) - s.begin(); };
    for (auto* p : { &off, &on })
    {
        const auto kick = p->addInstrument ("Kick", model::InstrumentKind::kick);
        const auto beat = p->addPattern ("Beat");
        p->addNote (beat, kick, model::Note { model::invalidId, 1.0, 0.25, 36, 1.0f });
        p->addPatternClip (p->addTrack ("Beat"), beat, 0.0);
        p->mixer[static_cast<size_t> (c)].muted = true;
    }
    CHECK (std::abs (start (render (on)) - start (render (off))) <= 2);
}
