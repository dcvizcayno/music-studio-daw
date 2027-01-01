#include <ms/model/Roles.h>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

using namespace ms::model;
using namespace ms::model::roles;

TEST_CASE ("Role ids are unique and round-trip", "[roles]")
{
    std::set<std::string> ids, names;
    for (const auto& r : all())
    {
        REQUIRE (ids.insert (r.id).second);
        REQUIRE (names.insert (r.name).second);
        REQUIRE (fromId (r.id) == r.role);
        REQUIRE (std::string (info (r.role).id) == r.id);
    }
    REQUIRE_FALSE (fromId ("noSuchRole").has_value());
    REQUIRE_FALSE (fromId ("").has_value());
}

TEST_CASE ("Roles are guessed from common channel names", "[roles]")
{
    CHECK (guessFromName ("Lead Vocal") == Role::leadVocal);
    CHECK (guessFromName ("Vox") == Role::leadVocal);
    CHECK (guessFromName ("BGV 2") == Role::backingVocal);
    CHECK (guessFromName ("Double Bass") == Role::bass);        // not a vocal double (audit M9)
    CHECK (guessFromName ("Kick2") == Role::kick);              // digits do not break a word
    CHECK (guessFromName ("Backing vocals") == Role::backingVocal);
    CHECK (guessFromName ("Vox double") == Role::backingVocal);
    CHECK (guessFromName ("Guitar double") == Role::electricGuitar);
    CHECK (guessFromName ("Kick 2") == Role::kick);
    CHECK (guessFromName ("Acoustic Grand Piano") == Role::piano);
    CHECK (guessFromName ("Electric Piano 1") == Role::piano);
    CHECK (guessFromName ("Acoustic gtr") == Role::acousticGuitar);
    CHECK (guessFromName ("Bass drum") == Role::kick);
    CHECK (guessFromName ("Snare") == Role::snare);
    CHECK (guessFromName ("Clap") == Role::clap);
    CHECK (guessFromName ("Open hat") == Role::openHat);
    CHECK (guessFromName ("OHH") == Role::openHat);
    CHECK (guessFromName ("Ride") == Role::ride);
    CHECK (guessFromName ("Room mics") == Role::room);
    CHECK (guessFromName ("Vocal room verb") == Role::leadVocal);
    CHECK (guessFromName ("Synth bass") == Role::synthBass);
    CHECK (guessFromName ("Reese") == Role::synthBass);
    CHECK (guessFromName ("acg strum") == Role::acousticGuitar);
    CHECK (guessFromName ("egtr_strat") == Role::electricGuitar);
    CHECK (guessFromName ("PBass DI") == Role::bass);
    CHECK (guessFromName ("Supersaw") == Role::synthLead);
    CHECK (guessFromName ("Hi-hat") == Role::hiHat);
    CHECK (guessFromName ("Closed hat") == Role::hiHat);
    CHECK (guessFromName ("Tom 1") == Role::toms);
    CHECK (guessFromName ("Overheads") == Role::cymbals);
    CHECK (guessFromName ("Drums") == Role::drumBus);
    CHECK (guessFromName ("808") == Role::sub);
    CHECK (guessFromName ("Bass") == Role::bass);
    CHECK (guessFromName ("Bassoon") == Role::woodwind);   // whole words only
    CHECK (guessFromName ("Lead guitar") == Role::leadGuitar);
    CHECK (guessFromName ("Rhythm gtr L") == Role::electricGuitar);
    CHECK (guessFromName ("Acoustic") == Role::acousticGuitar);
    CHECK (guessFromName ("Piano") == Role::piano);
    CHECK (guessFromName ("Warm pad") == Role::pad);
    CHECK (guessFromName ("Lead") == Role::synthLead);
    CHECK (guessFromName ("Keys") == Role::keys);
    CHECK (guessFromName ("Strings") == Role::strings);
    CHECK (guessFromName ("Riser FX") == Role::fx);
    CHECK (guessFromName ("Audio 3") == Role::none);
    CHECK (guessFromName ("") == Role::none);
    CHECK (guessFromName ("Padding") == Role::none);
}

