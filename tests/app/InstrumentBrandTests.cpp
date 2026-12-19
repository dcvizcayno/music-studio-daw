#include <catch2/catch_test_macros.hpp>
#include "../../src/app/views/InstrumentBrand.h"

TEST_CASE ("Mr instrument labels preserve the family boundaries", "[instrument-brand]")
{
    namespace brand = ms::app::instrumentBrand;
    using Kind = ms::model::InstrumentKind;
    CHECK (juce::String (brand::forRack (Kind::synth)) == "Mr Poly");
    CHECK (juce::String (brand::forRack (Kind::plucked)) == "Mr Pluck");
    CHECK (juce::String (brand::forRack (Kind::sampler)) == "Mr Sampler");
    CHECK (juce::String (brand::forRack (Kind::soundfont)) == "Mr SoundBank");
    CHECK (juce::String (brand::forRack (Kind::plugin)) == "plugin");
    for (auto k : { Kind::kick, Kind::snare, Kind::clap, Kind::hat, Kind::openHat, Kind::tom })
        CHECK (juce::String (brand::forRack (k)) == "Mr Drums");
    CHECK (juce::String (brand::forSound ("gm:128:40", true)) == "Mr SoundBank");
    CHECK (juce::String (brand::forSound ("gm:0:0", false)) == "Mr SoundBank");
    CHECK (juce::String (brand::forSound ("plucked:harp", false)) == "Mr Pluck");
    CHECK (juce::String (brand::forSound ("synth:keys", false)) == "Mr Poly");
    CHECK (juce::String (brand::forSound ("kick:808", true)) == "Mr Drums");
    CHECK (juce::String (brand::forSound ("external", false)).isEmpty());
}
TEST_CASE ("Existing terminology stays in search fields", "[instrument-brand]")
{
    auto aliases = [] (const juce::String& name)
    {
        juce::StringArray fields;
        ms::app::instrumentBrand::addSearchTerms (fields, name);
        return fields.joinIntoString (" ");
    };
    CHECK (aliases ("Mr Poly").containsIgnoreCase ("Studio Synth"));
    CHECK (aliases ("Mr Pluck").containsIgnoreCase ("Plucked Strings"));
    CHECK (aliases ("Mr SoundBank kit").containsIgnoreCase ("General MIDI"));
    CHECK (aliases ("Mr Drums").containsIgnoreCase ("drum"));
    CHECK (aliases ("Mr Sampler").containsIgnoreCase ("Playable Instrument"));
    CHECK (aliases ("plugin").isEmpty());
}
