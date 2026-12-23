#include <ms/model/Routing.h>
#include <ms/model/SignalChains.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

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

TEST_CASE ("Sends to a return make the return bus once, with its insert and its onward send", "[chains][returns]")
{
    auto set = testSet();
    chains::ReturnSpec plate { "plate", "Vocal plate", { { "spaceReverb", "Vocal plate", "", { { "mix", 1.0f } }, false } }, "", -18.0f };
    chains::ReturnSpec echo { "echo", "Vocal echo", { { "echoDelay", "Vocal echo", "", { { "mix", 1.0f } }, false } }, "plate", -16.0f };
    chains::ReturnSpec throwEcho { "throw", "Vocal throw", { { "echoDelay", "Vocal throw", "", {}, false } }, "plate", -14.0f };
    set.returns = { plate, echo, throwEcho };
    set.chains[0].sends = { { "", -14.0f, false, "plate", false }, { "", -16.0f, false, "echo", false }, { "", -18.0f, false, "throw", true },
                            { "", -18.0f, false, "missing", false } };

    Project p;
    const auto a = audioTrackWithChannel (p, "Lead vox");
    const auto b = audioTrackWithChannel (p, "Lead vox 2");
    const auto report = chains::applyAll (p, set);

    const auto named = [&p] (const std::string& name)
    {
        for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
            if (p.mixer[static_cast<size_t> (c)].name == name)
                return c;
        return -1;
    };
    const auto plateCh = named ("Vocal plate"), echoCh = named ("Vocal echo"), throwCh = named ("Vocal throw");
    REQUIRE (plateCh > 0);
    REQUIRE (echoCh > 0);
    REQUIRE (throwCh > 0);
    CHECK (p.mixer[static_cast<size_t> (plateCh)].effects.size() == 1);
    CHECK (p.mixer[static_cast<size_t> (plateCh)].effects[0].type == "spaceReverb");
    CHECK (p.mixer[static_cast<size_t> (plateCh)].effects[0].params.at ("mix") == Approx (1.0f));

    // The echo returns send on into the plate.
    for (const auto ch : { echoCh, throwCh })
    {
        const auto& sends = p.mixer[static_cast<size_t> (ch)].sends;
        REQUIRE (sends.size() == 1);
        CHECK (sends[0].target == plateCh);
    }
    CHECK (p.mixer[static_cast<size_t> (echoCh)].sends[0].level == Approx (std::pow (10.0f, -16.0f / 20.0f)));

    // Both vocals send to the same three returns; the throw starts at zero. Nothing is made twice.
    for (const auto ch : { a, b })
    {
        const auto& sends = p.mixer[static_cast<size_t> (ch)].sends;
        REQUIRE (sends.size() == 3);
        CHECK (sends[0].target == plateCh);
        CHECK (sends[0].level == Approx (std::pow (10.0f, -14.0f / 20.0f)));
        CHECK (sends[1].target == echoCh);
        CHECK (sends[2].target == throwCh);
        CHECK (sends[2].level == 0.0f);
    }
    int plates = 0;
    for (const auto& m : p.mixer)
        plates += m.name == "Vocal plate" ? 1 : 0;
    CHECK (plates == 1);
    CHECK (report.busesMade.size() == 4);   // Vocals bus and three returns
}

TEST_CASE ("untouched rejects channels with edited EQ, mono or channel controls", "[chains]")
{
    Project p;
    const auto a = audioTrackWithChannel (p, "Lead vox");
    const auto b = audioTrackWithChannel (p, "Bass");
    const auto c = audioTrackWithChannel (p, "Guitar");
    CHECK (chains::untouched (p, a));
    p.mixer[static_cast<size_t> (a)].eq.midGain = -3.0f;
    CHECK_FALSE (chains::untouched (p, a));

    p.mixer[static_cast<size_t> (b)].mono = true;
    CHECK_FALSE (chains::untouched (p, b));

    p.mixer[static_cast<size_t> (c)].invertPolarity = true;
    CHECK_FALSE (chains::untouched (p, c));
}

