#include <ms/model/Guides.h>
#include <ms/model/Synth.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>
#include <string>

using namespace ms::model;

TEST_CASE ("Studio Synth parameters: unique ids, defaults in range, clamping", "[synth]")
{
    std::set<std::string> ids;
    synth::Patch defaults;
    for (const auto& p : synth::params())
    {
        INFO (p.id);
        CHECK (ids.insert (p.id).second);
        CHECK (p.min < p.max);
        const auto v = synth::get (defaults, p);
        CHECK (v >= p.min);
        CHECK (v <= p.max);
        if (p.kind == synth::ParamKind::choice)
            CHECK (static_cast<int> (p.choices.size()) == static_cast<int> (p.max) + 1);
        CHECK (std::string (p.section).size() > 0);
        CHECK (synth::findParam (p.id) == &p);
    }
    CHECK (synth::findParam ("nope") == nullptr);

    synth::Patch patch;
    synth::set (patch, *synth::findParam ("unison"), 3.6f);
    CHECK (patch.unison == 4.0f);
    synth::set (patch, *synth::findParam ("cutoff"), 1.0e6f);
    CHECK (patch.cutoff == 20000.0f);
    synth::set (patch, *synth::findParam ("cutoff"), std::nanf (""));
    CHECK (patch.cutoff == 20000.0f);
    patch.osc1Wave = 9.0f;
    CHECK (patch.wave1() == synth::Wave::noise);
    synth::clamp (patch);
    CHECK (patch.osc1Wave == 4.0f);
}

TEST_CASE ("Studio Synth presets: originals first, all in range, unknown names give keys", "[synth]")
{
    const auto list = synth::presets();
    REQUIRE (list.size() >= 12);
    CHECK (std::string (list[0].id) == "bass");
    CHECK (std::string (list[1].id) == "keys");
    CHECK (std::string (list[2].id) == "lead");
    CHECK (std::string (list[3].id) == "pad");
    std::set<std::string> ids;
    for (const auto& preset : list)
    {
        INFO (preset.id);
        CHECK (ids.insert (preset.id).second);
        auto clamped = preset.patch;
        synth::clamp (clamped);
        CHECK (clamped == preset.patch);
        const std::string base (preset.legacyBase);
        CHECK ((base == "bass" || base == "keys" || base == "lead" || base == "pad"));
        CHECK (std::string (preset.about).size() > 10);
    }
    CHECK (synth::presetPatch ("mystery") == synth::presetPatch ("keys"));
    // The keys preset is the synth's old default: two saws 0.6% apart.
    const auto keys = synth::presetPatch ("keys");
    CHECK (std::abs (std::exp2 (keys.osc1Fine / 1200.0f) - 1.006f) < 1.0e-5f);
    CHECK (std::abs (std::exp2 (keys.osc2Fine / 1200.0f) - 0.994f) < 1.0e-5f);
    CHECK (keys.osc1Level == 0.5f * 0.55f);
}

TEST_CASE ("Synth guide checks tick from the song", "[synth][guides]")
{
    Project p;
    CHECK (guides::evaluate (p, "instrumentKind:synth") == false);
    const auto id = p.addInstrument ("Lead", InstrumentKind::synth);
    CHECK (guides::evaluate (p, "instrumentKind:synth") == true);
    CHECK (guides::evaluate (p, "synthEdited") == false);   // a preset alone is not an edit

    auto* inst = p.findInstrument (id);
    inst->synth = synthPatchOf (*inst);
    CHECK (guides::evaluate (p, "synthEdited") == true);
    CHECK (guides::evaluate (p, "synthUnison") == false);
    CHECK (guides::evaluate (p, "synthLfo") == false);

    inst->synth->unison = 3.0f;
    inst->synth->unisonDetune = 0.0f;
    CHECK (guides::evaluate (p, "synthUnison") == false);   // copies with no detune sound like one voice
    inst->synth->unisonDetune = 15.0f;
    CHECK (guides::evaluate (p, "synthUnison") == true);

    inst->synth->lfoDepth = 0.4f;
    inst->synth->lfoTarget = static_cast<float> (synth::LfoTarget::off);
    CHECK (guides::evaluate (p, "synthLfo") == false);
    inst->synth->lfoTarget = static_cast<float> (synth::LfoTarget::cutoff);
    CHECK (guides::evaluate (p, "synthLfo") == true);

    for (const auto* check : { "synthEdited", "synthUnison", "synthLfo" })
        CHECK (guides::isKnownCheck (check));
    CHECK_FALSE (guides::isKnownCheck ("synthEdited:x"));
}