TEST_CASE ("Roles are guessed from instruments", "[roles]")
{
    Instrument i;
    i.kind = InstrumentKind::kick;
    CHECK (guessFromInstrument (i) == Role::kick);
    i.kind = InstrumentKind::openHat;
    CHECK (guessFromInstrument (i) == Role::openHat);
    i.kind = InstrumentKind::clap;
    CHECK (guessFromInstrument (i) == Role::clap);
    i.kind = InstrumentKind::synth;
    i.preset = "pad";
    CHECK (guessFromInstrument (i) == Role::pad);
    i.preset = "bass";
    CHECK (guessFromInstrument (i) == Role::synthBass);
    i.kind = InstrumentKind::soundfont;
    i.program = 0;
    CHECK (guessFromInstrument (i) == Role::piano);
    i.program = 33;
    CHECK (guessFromInstrument (i) == Role::bass);
    i.program = 89;
    CHECK (guessFromInstrument (i) == Role::pad);
    i.bank = 128;
    CHECK (guessFromInstrument (i) == Role::drumBus);
    i.kind = InstrumentKind::sampler;
    i.name = "Snare sample";
    CHECK (guessFromInstrument (i) == Role::snare);
}

TEST_CASE ("A channel's role: set by hand, then name, then what plays through it", "[roles]")
{
    Project p;
    p.mixer.resize (5);
    p.mixer[1].name = "Lead vox";
    p.mixer[2].name = "Insert 2";
    p.mixer[3].name = "Insert 3";
    p.mixer[4].name = "Insert 4";

    Instrument kick, snare, pad;
    kick.kind = InstrumentKind::kick;
    kick.mixerChannel = 2;
    snare.kind = InstrumentKind::snare;
    snare.mixerChannel = 2;
    pad.kind = InstrumentKind::synth;
    pad.preset = "pad";
    pad.mixerChannel = 3;
    p.instruments = { kick, snare, pad };

    Track t;
    t.name = "Acoustic gtr";
    t.mixerChannel = 4;
    p.tracks.push_back (t);

    CHECK (channelRole (p, 1).role == Role::leadVocal);
    CHECK (channelRole (p, 1).guessed);
    CHECK (channelRole (p, 2).role == Role::drumBus);   // two drum voices share it
    CHECK (channelRole (p, 3).role == Role::pad);
    CHECK (channelRole (p, 4).role == Role::acousticGuitar);
    CHECK (channelRole (p, 0).role == Role::none);      // the master
    CHECK (channelRole (p, 9).role == Role::none);      // out of range

    p.mixer[1].role = "backingVocal";
    CHECK (channelRole (p, 1).role == Role::backingVocal);
    CHECK_FALSE (channelRole (p, 1).guessed);

    p.mixer[1].role = "fromTheFuture";                  // unknown: falls back to the guess
    CHECK (channelRole (p, 1).role == Role::leadVocal);
}

#include <ms/model/Guides.h>

