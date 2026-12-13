#include <ms/model/Routing.h>
#include <ms/model/SignalChains.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms::model;
using Catch::Approx;

namespace
{
    chains::ChainSet testSet()
    {
        chains::ChainSet set;
        set.buses = { { "vocals", "Vocals bus", { { "compressor", "Glue", "", {}, false } } },
                      { "drums", "Drums bus", {} },
                      { "instrumentsAudio", "Instruments (audio) bus", {} },
                      { "instrumentsMidi", "Instruments (MIDI) bus", {} } };
        chains::Chain vocal;
        vocal.role = "leadVocal";
        vocal.bus = "vocals";
        vocal.mono = true;
        vocal.inserts = { { "studioEq", "Clean-up EQ", "", { { "lowCut", 90.0f } }, false },
                          { "compressor", "Leveller", "Fancy Comp", {}, false } };
        vocal.sends = { { "Reverb bus", -18.0f, false } };
        chains::Chain hat;
        hat.role = "hiHat";
        hat.bus = "drums";
        hat.pan = 0.3f;
        hat.inserts = { { "studioEq", "", "", {}, false } };
        chains::Chain keys;
        keys.role = "keys";
        keys.bus = chains::instrumentsBus;
        keys.inserts = { { "compressor", "", "", {}, true } };
        set.chains = { vocal, hat, keys };
        return set;
    }

    int audioTrackWithChannel (Project& p, const std::string& name)
    {
        const auto t = p.addTrack (name);
        return routing::giveTrackChannel (p, t);
    }
}

TEST_CASE ("Signal chains load inserts, pan, mono and a default bus on new channels", "[chains]")
{
    Project p;
    const auto vox = audioTrackWithChannel (p, "Lead vox");
    const auto hat = audioTrackWithChannel (p, "Hi-hat");
    REQUIRE (vox > 0);
    REQUIRE (hat > 0);
    const auto report = chains::applyAll (p, testSet());

    const auto& v = p.mixer[static_cast<size_t> (vox)];
    REQUIRE (v.effects.size() == 2);
    CHECK (v.effects[0].type == "studioEq");
    CHECK (v.effects[0].params.at ("lowCut") == Approx (90.0f));
    CHECK (v.effects[1].type == "compressor");   // Fancy Comp is not installed: built-in instead
    CHECK (v.mono);
    CHECK (v.sends.empty());                     // no Reverb bus yet
    REQUIRE (v.output > 0);
    CHECK (p.mixer[static_cast<size_t> (v.output)].name == "Vocals bus");
    CHECK (p.mixer[static_cast<size_t> (v.output)].effects.size() == 1);   // the bus's own inserts

    const auto& h = p.mixer[static_cast<size_t> (hat)];
    CHECK (h.pan == Approx (0.3f));
    CHECK (p.mixer[static_cast<size_t> (h.output)].name == "Drums bus");

    CHECK (report.chained.size() == 2);
    CHECK (report.routed.size() == 2);
    CHECK (report.busesMade.size() == 2);
    CHECK (report.notices.size() == 2);          // the plugin fallback and the missing Reverb bus
}

TEST_CASE ("Signal chains never touch a channel the user already set up", "[chains]")
{
    Project p;
    const auto vox = audioTrackWithChannel (p, "Lead vox");
    (void) p.addEffect (vox, "reverb");
    const auto hat = audioTrackWithChannel (p, "Hi-hat");
    p.mixer[static_cast<size_t> (hat)].pan = -0.5f;
    const auto report = chains::applyAll (p, testSet());
    CHECK (p.mixer[static_cast<size_t> (vox)].effects.size() == 1);   // has an effect: left alone
    CHECK (p.mixer[static_cast<size_t> (vox)].output == 0);
    CHECK (p.mixer[static_cast<size_t> (hat)].pan == Approx (-0.5f)); // a pan set by hand stays
    CHECK (report.chained == std::vector<int> { hat });

    // Running again changes nothing: the hat now has effects and a bus.
    const auto again = chains::applyAll (p, testSet());
    CHECK_FALSE (again.changedSomething());
    // The bus channels themselves are never chained (nothing plays straight through them).
    CHECK_FALSE (chains::untouched (p, p.mixer[static_cast<size_t> (hat)].output));
}

