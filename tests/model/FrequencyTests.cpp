#include <ms/model/Frequency.h>
#include <ms/model/Guides.h>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

using namespace ms::model;
using roles::Role;

namespace
{
    Project band (std::initializer_list<const char*> names)
    {
        Project p;
        p.mixer.resize (1);
        p.mixer[0].name = "Master";
        int c = 1;
        for (const auto* n : names)
        {
            MixerChannel m;
            m.name = n;
            p.mixer.push_back (m);
            const auto t = p.addTrack (n, TrackKind::audio);
            p.findTrack (t)->mixerChannel = c++;
        }
        return p;
    }
}

TEST_CASE ("Frequency: every role has advice that makes sense", "[frequency]")
{
    for (const auto& info : roles::all())
    {
        const auto& a = frequency::advice (info.role);
        INFO (info.id);
        CHECK (std::string (a.tip).size() > 20);
        CHECK_FALSE (a.home.empty());
        CHECK (a.lowCutHz < a.home.highHz);
        CHECK (a.home.lowHz >= 20.0);
        CHECK (a.home.highHz <= 20000.0);
        if (! a.character.empty())
            CHECK (a.character.highHz <= 20000.0);
        CHECK (frequency::priority (info.role) > 0);
    }
    CHECK (frequency::priority (Role::leadVocal) > frequency::priority (Role::pad));
    CHECK (frequency::givesWay (Role::pad, Role::leadVocal) == 0);
    CHECK (frequency::givesWay (Role::leadVocal, Role::pad) == 1);
    CHECK (frequency::givesWay (Role::kick, Role::bass) == -1);
}

TEST_CASE ("Frequency: Studio EQ slot, low cuts and the guide check", "[frequency]")
{
    auto p = band ({ "Lead Vox", "Kick", "Pad" });
    CHECK (frequency::studioEqSlot (p, 1) == -1);
    CHECK (frequency::lowCutChannels (p) == std::vector<int> { 1, 3 });   // the kick keeps its lows
    CHECK_FALSE (frequency::lowCutsSet (p));
    CHECK (guides::evaluate (p, "lowCutsSet") == false);

    Effect comp;
    comp.id = p.newId();
    comp.type = "compressor";
    p.mixer[1].effects.push_back (comp);
    REQUIRE (frequency::setLowCut (p, 1, 90.0f));
    CHECK (frequency::studioEqSlot (p, 1) == 0);                // goes before the compressor
    CHECK (p.mixer[1].effects.size() == 2);
    CHECK (frequency::lowCutOf (p, 1) == 90.0f);
    CHECK (frequency::ensureStudioEq (p, 1) == 0);              // never a second one
    CHECK_FALSE (frequency::lowCutsSet (p));

    REQUIRE (frequency::setLowCut (p, 3, 80.0f));               // half of the pad's 150 Hz is enough
    CHECK (frequency::lowCutsSet (p));
    CHECK (guides::evaluate (p, "lowCutsSet") == true);
    CHECK (guides::isKnownCheck ("lowCutsSet"));

    p.mixer[3].effects[0].bypassed = true;                      // a bypassed EQ does not count
    CHECK (frequency::lowCutOf (p, 3) == 20.0f);
    CHECK_FALSE (frequency::lowCutsSet (p));

    CHECK (frequency::ensureStudioEq (p, 0) == -1);             // not on the master
    CHECK_FALSE (frequency::setLowCut (p, 9, 100.0f));
    p.mixer[2].effects.resize (MixerChannel::maxEffects);
    CHECK (frequency::ensureStudioEq (p, 2) == -1);             // full slots
}

TEST_CASE ("Frequency: clash advice and dips", "[frequency]")
{
    auto p = band ({ "Lead Vox", "Pad", "Kick", "Bass", "Gtr L", "Gtr R" });
    p.mixer[5].role = "electricGuitar";
    p.mixer[6].role = "electricGuitar";

    const auto vocalPad = frequency::adviceFor (p, { 1, 2, { 250.0, 500.0 }, 0.6f });
    CHECK (vocalPad.find ("Dip Pad") == 0);
    CHECK (vocalPad.find ("Lead Vox comes through") != std::string::npos);
    CHECK (vocalPad.find ("354 Hz") != std::string::npos);

    const auto lows = frequency::adviceFor (p, { 3, 4, { 40.0, 80.0 }, 0.8f });
    CHECK (lows.find ("lowest octave") != std::string::npos);

    const auto guitars = frequency::adviceFor (p, { 5, 6, { 2000.0, 4000.0 }, 0.5f });
    CHECK (guitars.find ("Dip one of them") != std::string::npos);
    CHECK (guitars.find ("2.8 kHz") != std::string::npos);
    CHECK (frequency::adviceFor (p, { 1, 40, {}, 0.0f }).empty());

    // The free bell nearest the frequency moves there; a second dip takes the next free one.
    CHECK (frequency::applyDip (p, 2, 330.0) == 3);
    const auto slot = frequency::studioEqSlot (p, 2);
    REQUIRE (slot == 0);
    auto& params = p.mixer[2].effects[0].params;
    CHECK (params["f3"] == 330.0f);
    CHECK (params["g3"] == -3.0f);
    CHECK (params["q3"] == 1.4f);
    CHECK (frequency::applyDip (p, 2, 300.0) == 2);             // band 3 is taken, band 2 (150 Hz) is next nearest
    CHECK (frequency::applyDip (p, 0, 300.0) == -1);
}