TEST_CASE ("Guide checks tick steps from the song", "[guides]")
{
    using namespace ms::model::guides;
    Project p;
    p.mixer.resize (3);
    p.mixer[1].name = "Kick";

    CHECK (isKnownCheck ("manual"));
    CHECK (isKnownCheck (""));
    CHECK (isKnownCheck ("masterLastEffect:limiter"));
    CHECK (isKnownCheck ("hasRole:kick"));
    CHECK (isKnownCheck ("tempoNot:120"));
    CHECK (isKnownCheck ("instrumentKind:synth"));
    CHECK_FALSE (isKnownCheck ("hasRole:banjo"));
    CHECK_FALSE (isKnownCheck ("tempoNot:fast"));
    CHECK_FALSE (isKnownCheck ("masterHasEffect"));
    CHECK_FALSE (isKnownCheck ("noSuchCheck"));
    CHECK_FALSE (isKnownCheck ("rolesSet:extra"));

    CHECK_FALSE (evaluate (p, "manual").has_value());
    CHECK_FALSE (evaluate (p, "noSuchCheck").has_value());
    CHECK (evaluate (p, "hasRole:kick") == true);
    CHECK (evaluate (p, "hasRole:snare") == false);

    CHECK (evaluate (p, "masterHasEffect:limiter") == false);
    p.addEffect (0, "limiter");
    CHECK (evaluate (p, "masterHasEffect:limiter") == true);
    CHECK (evaluate (p, "masterLastEffect:limiter") == true);
    p.addEffect (0, "eq");
    CHECK (evaluate (p, "masterLastEffect:limiter") == false);   // something comes after it
    p.mixer[0].effects.back().bypassed = true;
    CHECK (evaluate (p, "masterHasEffect:eq") == false);           // bypassed effects do not count

    p.bpm = 120.0;
    CHECK (evaluate (p, "tempoNot:120") == false);
    p.setTempo (92.0);
    CHECK (evaluate (p, "tempoNot:120") == true);

    CHECK (evaluate (p, "songKeySet") == false);
    p.info[SongField::key] = "C major";
    CHECK (evaluate (p, "songKeySet") == true);

    CHECK (evaluate (p, "rolesSet") == false);   // nothing plays yet
    Instrument pad;
    pad.kind = InstrumentKind::synth;
    pad.preset = "pad";
    pad.mixerChannel = 2;
    p.instruments.push_back (pad);
    CHECK (evaluate (p, "rolesSet") == true);
    CHECK (evaluate (p, "instrumentKind:synth") == true);
    CHECK (evaluate (p, "instrumentKind:sampler") == false);
}

TEST_CASE ("Guide progress: checks and hand ticks", "[guides]")
{
    using namespace ms::model::guides;
    Project p;
    Guide g;
    g.id = "mastering";
    g.steps = { { "listen", "Listen", "", "", "manual", "", {} },
                { "limit", "Limit", "", "", "masterLastEffect:limiter", "", {} } };

    CHECK (doneCount (p, g) == 0);
    CHECK (currentStep (p, g) == 0);
    REQUIRE (setTicked (p, "mastering", "listen", true));
    CHECK_FALSE (setTicked (p, "mastering", "listen", true));   // already ticked
    CHECK (isTicked (p, "mastering", "listen"));
    CHECK (currentStep (p, g) == 1);
    p.addEffect (0, "limiter");
    CHECK (doneCount (p, g) == 2);
    CHECK (currentStep (p, g) == 2);
    REQUIRE (setTicked (p, "mastering", "listen", false));
    CHECK (p.guideTicks.empty());   // an empty guide entry is removed
}

#include <ms/model/InstrumentIcons.h>
#include <ms/model/Patterns.h>
#include <ms/model/RoutingLayout.h>
#include <ms/model/SignalChains.h>
#include <ms/model/Stage.h>