TEST_CASE ("Signal chains pick the audio or MIDI instruments bus, reuse buses, honour a send bus", "[chains]")
{
    Project p;
    const auto reverb = routing::addEffectsBus (p, "reverb", "Reverb");
    const auto keysAudio = audioTrackWithChannel (p, "Keys");
    const auto inst = p.addInstrument ("Keys 2", InstrumentKind::synth);
    auto* keysInst = p.findInstrument (inst);
    REQUIRE (keysInst != nullptr);
    const auto keysMidi = keysInst->mixerChannel;
    REQUIRE (keysMidi > 0);
    REQUIRE (keysMidi != keysAudio);
    CHECK (chains::sourceOf (p, keysAudio) == chains::Source::audio);
    CHECK (chains::sourceOf (p, keysMidi) == chains::Source::midi);

    auto set = testSet();
    set.chains[0].role = "keys";   // unused vocal chain now duplicates keys: chainFor takes the first
    set.chains.erase (set.chains.begin());
    set.chains[1].sends = { { "Reverb bus", -12.0f, false } };
    const auto report = chains::applyAll (p, set);
    const auto& a = p.mixer[static_cast<size_t> (keysAudio)];
    const auto& m = p.mixer[static_cast<size_t> (keysMidi)];
    CHECK (p.mixer[static_cast<size_t> (a.output)].name == "Instruments (audio) bus");
    CHECK (p.mixer[static_cast<size_t> (m.output)].name == "Instruments (MIDI) bus");
    REQUIRE (a.sends.size() == 1);
    CHECK (a.sends[0].target == reverb);
    CHECK (a.sends[0].level == Approx (0.251f).margin (0.001f));
    CHECK (a.effects[0].bypassed);   // an optional step loads switched off
    CHECK (report.busesMade.size() == 2);

    // A second keys channel reuses the bus that is there. (Adding a channel can move the mixer's
    // storage, so keep the bus index, not a reference.)
    const auto audioBus = a.output;
    const auto more = audioTrackWithChannel (p, "Keys 3");
    (void) chains::apply (p, set, { more });
    CHECK (p.mixer[static_cast<size_t> (more)].output == audioBus);
}

TEST_CASE ("Signal chains use an installed preferred plugin and can skip parts", "[chains]")
{
    Project p;
    const auto vox = audioTrackWithChannel (p, "Vocal");
    const auto report = chains::applyAll (p, testSet(), {}, [] (const std::string& name)
    {
        return name == "Fancy Comp" ? std::string ("/plugins/FancyComp.vst3") : std::string();
    });
    const auto& v = p.mixer[static_cast<size_t> (vox)];
    REQUIRE (v.effects.size() == 2);
    CHECK (v.effects[1].isPlugin());
    CHECK (v.effects[1].pluginPath == "/plugins/FancyComp.vst3");
    CHECK (report.notices.size() == 1);   // only the missing Reverb bus

    Project q;
    const auto hat = audioTrackWithChannel (q, "Hi-hat");
    chains::Options busesOnly;
    busesOnly.loadChains = false;
    (void) chains::applyAll (q, testSet(), busesOnly);
    CHECK (q.mixer[static_cast<size_t> (hat)].effects.empty());
    CHECK (q.mixer[static_cast<size_t> (hat)].output > 0);

    CHECK (chains::trimGain (-30.0f, -18.0f) == Approx (3.981f).margin (0.01f));
    CHECK (chains::trimGain (-200.0f, -18.0f) == 1.0f);
    CHECK (chains::trimGain (-60.0f, -18.0f) == Approx (15.85f).margin (0.05f));   // capped at +24 dB
}

TEST_CASE ("A channel's built-in effects become chain steps; plugins are counted and left out", "[chains]")
{
    Project p;
    p.mixer.resize (2);
    const auto eq = p.addEffect (1, "studioEq");
    REQUIRE (eq != invalidId);
    p.mixer[1].effects.back().params["lowCut"] = 90.0f;
    p.mixer[1].effects.back().bypassed = true;
    (void) p.addEffect (1, "plugin", "/plugins/Some.vst3");
    (void) p.addEffect (1, "compressor");
    int plugins = -1;
    const auto steps = chains::stepsFrom (p, 1, &plugins);
    CHECK (plugins == 1);
    REQUIRE (steps.size() == 2);
    CHECK (steps[0].effect == "studioEq");
    CHECK (steps[0].bypassed);
    CHECK (steps[0].params.at ("lowCut") == 90.0f);
    CHECK (steps[1].effect == "compressor");
    CHECK (chains::stepsFrom (p, 9).empty());
}