TEST_CASE ("activeTrimGain ignores silent intros and respects the -3 dBFS peak ceiling", "[chains]")
{
    constexpr double sr = 48000.0;
    // 30 s silent intro followed by 2 s of steady -24 dBFS RMS tone (amplitude ~0.0891, peak -21 dBFS).
    const int intro = static_cast<int> (sr * 30.0);
    const int active = static_cast<int> (sr * 2.0);
    std::vector<float> buf (static_cast<size_t> (intro + active), 0.0f);
    for (int i = 0; i < active; ++i)
        buf[static_cast<size_t> (intro + i)] = 0.089125f * std::sin (2.0f * 3.14159265f * 440.0f * static_cast<float> (i) / static_cast<float> (sr));
    const float* chs[1] { buf.data() };
    const auto gain = chains::activeTrimGain (chs, 1, static_cast<int> (buf.size()), sr, -18.0f);
    // Active RMS is -24 dBFS -> needs +6 dB (~2.0x), NOT the +12 dB clamp an ungated 30s scan gave.
    CHECK (gain == Approx (2.0f).margin (0.05f));

    // High-crest sparse hit: peak 0.22 (-13.15 dBFS), mostly quiet -> capped at -3 dBFS (0.708 / 0.22 = ~3.22x).
    std::vector<float> perc (static_cast<size_t> (sr * 2.0), 0.0f);
    for (int i = 0; i < 4800; ++i)
        perc[static_cast<size_t> (i)] = i == 100 ? 0.22f : 0.01f;
    const float* pchs[1] { perc.data() };
    const auto pGain = chains::activeTrimGain (pchs, 1, static_cast<int> (perc.size()), sr, -18.0f);
    CHECK (pGain * 0.22f <= std::pow (10.0f, -3.0f / 20.0f) + 1.0e-4f);

    // Pure silence stays at unity.
    std::vector<float> silent (4800, 0.0f);
    const float* schs[1] { silent.data() };
    CHECK (chains::activeTrimGain (schs, 1, 4800, sr, -18.0f) == 1.0f);
}

TEST_CASE ("A variant changes a copy of its chain in order, and never half of it", "[chains][variants]")
{
    using K = chains::VariantChange::Kind;
    chains::Chain base;
    base.role = "sub";
    base.inserts = { { "studioEq", "EQ", "", { { "lowCut", 30.0f } }, false }, { "saturator", "Drive", "", {}, true }, { "softClipper", "Clip", "", {}, false } };
    base.sends = { { "", -20.0f, false, "room", false } };

    chains::VariantChange cut;    cut.slot = 1;                         cut.params = { { "lowCut", 45.0f } };
    chains::VariantChange on;     on.slot = 2;                          on.on = true;
    chains::VariantChange duck;   duck.kind = K::insertSlot;            duck.slot = 3; duck.steps = { { "compressor", "Duck", "", {}, false } };
    chains::VariantChange quiet;  quiet.kind = K::silenceSends;
    chains::VariantChange hall;   hall.kind = K::setSend;               hall.returnId = "hall"; hall.levelDb = -18.0f;
    chains::VariantChange first;  first.kind = K::moveSlot;             first.slot = 4; first.to = 1;
    chains::VariantChange bad;    bad.slot = 9;
    chains::VariantChange low;    low.slot = 2;                         low.params = { { "lowCut", 60.0f } };
    base.variants = { { "duck", "Duck", "", { cut, on, duck, quiet, hall, first }, { { "low", "Low", "", { low }, {}, {} } }, {} },
                      { "broken", "Broken", "", { cut, bad }, {}, {} } };

    const auto made = chains::withVariant (base, "duck");
    REQUIRE (made.has_value());
    REQUIRE (made->inserts.size() == 4);
    CHECK (made->inserts[0].effect == "softClipper");
    CHECK (made->inserts[1].params.at ("lowCut") == Approx (45.0f));
    CHECK_FALSE (made->inserts[2].bypassed);
    CHECK (made->inserts[3].effect == "compressor");
    REQUIRE (made->sends.size() == 2);
    CHECK (made->sends[0].isThrow);
    CHECK (made->sends[1].returnId == "hall");
    CHECK_FALSE (made->sends[1].isThrow);
    CHECK (base.inserts.size() == 3);   // the base is untouched

    const auto choice = chains::withVariant (base, "duck", "low");
    REQUIRE (choice.has_value());
    CHECK (choice->inserts[1].params.at ("lowCut") == Approx (60.0f));
    CHECK_FALSE (chains::withVariant (base, "duck", "none").has_value());
    CHECK_FALSE (chains::withVariant (base, "broken").has_value());
    CHECK_FALSE (chains::withVariant (base, "missing").has_value());
}

TEST_CASE ("An effect that needs a key loads switched off and says so", "[chains]")
{
    auto set = testSet();
    set.chains[0].inserts = { { "compressor", "Kick duck", "", {}, false } };
    set.chains[0].inserts[0].keyRole = "kick";
    Project p;
    const auto c = audioTrackWithChannel (p, "Lead vox");
    const auto report = chains::applyAll (p, set);
    REQUIRE (p.mixer[static_cast<size_t> (c)].effects.size() == 1);
    CHECK (p.mixer[static_cast<size_t> (c)].effects[0].bypassed);
    REQUIRE_FALSE (report.notices.empty());
    CHECK (report.notices.front().find ("Kick") != std::string::npos);
}