TEST_CASE ("The catalog rules find the new roles by name, the original rules never do", "[roles]")
{
    struct Row { const char* name; Role original, catalog; };
    for (const auto& r : std::initializer_list<Row> {
             { "Violin 1", Role::strings, Role::violins },        { "Fiddle", Role::none, Role::violins },
             { "Violas", Role::none, Role::violas },              { "Cello", Role::strings, Role::cellos },
             { "Trumpet 2", Role::brass, Role::trumpets },        { "Trombones", Role::none, Role::trombones },
             { "Alto Sax", Role::brass, Role::saxophones },       { "Saxophone", Role::none, Role::saxophones },
             { "Flute", Role::woodwind, Role::flutes },           { "Clarinet", Role::woodwind, Role::clarinets },
             { "Oboe", Role::woodwind, Role::oboes },             { "Bassoon", Role::woodwind, Role::bassoons },
             { "Nylon guitar", Role::acousticGuitar, Role::classicalNylon },
             { "Dreadnought", Role::none, Role::dreadnoughtSteel },
             { "Grand Auditorium", Role::piano, Role::auditoriumGuitar },
             { "Concert guitar", Role::electricGuitar, Role::concertGuitar },
             { "Classical guitar", Role::electricGuitar, Role::classicalNylon },
             { "Electric guitar concert", Role::electricGuitar, Role::electricGuitar },
             { "Acoustic concert guitar", Role::acousticGuitar, Role::concertGuitar },
             { "Parlor acoustic", Role::acousticGuitar, Role::parlorGuitar },
             { "Muted guitar", Role::electricGuitar, Role::mutedGuitar },
             { "Strat", Role::electricGuitar, Role::electricGuitarS },
             { "Telecaster rhythm", Role::electricGuitar, Role::electricGuitarT },
             { "Strat lead", Role::electricGuitar, Role::leadGuitar },
             { "Grand piano", Role::piano, Role::acousticPiano },  { "Concert Grand", Role::piano, Role::acousticPiano },
             // Kept: a vaguer or different part must not be made exact.
             { "Piano", Role::piano, Role::piano },               { "Electric Grand Piano", Role::piano, Role::piano },
             { "Strings", Role::strings, Role::strings },         { "Violins and cellos", Role::strings, Role::strings },
             { "Muted Trumpet", Role::brass, Role::trumpets },    { "Lead guitar", Role::leadGuitar, Role::leadGuitar },
             { "Guitar", Role::electricGuitar, Role::electricGuitar }, { "Piccolo snare", Role::snare, Role::snare },
             { "Concert toms", Role::toms, Role::toms },          { "Vox", Role::leadVocal, Role::leadVocal },
             { "Ocarina", Role::none, Role::none },               { "Audio 3", Role::none, Role::none } })
    {
        INFO (r.name);
        CHECK (guessFromName (r.name) == r.original);
        CHECK (guessFromName (r.name, RoleRules::catalog) == r.catalog);
    }
}

TEST_CASE ("Percussion names give their own role, singular and plural (ADR-0231)", "[roles]")
{
    struct Row { const char* name; Role original, catalog; };
    for (const auto& r : std::initializer_list<Row> {
             { "Shaker", Role::percussion, Role::shaker },         { "Shakers", Role::percussion, Role::shaker },
             { "Tambourine", Role::percussion, Role::tambourine }, { "Tambourines", Role::percussion, Role::tambourine },
             { "Tamb 2", Role::percussion, Role::tambourine },
             { "Conga", Role::percussion, Role::conga },           { "Congas", Role::percussion, Role::conga },
             { "Bongo", Role::percussion, Role::bongo },           { "Bongos", Role::percussion, Role::bongo },
             { "Clap", Role::clap, Role::clap },                   { "Claps", Role::clap, Role::clap },
             { "Snap", Role::clap, Role::snap },                   { "Snaps", Role::clap, Role::snap },
             { "Finger Snaps L", Role::clap, Role::snap },         { "SHAKERS 01", Role::percussion, Role::shaker },
             // Two kinds on one track, or no kind: the broader role.
             { "Congas and bongos", Role::percussion, Role::percussion }, { "Clap and snap", Role::clap, Role::clap },
             { "Shaker and cowbell", Role::percussion, Role::percussion }, { "Conga and clave", Role::percussion, Role::percussion },
             { "Percussion", Role::percussion, Role::percussion }, { "Cowbell", Role::percussion, Role::percussion },
             { "Congested", Role::none, Role::none } })
    {
        INFO (r.name);
        CHECK (guessFromName (r.name) == r.original);
        CHECK (guessFromName (r.name, RoleRules::catalog) == r.catalog);
    }

    // The app's own drum sounds.
    Instrument hat, tom;
    hat.kind = InstrumentKind::hat;
    hat.preset = "shaker";
    tom.kind = InstrumentKind::tom;
    tom.preset = "conga";
    CHECK (guessFromInstrument (hat, RoleRules::catalog) == Role::shaker);
    CHECK (guessFromInstrument (tom, RoleRules::catalog) == Role::conga);
    CHECK (guessFromInstrument (hat, RoleRules::original) == Role::hiHat);
    CHECK (guessFromInstrument (tom, RoleRules::original) == Role::toms);
}

TEST_CASE ("Several instruments of one family on a channel give the broader role", "[roles]")
{
    const auto roleOf = [] (std::initializer_list<const char*> names, RoleRules rules = RoleRules::catalog)
    {
        Project p;
        p.roleRules = rules;
        p.mixer.resize (2);
        p.mixer[1].name = "Insert 1";
        for (const auto* name : names)
        {
            Instrument i;
            i.kind = InstrumentKind::sampler;
            i.name = name;
            i.mixerChannel = 1;
            p.instruments.push_back (i);
        }
        return channelRole (p, 1).role;
    };
    CHECK (roleOf ({ "Violin", "Violin 2" }) == Role::violins);
    CHECK (roleOf ({ "Violin", "Viola" }) == Role::strings);
    CHECK (roleOf ({ "Violin", "Viola", "Violin 2" }) == Role::strings);
    CHECK (roleOf ({ "Violin", "Strings" }) == Role::strings);
    CHECK (roleOf ({ "Trumpet", "Sax" }) == Role::brass);
    CHECK (roleOf ({ "Flute", "Violin" }) == Role::none);
    CHECK (roleOf ({ "Violin", "Viola", "Flute" }) == Role::none);
    CHECK (roleOf ({ "Violin", "Viola" }, RoleRules::original) == Role::strings);
}

TEST_CASE ("All 53 roles are in every table that lists roles", "[roles]")
{
    CHECK (all().size() == 53);
    int added = 0;
    for (const auto& r : all())
    {
        INFO (r.id);
        added += r.parent != Role::none ? 1 : 0;
        CHECK (info (broadRole (r.role)).parent == Role::none);   // one level only
        CHECK (patterns::familyOf (r.role) != patterns::RoleFamily::none);
        CHECK (patterns::familyOf (r.role) == patterns::familyOf (broadRole (r.role)));
        if (r.role != Role::fx)
            CHECK (icons::forRole (r.role).valid());

        Project p;
        p.mixer.resize (2);
        p.mixer[1].role = r.id;
        CHECK (stage::suggestion (p, 1).has_value());
        CHECK (roleFamilyFor (p, 1) != RoutingRoleFamily::other);
        if (r.role == Role::room)
        {
            CHECK (roleFamilyFor (p, 1) == RoutingRoleFamily::fxReturns);
            p.roleRules = RoleRules::catalog;
            CHECK (roleFamilyFor (p, 1) == RoutingRoleFamily::drums);
        }
    }
    CHECK (added == 24);
    CHECK (std::string (info (*fromId ("drumBus")).name) == "Full drum stem");
}

TEST_CASE ("A new role uses its broader role's chain until it has its own", "[roles]")
{
    chains::ChainSet set;
    set.chains.push_back ({});
    set.chains.back().role = "strings";
    REQUIRE (set.chainForRole (Role::violins) != nullptr);
    CHECK (set.chainForRole (Role::violins)->role == "strings");
    CHECK (set.chainForRole (Role::flutes) == nullptr);
    CHECK (set.chainForRole (Role::none) == nullptr);
    set.chains.push_back ({});
    set.chains.back().role = "violins";
    CHECK (set.chainForRole (Role::violins)->role == "violins");
}

TEST_CASE ("An orchestra and a set of guitars placed by role do not crowd themselves", "[roles]")
{
    for (const auto& band : { std::vector<const char*> { "violins", "violas", "cellos", "flutes", "oboes", "clarinets", "bassoons", "trumpets", "trombones", "saxophones" },
                              std::vector<const char*> { "electricGuitar", "electricGuitarT", "mutedGuitar", "leadGuitar" },
                              std::vector<const char*> { "electricGuitarS", "electricGuitarT", "mutedGuitar" },
                              std::vector<const char*> { "strings", "violins", "violas", "cellos" } })
    {
        Project p;
        p.mixer.resize (1);
        for (const auto* id : band)
        {
            const auto t = p.addTrack (id, TrackKind::audio);
            p.mixer.push_back ({});
            p.mixer.back().role = id;
            p.findTrack (t)->mixerChannel = static_cast<int> (p.mixer.size()) - 1;
        }
        REQUIRE (stage::placeAll (p) == static_cast<int> (band.size()));
        CHECK (stage::crowded (p).empty());
    }
}

TEST_CASE ("The catalog rules: chosen, exact sound, typed name, kind of instrument, track", "[roles]")
{
    Project p;
    p.roleRules = RoleRules::catalog;
    const auto id = p.addInstrument ("Voice Oohs", InstrumentKind::soundfont);
    auto* inst = p.findInstrument (id);
    const auto c = inst->mixerChannel;
    const auto role = [&] { return channelRole (p, c).role; };
    inst->program = 53;
    CHECK (role() == Role::backingVocal);          // never a lead vocal
    p.mixer[static_cast<size_t> (c)].name = "Lead Vox";
    CHECK (role() == Role::backingVocal);          // the exact sound beats a typed name
    inst->program = 56;
    CHECK (role() == Role::trumpets);              // follows the patch while automatic
    p.mixer[static_cast<size_t> (c)].role = "piano";
    inst->program = 40;
    CHECK (role() == Role::piano);                 // a chosen role never moves
    p.mixer[static_cast<size_t> (c)].role.clear();

    inst->soundFont = "mine.sf2";                  // program numbers mean nothing certain now
    CHECK (role() == Role::leadVocal);             // so the typed name counts
    p.mixer[static_cast<size_t> (c)].name = "Voice Oohs";
    CHECK (role() == Role::strings);               // the app's own name does not; the family does

    // A track's name is the last resort.
    inst->kind = InstrumentKind::plugin;
    inst->name = "Some plugin";
    CHECK (role() == Role::none);
    p.findTrack (p.addTrack ("Oboe"))->mixerChannel = c;
    CHECK (role() == Role::oboes);
}

TEST_CASE ("The catalog rules on shared channels, the sampler and other presets", "[roles]")
{
    Project p;
    p.roleRules = RoleRules::catalog;
    const auto add = [&] (InstrumentKind kind, const char* name, const char* preset = "keys")
    {
        const auto id = p.addInstrument (name, kind);
        p.findInstrument (id)->preset = preset;
        return p.findInstrument (id)->mixerChannel;
    };
    const auto kick = add (InstrumentKind::kick, "Kick");
    CHECK (channelRole (p, kick).role == Role::kick);
    p.findInstrument (p.addInstrument ("Snare", InstrumentKind::snare))->mixerChannel = kick;
    CHECK (channelRole (p, kick).role == Role::drumBus);

    CHECK (channelRole (p, add (InstrumentKind::sampler, "Mr Sampler")).role == Role::none);   // the user decides
    CHECK (channelRole (p, add (InstrumentKind::plucked, "Nylon Classical", "nylon")).role == Role::classicalNylon);
    CHECK (channelRole (p, add (InstrumentKind::plucked, "Concert Harp", "harp")).role == Role::pluck);
    CHECK (channelRole (p, add (InstrumentKind::plucked, "Warm Finger Bass", "bass")).role == Role::bass);
    CHECK (channelRole (p, add (InstrumentKind::synth, "Brass", "brass")).role == Role::brass);
    CHECK (channelRole (p, add (InstrumentKind::synth, "Bass", "bass")).role == Role::synthBass);
    CHECK (channelRole (p, add (InstrumentKind::synth, "Reese", "reese")).role == Role::synthBass);
    CHECK (channelRole (p, add (InstrumentKind::synth, "Wobble bass", "wobble")).role == Role::synthBass);
}
