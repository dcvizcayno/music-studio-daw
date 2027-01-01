#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/StudioEqPresets.h>
#include <ms/model/Project.h>
#include <ms/model/Roles.h>
#include <ms/model/Routing.h>
#include <ms/model/SignalChains.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

// Checks the packaged factory chains against the approved workbook, whose rows are copied as they
// were written into factory-values-approved.tsv (ADR-0215).
using namespace ms;
using model::chains::Step;

namespace
{
    juce::StringArray approvedRows (const juce::String& kind)
    {
        juce::StringArray lines, out;
        lines.addLines (juce::File (MS_SOURCE_DIR).getChildFile ("tests/fixtures/factory-routing/factory-values-approved.tsv").loadFileAsString());
        for (const auto& line : lines)
            if (line.startsWith (kind + "\t"))
                out.add (line);
        return out;
    }

    juce::StringArray cells (const juce::String& line) { return juce::StringArray::fromTokens (line, "\t", ""); }

    const std::vector<Step>* insertsOf (const model::chains::ChainSet& set, const juce::String& scope, const juce::String& owner)
    {
        const auto name = owner.toStdString();
        if (scope == "Role")
        {
            for (const auto& c : set.chains)
                if (const auto role = model::roles::fromId (c.role); role && name == model::roles::info (*role).name)
                    return &c.inserts;
        }
        else if (scope == "Bus")
        {
            for (const auto& b : set.buses)
                if (b.name == name)
                    return &b.inserts;
        }
        else
            for (const auto& r : set.returns)
                if (r.fromFile && r.name == name)
                    return &r.inserts;
        return nullptr;
    }

    bool near (double a, double b) { return std::abs (a - b) <= 0.0006 * std::max (1.0, std::abs (b)); }

    /** The numbers a settings text states, with kHz as Hz and phrases that set nothing taken out. */
    std::vector<double> numbersIn (juce::String text)
    {
        for (const auto* phrase : { "12 dB/oct", "Aim for under 2 dB peak reduction", "on the \xc2\xb1" "10 scale", "on the 1\xe2\x80\x93" "7 dial", ":1", "1/", "0 dB, dynamic range 0 dB" })
            text = text.replace (juce::String::fromUTF8 (phrase), " ");
        text = text.replace (juce::String::fromUTF8 ("\xe2\x88\x92"), "-").replace (juce::String::fromUTF8 ("\xe2\x80\x93"), " ").replace ("Cut 0", "-0");
        std::vector<double> out;
        const auto s = text.toStdString();
        for (size_t i = 0; i < s.size();)
        {
            const auto digit = [&s] (size_t at) { return at < s.size() && s[at] >= '0' && s[at] <= '9'; };
            if (! digit (i) && ! ((s[i] == '-' || s[i] == '+') && digit (i + 1)))
            {
                ++i;
                continue;
            }
            size_t used = 0;
            auto value = std::stod (s.substr (i), &used);
            i += used;
            if (s.compare (i, 4, " kHz") == 0)
                value *= 1000.0;
            out.push_back (value);
        }
        return out;
    }

    /** True when the control shows this number: as it is, as a percentage, or in the name of its step. */
    bool shows (const dsp::ParamSpec& spec, float value, double number)
    {
        if (dsp::choiceCount (spec) > 0)
        {
            const auto name = dsp::choiceName (spec, value);
            return ! name.empty() && name[0] >= '0' && name[0] <= '9' && near (std::stod (name), number);
        }
        return near (value, number) || (std::string (spec.unit) == "%" && spec.max <= 2.0f && near (value * 100.0, number));
    }
}

TEST_CASE ("The factory chains read with no problems and have every approved record", "[chains][factory]")
{
    model::chains::ChainSet set;
    const auto problems = app::signalChains::parse (app::signalChains::factoryText(), set);
    INFO (problems.joinIntoString ("\n"));
    REQUIRE (problems.isEmpty());
    CHECK (set.revision == 2);
    CHECK (set.chains.size() == 53);
    CHECK (set.buses.size() == 17);   // and the master, which every song already has

    size_t inserts = 0, on = 0, sends = 0, returns = 0, most = 0;
    const auto count = [&] (const std::vector<Step>& steps)
    {
        inserts += steps.size();
        most = std::max (most, steps.size());
        for (const auto& s : steps)
            on += s.bypassed ? 0 : 1;
    };
    for (const auto& c : set.chains)
    {
        count (c.inserts);
        sends += c.sends.size();
        CHECK (c.id == "factory." + c.role);
        CHECK (set.bus (c.bus) != nullptr);
    }
    for (const auto& b : set.buses)
        count (b.inserts);
    std::set<std::string> names;
    for (const auto& r : set.returns)
        if (r.fromFile)
        {
            ++returns;
            CHECK (names.insert (r.name).second);
            CHECK (r.parent == "mix");
            if (r.inserts.size() == 1)
                CHECK (r.inserts[0].params.at ("mix") == 1.0f);   // a return never adds a second dry path
            else
                count (r.inserts);
        }
    CHECK (returns == 37);
    CHECK (sends == 59);
    CHECK (inserts == 269);
    CHECK (on == 165);      // 142 in the workbook less Vocal PitchTune (O1); 24 more with ADR-0231
    CHECK (most == 10);
    CHECK (most <= static_cast<size_t> (model::MixerChannel::maxEffects));

    // Every group ends at Mix, the only one that feeds the master.
    for (const auto& b : set.buses)
        CHECK ((b.parent.empty()) == (b.id == "mix"));
}

TEST_CASE ("Every factory setting is a value its control can hold", "[chains][factory]")
{
    const auto& set = app::signalChains::factory();
    const auto check = [] (const std::string& owner, const std::vector<Step>& steps)
    {
        for (const auto& step : steps)
        {
            const auto type = dsp::effectTypeFromString (step.effect);
            REQUIRE (type.has_value());
            for (const auto& [id, value] : step.params)
            {
                INFO (owner << " " << step.label << " " << id << " " << value);
                const auto index = dsp::paramIndex (*type, id);
                REQUIRE (index >= 0);
                const auto& spec = dsp::paramSpecs (*type)[static_cast<size_t> (index)];
                CHECK (value >= spec.min);
                CHECK (value <= spec.max);
                if (spec.toggle || dsp::choiceCount (spec) > 0)
                    CHECK (value == std::round (value));
            }
        }
    };
    for (const auto& c : set.chains)  check (c.role, c.inserts);
    for (const auto& b : set.buses)   check (b.name, b.inserts);
    for (const auto& r : set.returns) check (r.name, r.inserts);
}

TEST_CASE ("Every factory insert matches its approved row, value for value", "[chains][factory]")
{
    const auto& set = app::signalChains::factory();
    const auto rows = approvedRows ("insert");
    REQUIRE (rows.size() == 269 + 33);   // and the 33 reverb and delay returns
    int exact = 0, read = 0;
    for (const auto& row : rows)
    {
        const auto c = cells (row);
        INFO (row);
        REQUIRE (c.size() == 9);
        const auto* steps = insertsOf (set, c[2], c[3]);
        REQUIRE (steps != nullptr);
        const auto slot = static_cast<size_t> (c[4].getIntValue());
        REQUIRE (slot >= 1);
        REQUIRE (slot <= steps->size());
        const auto& step = (*steps)[slot - 1];
        const auto type = dsp::effectTypeFromString (step.effect);
        REQUIRE (type.has_value());
        CHECK (juce::String (dsp::displayName (*type)).equalsIgnoreCase (c[5]));
        const bool pitchTune = step.effect == "mrAutoPitch";
        CHECK (step.bypassed == (pitchTune || c[6] == "Off"));

        const auto& specs = dsp::paramSpecs (*type);
        if (c[7] == "exact")
        {
            ++exact;
            for (const auto& pair : juce::StringArray::fromTokens (c[8].replace (juce::String::fromUTF8 ("\xe2\x80\xa2"), "|"), "|", ""))
            {
                const auto id = pair.trim().upToFirstOccurrenceOf (" ", false, false).toStdString();
                if (id.empty())
                    continue;
                INFO (id);
                REQUIRE (step.params.count (id) == 1);
                CHECK (near (step.params.at (id), pair.trim().fromFirstOccurrenceOf (" ", false, false).getDoubleValue()));
            }
        }
        else
        {
            // Each stated number must be on a control of its own, and each set control must be
            // stated, unless it is a switch, a named step or a setting left at zero or at full.
            ++read;
            auto left = step.params;
            for (const auto number : numbersIn (c[8]))
            {
                INFO ("states " << number);
                bool found = false;
                for (auto it = left.begin(); it != left.end() && ! found;)
                    if (shows (specs[static_cast<size_t> (dsp::paramIndex (*type, it->first))], it->second, number))
                    {
                        found = true;
                        left.erase (it);
                        break;
                    }
                    else
                        ++it;
                CHECK ((found || near (number, 0.0)));
            }
            for (const auto& [id, value] : left)
            {
                const auto& spec = specs[static_cast<size_t> (dsp::paramIndex (*type, id))];
                INFO ("not stated: " << id << " " << value);
                CHECK ((spec.toggle || dsp::choiceCount (spec) > 0 || value == 0.0f || value == spec.min || value == spec.max));
            }
        }
    }
    CHECK (exact == 69 + 13 + 39);
    CHECK (read == 175 + 13 - 7);
}

TEST_CASE ("Factory roles, groups, returns and sends match their approved rows", "[chains][factory]")
{
    const auto& set = app::signalChains::factory();
    std::map<juce::String, std::string> returnId { { "None", {} } };
    for (const auto& row : approvedRows ("return"))
        returnId[cells (row)[6]] = cells (row)[2].toStdString();
    CHECK (returnId.size() == 38);

    for (const auto& row : approvedRows ("role"))
    {
        const auto c = cells (row);
        INFO (row);
        const auto* chain = set.chainFor (c[2].toStdString());
        REQUIRE (chain != nullptr);
        CHECK (juce::String (chain->name.c_str(), chain->name.size()).isNotEmpty());
        CHECK (juce::String::fromUTF8 (chain->name.c_str()) == c[3]);
        CHECK (set.bus (chain->bus)->name == c[4].toStdString());
        const auto pan = c[5] == "Center" ? 0.0 : c[5].getDoubleValue() / 100.0 * (c[5].endsWith ("L") ? -1.0 : 1.0);
        CHECK (near (chain->pan, pan));
        CHECK (chain->mono == (c[6] == "Yes"));
        CHECK (near (chain->trimTargetDb, c[7].getDoubleValue()));
    }
    for (const auto& row : approvedRows ("bus"))
    {
        const auto c = cells (row);
        INFO (row);
        const auto* bus = set.bus (c[2].toStdString());
        REQUIRE (bus != nullptr);
        CHECK (bus->name == c[3].toStdString());
        CHECK ((bus->parent.empty() ? std::string ("Master") : set.bus (bus->parent)->name) == c[4].toStdString());
    }
    for (const auto& row : approvedRows ("return"))
    {
        const auto c = cells (row);
        INFO (row);
        const auto* ret = set.returnSpec (c[2].toStdString());
        REQUIRE (ret != nullptr);
        CHECK (ret->name == c[3].toStdString());
        CHECK (ret->feedsInto == returnId[c[5].upToFirstOccurrenceOf (" ", false, false)]);
        if (! ret->feedsInto.empty())
            CHECK (near (ret->feedsIntoDb, c[5].fromFirstOccurrenceOf ("at ", false, false).getDoubleValue()));
    }
    std::map<std::string, size_t> next;
    for (const auto& row : approvedRows ("send"))
    {
        const auto c = cells (row);
        INFO (row);
        const auto role = c[2].toStdString();
        const auto& sends = set.chainFor (role)->sends;
        const auto i = next[role]++;
        REQUIRE (i < sends.size());
        CHECK (sends[i].returnId == returnId[c[3]]);
        CHECK (sends[i].isThrow == (c[4] == "Silent"));
        CHECK_FALSE (sends[i].preFader);
        if (! sends[i].isThrow)
            CHECK (near (sends[i].levelDb, c[5].getDoubleValue()));
    }
}

TEST_CASE ("Vocal PitchTune loads off, follows the song key and keeps Natural Lead", "[chains][factory]")
{
    const auto& slot = app::signalChains::factory().chainFor ("leadVocal")->inserts.at (9);
    CHECK (slot.effect == "mrAutoPitch");
    CHECK (slot.bypassed);
    CHECK (slot.params.at ("followSongKey") == 1.0f);
    CHECK (near (slot.params.at ("retuneMs"), 65.0));
    CHECK (near (slot.params.at ("strength"), 0.7));
    CHECK (near (slot.params.at ("vibratoKeep"), 0.85));
}

TEST_CASE ("The factory chains save and read back the same, and are not in use yet", "[chains][factory]")
{
    const auto saved = app::signalChains::toJson (app::signalChains::factory());
    model::chains::ChainSet back;
    CHECK (app::signalChains::parse (saved, back).isEmpty());
    CHECK (app::signalChains::toJson (back) == saved);
    CHECK (saved.contains ("Inserts row 13"));

    juce::StringArray problems;
    const auto nowhere = juce::File::createTempFile ("no-chains");
    CHECK (app::signalChains::toJson (app::signalChains::load (nowhere, problems)) == app::signalChains::toJson (app::signalChains::builtIn()));
    CHECK (app::signalChains::loadLayered (nowhere, problems).set.chains.size() == 53);
}

TEST_CASE ("A personal lead vocal goes over the factory chains and feeds the Vocals group", "[chains][factory]")
{
    auto personal = app::signalChains::builtIn();
    for (auto& c : personal.chains)
        if (c.role == "leadVocal")
            c.inserts.resize (2);
    const auto over = app::signalChains::layer (app::signalChains::factory(), personal);
    CHECK (over.personalRoles == std::vector<std::string> { "leadVocal" });
    CHECK (over.set.chainFor ("leadVocal")->inserts.size() == 2);
    CHECK (over.set.chainFor ("leadVocal")->bus == "vocals");
    CHECK (over.set.bus ("vocals")->name == "Vocals");   // the old bus of that id was never edited
    CHECK (over.set.bus ("vocals")->parent == "mix");
    CHECK (over.set.chains.size() == 53);
    CHECK (over.set.buses.size() == 17);
}

TEST_CASE ("Every factory role reaches the master through its groups, and a second run adds nothing", "[chains][factory]")
{
    const auto& set = app::signalChains::factory();
    model::Project all;
    std::vector<int> channels;
    for (const auto& chain : set.chains)
    {
        const auto track = all.addTrack ("Part " + chain.role);
        const auto channel = model::routing::giveTrackChannel (all, track);
        REQUIRE (channel > 0);
        all.mixer[static_cast<size_t> (channel)].role = chain.role;
        channels.push_back (channel);
    }
    const auto check = [&set] (const model::Project& p, int channel, const model::chains::Chain& chain)
    {
        INFO (chain.role);
        const auto& m = p.mixer[static_cast<size_t> (channel)];
        CHECK (m.effects.size() == chain.inserts.size());
        CHECK (m.sends.size() == chain.sends.size());
        auto id = chain.bus;
        auto at = m.output;
        for (; ! id.empty(); id = set.bus (id)->parent)
        {
            CHECK (at == model::chains::factoryChannel (p, "bus." + id));
            REQUIRE (at > 0);
            at = p.mixer[static_cast<size_t> (at)].output;
        }
        CHECK (at == 0);
        for (size_t i = 0; i < chain.sends.size(); ++i)
        {
            CHECK (m.sends[i].target == model::chains::factoryChannel (p, "return." + chain.sends[i].returnId));
            CHECK ((m.sends[i].level == 0.0f) == chain.sends[i].isThrow);
        }
    };
    // One at a time, each in a song of its own.
    for (size_t i = 0; i < set.chains.size(); ++i)
    {
        auto one = all;
        REQUIRE_FALSE (model::chains::applyFactory (one, set, { channels[i] }).refused);
        check (one, channels[i], set.chains[i]);
    }
    const auto report = model::chains::applyFactory (all, set, channels);
    REQUIRE_FALSE (report.refused);
    CHECK (report.chained.size() == 53);
    CHECK (static_cast<int> (all.mixer.size()) <= model::Project::maxMixerChannels);
    for (size_t i = 0; i < set.chains.size(); ++i)
        check (all, channels[i], set.chains[i]);

    // Nothing the plan made was dropped from the graph as a loop.
    size_t wanted = 0;
    for (size_t c = 1; c < all.mixer.size(); ++c)
        wanted += 1 + all.mixer[c].sends.size();
    size_t made = 0;
    for (const auto& [from, to] : all.mixGraph().edges)
        made += from > 0 && to >= 0 ? 1 : 0;
    CHECK (made >= wanted - static_cast<size_t> (std::count_if (all.mixer.begin() + 1, all.mixer.end(), [] (const auto& m) { return m.output == 0; })));

    const auto before = all.mixer;
    CHECK_FALSE (model::chains::applyFactory (all, set, channels).changedSomething());
    CHECK (all.mixer == before);
}

TEST_CASE ("A song with factory routing and a missing key saves and opens the same", "[chains][factory]")
{
    model::Project song;
    const auto channel = model::routing::giveTrackChannel (song, song.addTrack ("Snare"));
    REQUIRE_FALSE (model::chains::applyFactory (song, app::signalChains::factory(), { channel }).refused);
    song.mixer[static_cast<size_t> (channel)].effects.front().keyRole = "kick";
    CHECK (app::songFormatVersionFor (song) == 4);
    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (song, {}), back).ok());
    model::Project again;
    REQUIRE (app::projectFromJson (app::projectToJson (back, {}), again).ok());
    REQUIRE (back.mixer.size() == song.mixer.size());
    for (size_t c = 0; c < song.mixer.size(); ++c)
    {
        INFO (song.mixer[c].name);
        CHECK (back.mixer[c].factoryId == song.mixer[c].factoryId);
        CHECK (back.mixer[c].output == song.mixer[c].output);
        // A level is saved as decimal text, so it may move in the last digits, but never a second time.
        REQUIRE (back.mixer[c].sends.size() == song.mixer[c].sends.size());
        for (size_t i = 0; i < song.mixer[c].sends.size(); ++i)
        {
            auto opened = back.mixer[c].sends[i];
            CHECK (std::abs (opened.level - song.mixer[c].sends[i].level) < 1.0e-6f);
            opened.level = song.mixer[c].sends[i].level;
            CHECK (opened == song.mixer[c].sends[i]);
        }
        CHECK (again.mixer[c].sends == back.mixer[c].sends);
        CHECK (back.mixer[c].factoryChain == song.mixer[c].factoryChain);
    }
    CHECK (back.mixer[static_cast<size_t> (channel)].effects.front().keyRole == "kick");
}

namespace
{
    using model::chains::ChainPick;

    model::chains::SwitchReport pick (model::Project& p, int channel, const ChainPick& what, bool yes = false, model::chains::Options options = {})
    {
        return model::chains::switchChain (p, app::signalChains::factory(), channel, what, yes, std::move (options), {}, app::signalChains::effectFacts());
    }

    /** A song with one track of that role and its factory chain. */
    model::Project songWith (const std::string& role, int& channel)
    {
        model::Project p;
        channel = model::routing::giveTrackChannel (p, p.addTrack ("Part"));
        p.mixer[static_cast<size_t> (channel)].role = role;
        REQUIRE_FALSE (model::chains::applyFactory (p, app::signalChains::factory(), { channel }).refused);
        return p;
    }

    /** The mixer with nothing that tells one new effect from another. */
    std::vector<model::MixerChannel> plain (std::vector<model::MixerChannel> mixer)
    {
        for (auto& m : mixer)
            for (auto& e : m.effects)
                e.id = model::invalidId;
        return mixer;
    }

    model::MixerChannel& at (model::Project& p, int channel) { return p.mixer[static_cast<size_t> (channel)]; }

    float sendTo (const model::Project& p, int channel, const std::string& returnId)
    {
        for (const auto& s : p.mixer[static_cast<size_t> (channel)].sends)
            if (s.target == model::chains::factoryChannel (p, "return." + returnId))
                return s.level;
        return -1.0f;   // no such send
    }

    float gain (float db) { return std::pow (10.0f, db / 20.0f); }
}

TEST_CASE ("All 48 approved alternatives are packaged, by name", "[chains][factory][variants]")
{
    const auto& set = app::signalChains::factory();
    const auto rows = approvedRows ("variant");
    CHECK (rows.size() == 84);
    std::set<juce::String> sources;
    size_t packaged = 0;
    for (const auto& c : set.chains)  packaged += c.variants.size();
    for (const auto& r : set.returns) packaged += r.variants.size();
    CHECK (packaged == 84);
    for (const auto& row : rows)
    {
        const auto c = cells (row);
        INFO (row);
        (void) sources.insert (c[1]);
        const auto* chain = set.chainFor (c[2].toStdString());
        const auto& list = chain != nullptr ? chain->variants : set.returnSpec (c[2].toStdString())->variants;
        const auto it = std::find_if (list.begin(), list.end(), [&c] (const auto& v) { return v.id == c[3].toStdString(); });
        REQUIRE (it != list.end());
        CHECK (juce::String::fromUTF8 (it->name.c_str()) == c[4]);
    }
    CHECK (sources.size() == 48);
}

TEST_CASE ("Every variant goes on and comes off without a trace", "[chains][factory][variants]")
{
    int tried = 0;
    for (const auto& chain : app::signalChains::factory().chains)
    {
        int channel = 0;
        const auto base = songWith (chain.role, channel);
        std::vector<ChainPick> picks;
        for (const auto& v : chain.variants)
            if (v.choices.empty()) picks.push_back ({ chain.id, v.id, {} });
            else for (const auto& c : v.choices) picks.push_back ({ chain.id, v.id, c.id });
        for (const auto& one : picks)
        {
            INFO (chain.role << " " << one.variantId << " " << one.choiceId);
            ++tried;
            auto direct = base;
            auto report = pick (direct, channel, one);
            CHECK_FALSE (report.needsYes);   // nothing of the user's is there
            REQUIRE_FALSE (report.refused);
            const auto want = model::chains::withVariant (chain, one.variantId, one.choiceId);
            REQUIRE (want.has_value());
            const auto& m = at (direct, channel);
            REQUIRE (m.effects.size() == want->inserts.size());
            for (size_t i = 0; i < m.effects.size(); ++i)
            {
                CHECK (m.effects[i].type == want->inserts[i].effect);
                CHECK (m.effects[i].params == want->inserts[i].params);
                CHECK (m.effects[i].bypassed == (want->inserts[i].bypassed || ! want->inserts[i].keyRole.empty()));
            }
            CHECK (m.pan == want->pan);
            CHECK (m.mono == want->mono);
            CHECK (m.sends.size() == want->sends.size());

            // Through any other version it ends up the same, and back at the chain it is the first song.
            for (const auto& other : picks)
            {
                auto round = base;
                CHECK_FALSE (pick (round, channel, other).needsYes);
                CHECK_FALSE (pick (round, channel, one).needsYes);
                CHECK (plain (round.mixer)[static_cast<size_t> (channel)].effects == plain (direct.mixer)[static_cast<size_t> (channel)].effects);
                CHECK (round.mixer.size() == direct.mixer.size());
                CHECK_FALSE (pick (round, channel, { chain.id, {}, {} }).needsYes);
                CHECK (plain (round.mixer) == plain (base.mixer));
            }

            // Saved, opened and switched back: still nothing taken for an edit.
            model::Project opened;
            REQUIRE (app::projectFromJson (app::projectToJson (direct, {}), opened).ok());
            CHECK_FALSE (pick (opened, channel, { chain.id, {}, {} }).needsYes);
        }
    }
    CHECK (tried == 74 + 2 + 1 + 1 + 9);   // three of them have choices
}

TEST_CASE ("Approved variants set what the approved rows say", "[chains][factory][variants]")
{
    int c = 0;
    auto vocal = songWith ("leadVocal", c);
    const auto tune = at (vocal, c).effects.at (9).id;
    CHECK_FALSE (pick (vocal, c, { "factory.leadVocal", "earlyPitchCorrection", {} }).needsYes);
    REQUIRE (at (vocal, c).effects.size() == 10);
    CHECK (at (vocal, c).effects[0].type == "mrAutoPitch");
    CHECK (at (vocal, c).effects[0].id == tune);
    CHECK (at (vocal, c).effects[0].bypassed);
    CHECK (at (vocal, c).effects[0].params.at ("followSongKey") == 1.0f);

    auto nylon = songWith ("classicalNylon", c);
    CHECK (sendTo (nylon, c, "shortWoodenRoom") == -1.0f);
    CHECK (pick (nylon, c, { "factory.classicalNylon", "nylonRhythm", {} }).busesMade.size() == 1);
    CHECK (near (sendTo (nylon, c, "shortWoodenRoom"), gain (-21.0f)));
    CHECK (sendTo (nylon, c, "warmAcousticChamber") == 0.0f);
    CHECK (at (nylon, c).effects[0].params.at ("lowCut") == 95.0f);

    auto trumpets = songWith ("trumpets", c);
    (void) pick (trumpets, c, { "factory.trumpets", "popOrchestra", {} });
    CHECK (near (sendTo (trumpets, c, "shortHornRoom"), gain (-19.0f)));
    auto sax = songWith ("saxophones", c);
    CHECK (pick (sax, c, { "factory.saxophones", "saxRegister", {} }).refused);   // which one?
    (void) pick (sax, c, { "factory.saxophones", "saxRegister", "baritone" });
    CHECK (at (sax, c).effects[0].params.at ("lowCut") == 60.0f);
    CHECK (at (sax, c).factoryChain.variantId == "saxRegister:baritone");

    auto steel = songWith ("dreadnoughtSteel", c);
    const auto tracks = steel.tracks.size();
    const auto report = pick (steel, c, { "factory.dreadnoughtSteel", "doubleTrackedRhythm", "right" });
    CHECK (at (steel, c).pan == 0.8f);
    CHECK (report.notes.find ("two recorded takes") != std::string::npos);
    CHECK (steel.tracks.size() == tracks);   // advice, never carried out

    auto drop = songWith ("fx", c);
    (void) pick (drop, c, { "factory.fx", "subDrop", {} });
    CHECK (at (drop, c).mono);
    REQUIRE (at (drop, c).effects.size() == 3);
    CHECK (at (drop, c).effects[1].bypassed);
    CHECK (at (drop, c).effects[2].params.at ("ceiling") == -1.0f);
}

TEST_CASE ("The user's own changes are listed, and stay until they agree", "[chains][factory][variants]")
{
    int c = 0;
    auto song = songWith ("electricGuitar", c);
    at (song, c).effects[1].params["lowCut"] = 140.0f;
    at (song, c).effects[2].bypassed = false;
    at (song, c).sends[0].level = 0.9f;
    at (song, c).pan = -0.2f;
    at (song, c).volume = 0.5f;
    (void) song.addEffect (c, "limiter");
    const auto before = song;
    int heard = 0;
    (void) song.addListener ([&heard] { ++heard; });

    const auto asked = pick (song, c, { "factory.electricGuitar", "overdrivenRhythm", {} });
    CHECK (asked.needsYes);
    CHECK_FALSE (asked.changedSomething());
    CHECK (heard == 0);
    CHECK (song.mixer == before.mixer);
    CHECK (song.peekNextId() == before.peekNextId());
    juce::String all;
    for (const auto& e : asked.edits)
        all << juce::String::fromUTF8 (e.c_str()) << "\n";
    INFO (all);
    CHECK (asked.edits.size() == 4);   // not the pan: both versions have the same one, so it stays
    CHECK (all.contains ("Mr Studio EQ in slot 2 has settings you changed"));
    CHECK (all.contains ("Mr FET in slot 3 is one you turned on"));
    CHECK (all.contains ("slot 5 is one you added"));
    CHECK (all.contains ("send to"));

    const auto done = pick (song, c, { "factory.electricGuitar", "overdrivenRhythm", {} }, true);
    CHECK (done.changedSomething());
    CHECK (at (song, c).effects.size() == 4);
    CHECK (at (song, c).pan == -0.2f);
    CHECK (at (song, c).volume == 0.5f);
    CHECK (sendTo (song, c, "electricSpring") == 0.0f);

    // A setting put back where it was is no edit, even when it is now written down.
    int d = 0;
    auto same = songWith ("electricGuitar", d);
    at (same, d).effects[1].params["output"] = 0.0f;
    CHECK_FALSE (pick (same, d, { "factory.electricGuitar", "cleanDi", {} }).needsYes);

    // A channel with effects of its own and no factory chain: they are all the user's.
    model::Project own;
    const auto o = model::routing::giveTrackChannel (own, own.addTrack ("Part"));
    (void) own.addEffect (o, "limiter");
    CHECK (pick (own, o, { "factory.electricGuitar", {}, {} }).edits.size() == 1);
    CHECK (at (own, o).effects.size() == 1);
    CHECK_FALSE (pick (own, o, { "factory.electricGuitar", {}, {} }, true).refused);
    CHECK (at (own, o).output == model::chains::factoryChannel (own, "bus.electricGuitars"));

    // Made from other factory data: it says so instead of guessing.
    int e = 0;
    auto old = songWith ("electricGuitar", e);
    at (old, e).factoryChain.revision = 99;
    const auto unsure = pick (old, e, { "factory.electricGuitar", {}, {} });
    CHECK (unsure.needsYes);
    CHECK (unsure.edits.front().find ("earlier version") != std::string::npos);
}

TEST_CASE ("Automation follows an effect that stays, and is listed when it would go", "[chains][factory][variants]")
{
    int c = 0;
    auto song = songWith ("leadVocal", c);
    const auto lane = [&song, c] (size_t slot, const char* param)
    {
        model::AutomationLane l;
        l.id = song.newId();
        l.target = model::AutomationTarget::effectParam;
        l.channel = c;
        l.effectId = song.mixer[static_cast<size_t> (c)].effects[slot].id;
        l.param = param;
        song.automation.push_back (l);
    };
    lane (0, "lowCut");
    model::MixSnapshot snap;
    model::MixSnapshotChannel sc;
    sc.channel = c;
    for (const auto& e : at (song, c).effects)
        sc.effectBypassed.push_back (e.bypassed);
    snap.channels.push_back (sc);
    song.mixSnapshots.push_back (snap);
    CHECK_FALSE (pick (song, c, { "factory.leadVocal", "earlyPitchCorrection", {} }).needsYes);
    CHECK (song.automation.size() == 1);
    CHECK (at (song, c).effects[1].id == song.automation[0].effectId);
    // Recalling the snapshot must not turn pitch correction on.
    CHECK (song.mixSnapshots[0].channels[0].effectBypassed.at (0));
    CHECK_FALSE (song.mixSnapshots[0].channels[0].effectBypassed.at (9));

    auto riser = songWith ("fx", c);
    model::AutomationLane l;
    l.id = riser.newId();
    l.target = model::AutomationTarget::effectParam;
    l.channel = c;
    l.effectId = at (riser, c).effects[0].id;
    l.param = "highCut";
    riser.automation.push_back (l);
    const auto asked = pick (riser, c, { "factory.fx", "synthRiser", {} });
    CHECK (asked.needsYes);
    CHECK (asked.edits.empty());
    REQUIRE (asked.automation.size() == 1);
    CHECK (asked.automation[0] == "Mr Studio EQ: highCut");
    CHECK (riser.automation.size() == 1);
    (void) pick (riser, c, { "factory.fx", "synthRiser", {} }, true);
    CHECK (riser.automation.empty());
}

TEST_CASE ("A kick duck asks for the kick, and keeps it while the variant stays", "[chains][factory][variants]")
{
    int c = 0;
    auto song = songWith ("bass", c);
    const auto kick = model::routing::giveTrackChannel (song, song.addTrack ("Kick"));
    auto unasked = song;
    const auto report = pick (unasked, c, { "factory.bass", "gentleKickDuck", {} });
    CHECK (report.keys == std::vector<std::string> { "kick" });
    REQUIRE (at (unasked, c).effects.size() == 7);
    CHECK (at (unasked, c).effects[6].bypassed);

    model::chains::Options options;
    options.keys["kick"] = kick;
    CHECK (pick (song, c, { "factory.bass", "gentleKickDuck", {} }, false, options).keys.empty());
    CHECK (at (song, c).effects.at (6).sidechain == kick);
    CHECK_FALSE (at (song, c).effects.at (6).bypassed);
    CHECK_FALSE (pick (song, c, { "factory.bass", "gentleKickDuck", {} }).needsYes);   // choosing a key is no edit
    CHECK (at (song, c).effects.at (6).sidechain == kick);
}

TEST_CASE ("The shared drum crush names every track it changes", "[chains][factory][variants]")
{
    const auto& set = app::signalChains::factory();
    model::Project song;
    std::vector<int> channels;
    std::vector<std::string> senders;
    for (const auto& chain : set.chains)
        if (std::any_of (chain.sends.begin(), chain.sends.end(), [] (const auto& s) { return s.returnId == "parallelDrumCrush"; }))
        {
            channels.push_back (model::routing::giveTrackChannel (song, song.addTrack ("Part " + chain.role)));
            at (song, channels.back()).role = chain.role;
            senders.push_back ("Part " + chain.role);
        }
    REQUIRE (senders.size() > 1);
    REQUIRE_FALSE (model::chains::applyFactory (song, set, channels).refused);
    const auto before = song.mixer;
    const auto crush = [&] (const std::string& variant, bool yes)
    {
        return model::chains::switchReturn (song, set, "parallelDrumCrush", variant, yes, {}, app::signalChains::effectFacts());
    };
    const auto asked = crush ("hardParallelDrumBlend", false);
    CHECK (asked.needsYes);
    CHECK (asked.edits.empty());
    CHECK (asked.alsoChanges == senders);
    CHECK (song.mixer == before);
    CHECK (crush ("hardParallelDrumBlend", true).changedSomething());
    const auto channel = model::chains::factoryChannel (song, "return.parallelDrumCrush");
    CHECK (at (song, channel).effects[0].type == "mrGlue");
    CHECK (at (song, channel).effects[1].id == before[static_cast<size_t> (channel)].effects[1].id);
    model::Project opened;
    REQUIRE (app::projectFromJson (app::projectToJson (song, {}), opened).ok());
    CHECK (at (opened, channel).factoryChain.variantId == "hardParallelDrumBlend");
    CHECK (crush ({}, true).edits.empty());
    CHECK (plain (song.mixer) == plain (before));
}

TEST_CASE ("A return the user changed stays when no version needs it", "[chains][factory][variants]")
{
    int c = 0;
    auto song = songWith ("classicalNylon", c);
    const auto size = song.mixer.size();
    (void) pick (song, c, { "factory.classicalNylon", "nylonRhythm", {} });
    CHECK (song.mixer.size() == size + 1);
    at (song, model::chains::factoryChannel (song, "return.shortWoodenRoom")).volume = 0.7f;
    (void) pick (song, c, { "factory.classicalNylon", {}, {} });
    CHECK (song.mixer.size() == size + 1);
    CHECK (sendTo (song, c, "shortWoodenRoom") == -1.0f);
}

TEST_CASE ("Routing only sets the group, and asks before moving an output", "[chains][factory][variants]")
{
    int c = 0;
    auto song = songWith ("electricGuitar", c);
    const auto group = model::chains::factoryChannel (song, "bus.electricGuitars");
    const auto effects = at (song, c).effects;
    const auto sends = at (song, c).sends;
    model::chains::Options routing;
    routing.loadChains = false;
    const model::chains::ChainPick guitar { "factory.electricGuitar", {}, {} };
    const auto route = [&] (bool yes) { return model::chains::switchChain (song, app::signalChains::factory(), c, guitar, yes, routing); };

    CHECK (route (false).refused);   // it is there already

    at (song, c).output = 0;
    const auto put = route (false);
    CHECK_FALSE (put.needsYes);
    CHECK (put.routed == std::vector<int> { c });
    CHECK (at (song, c).output == group);

    const auto mine = model::routing::addBus (song, "Mine");
    REQUIRE (model::routing::setOutput (song, c, mine));
    const auto asked = route (false);
    CHECK (asked.needsYes);
    CHECK (asked.edits.size() == 1);
    CHECK (at (song, c).output == mine);
    CHECK_FALSE (route (true).refused);
    CHECK (at (song, c).output == group);
    CHECK (at (song, c).effects == effects);
    CHECK (at (song, c).sends == sends);

    routing.routeToBuses = false;
    CHECK (route (true).refused);    // nothing chosen
}

TEST_CASE ("Saving one edited chain leaves the rest of the user's file alone", "[chains][factory]")
{
    namespace sc = app::signalChains;
    const juce::TemporaryFile temp ("chains");
    const auto folder = temp.getFile();
    REQUIRE (folder.createDirectory());
    juce::StringArray problems;

    // The user's file has a lead vocal of their own.
    auto personal = sc::builtIn();
    for (auto& c : personal.chains)
        if (c.role == "leadVocal")
            c.inserts.resize (2);
    REQUIRE (sc::saveUserFile (folder, personal).wasOk());

    // They edit the factory's trumpets.
    auto shown = sc::loadLayered (folder, problems).set;
    auto edited = *shown.chainFor ("trumpets");
    REQUIRE_FALSE (edited.inserts.empty());
    edited.inserts[0].bypassed = ! edited.inserts[0].bypassed;
    REQUIRE (sc::saveUserChain (folder, edited, shown).wasOk());

    const auto now = sc::loadLayered (folder, problems);
    CHECK (problems.isEmpty());
    CHECK (std::set<std::string> (now.personalRoles.begin(), now.personalRoles.end()) == std::set<std::string> { "leadVocal", "trumpets" });
    CHECK (now.set.chainFor ("trumpets")->inserts[0].bypassed == edited.inserts[0].bypassed);
    CHECK (now.set.chainFor ("trumpets")->id.empty());
    CHECK (now.set.chainFor ("trumpets")->sends.size() == edited.sends.size());
    CHECK (now.set.chainFor ("leadVocal")->inserts.size() == 2);

    // With the switch off, every chain that was in the file is still there.
    const auto off = sc::load (folder, problems);
    CHECK (problems.isEmpty());
    CHECK (off.chains.size() == personal.chains.size() + 1);

    // A file with a problem is never written over.
    const auto file = sc::userFile (folder);
    REQUIRE (file.replaceWithText ("{ not json"));
    CHECK (sc::saveUserChain (folder, edited, shown).failed());
    CHECK (file.loadFileAsString() == "{ not json");
    folder.deleteRecursively();
}

namespace
{
    const char* const percussionRoles[] { "shaker", "tambourine", "conga", "bongo", "clap", "snap" };
}

TEST_CASE ("Every effect of the percussion chains is a preset that can be used again (ADR-0231)", "[chains][factory][percussion]")
{
    const auto& set = app::signalChains::factory();
    std::vector<Step> steps = set.bus ("percussion")->inserts;
    for (const auto* role : percussionRoles)
    {
        const auto* chain = set.chainFor (role);
        REQUIRE (chain != nullptr);
        CHECK (chain->bus == "percussion");
        steps.insert (steps.end(), chain->inserts.begin(), chain->inserts.end());
        for (const auto& s : chain->sends)
        {
            const auto* ret = set.returnSpec (s.returnId);
            REQUIRE (ret != nullptr);
            CHECK (ret->parent == "mix");
            CHECK (dsp::findBuiltInPreset (s.returnId) != nullptr);
        }
    }
    CHECK (steps.size() == 32);
    for (const auto& step : steps)
    {
        INFO (step.label);
        const auto type = *dsp::effectTypeFromString (step.effect);
        const auto& specs = dsp::paramSpecs (type);
        std::vector<float> values;
        if (type == dsp::EffectType::studioEq)
        {
            for (const auto& p : dsp::studioEq::presets())
                if (p.name == step.label)
                    values = dsp::studioEq::valuesFor (p, 0.0f);
        }
        else
            for (const auto& p : dsp::builtInPresets (type))
                if (p.name == step.label)
                    values = dsp::valuesFor (type, p);
        REQUIRE (values.size() == specs.size());
        for (size_t i = 0; i < specs.size(); ++i)
        {
            INFO (specs[i].id);
            const auto it = step.params.find (specs[i].id);
            CHECK (near (it != step.params.end() ? it->second : specs[i].defaultValue, values[i]));
        }
    }
}

TEST_CASE ("A new song sets up all six percussion tracks by their names (ADR-0231)", "[chains][factory][percussion]")
{
    const auto& set = app::signalChains::factory();
    model::Project p;
    p.roleRules = model::RoleRules::catalog;
    std::vector<int> channels;
    for (const auto* name : { "Shakers", "Tambourines", "Congas", "Bongos", "Claps", "Snaps" })
    {
        const auto c = model::routing::giveTrackChannel (p, p.addTrack (name));
        REQUIRE (c > 0);
        p.mixer[static_cast<size_t> (c)].name = name;
        channels.push_back (c);
    }
    REQUIRE_FALSE (model::chains::applyFactory (p, set, channels).refused);
    const auto bus = model::chains::factoryChannel (p, "bus.percussion");
    REQUIRE (bus > 0);
    CHECK (at (p, bus).name == "Percussion");
    CHECK (at (p, bus).output == model::chains::factoryChannel (p, "bus.mix"));
    CHECK (model::chains::factoryChannel (p, "bus.drums") < 0);
    for (size_t i = 0; i < channels.size(); ++i)
    {
        INFO (percussionRoles[i]);
        const auto& m = at (p, channels[i]);
        CHECK (m.factoryChain.chainId == std::string ("factory.") + percussionRoles[i]);
        CHECK (m.output == bus);
        CHECK (m.pan == set.chainFor (percussionRoles[i])->pan);
        CHECK (m.effects.size() == set.chainFor (percussionRoles[i])->inserts.size());
        CHECK (m.sends.size() == set.chainFor (percussionRoles[i])->sends.size());
    }
    CHECK (sendTo (p, channels[5], "snapSlapback") == 0.0f);   // silent until it is raised
}

TEST_CASE ("An earlier song can load the percussion chains on a track of its own (ADR-0231)", "[chains][factory][percussion]")
{
    model::Project p;   // the original rules, as the owner's songs from before the factory groups
    REQUIRE (p.roleRules == model::RoleRules::original);
    const auto c = model::routing::giveTrackChannel (p, p.addTrack ("Shakers"));
    REQUIRE (c > 0);
    at (p, c).name = "Shakers";
    CHECK (model::roles::channelRole (p, c).role == model::roles::Role::percussion);
    const auto report = pick (p, c, { "factory.shaker", {}, {} });
    CHECK_FALSE (report.refused);
    CHECK_FALSE (report.needsYes);
    CHECK (at (p, c).effects.size() == 4);
    CHECK (at (p, c).output == model::chains::factoryChannel (p, "bus.percussion"));
    CHECK (near (sendTo (p, c, "shakerRoom"), gain (-18.0f)));
    CHECK (p.roleRules == model::RoleRules::original);

    model::Project saved, opened;   // levels are saved as decimal text, so only the first save may round them
    REQUIRE (app::projectFromJson (app::projectToJson (p, {}), saved).ok());
    REQUIRE (app::projectFromJson (app::projectToJson (saved, {}), opened).ok());
    CHECK (plain (opened.mixer) == plain (saved.mixer));
    CHECK (at (opened, c).factoryChain == at (p, c).factoryChain);
    CHECK (at (opened, c).output == at (p, c).output);
}

TEST_CASE ("A song with the earlier clap chain and Percussion group keeps them (ADR-0231)", "[chains][factory][percussion]")
{
    // The set as it was before, from the copies the app keeps of what it shipped.
    const auto root = juce::JSON::parse (juce::File (MS_SOURCE_DIR).getChildFile ("resources/chains/shipped_chains.json").loadFileAsString());
    const auto last = root["sets"].getArray()->getLast();
    model::chains::ChainSet old;
    const auto problems = app::signalChains::parse (juce::JSON::toString (last), old);
    INFO (problems.joinIntoString ("\n"));
    REQUIRE (problems.isEmpty());
    REQUIRE (old.revision == 1);
    REQUIRE (old.chainFor ("clap") != nullptr);
    CHECK (old.chains.size() == 48);   // the whole file, as it was published
    for (const auto& chain : old.chains)
        CHECK (app::signalChains::wasShipped (chain));
    for (const auto& group : old.buses)
        CHECK (app::signalChains::wasShipped (group));

    model::Project song;
    song.roleRules = model::RoleRules::catalog;
    const auto clap = model::routing::giveTrackChannel (song, song.addTrack ("Claps"));
    at (song, clap).name = "Claps";
    at (song, clap).role = "clap";
    REQUIRE_FALSE (model::chains::applyFactory (song, old, { clap }).refused);
    REQUIRE (at (song, clap).factoryChain.revision == 1);

    model::Project saved, opened;   // levels are saved as decimal text, so only the first save may round them
    REQUIRE (app::projectFromJson (app::projectToJson (song, {}), saved).ok());
    REQUIRE (app::projectFromJson (app::projectToJson (saved, {}), opened).ok());
    CHECK (plain (opened.mixer) == plain (saved.mixer));   // opening changes nothing
    CHECK (at (opened, clap).effects.size() == old.chainFor ("clap")->inserts.size());
    CHECK (at (opened, clap).factoryChain == at (song, clap).factoryChain);
    const auto& set = app::signalChains::factory();
    CHECK_FALSE (model::chains::applyFactory (opened, set, { clap }).changedSomething());
    CHECK (plain (opened.mixer) == plain (saved.mixer));

    // The new chain goes on only when the user says yes, and the song's own group stays in place.
    const auto facts = app::signalChains::effectFacts();
    const auto asked = model::chains::switchChain (opened, set, clap, { "factory.clap", {}, {} }, false, {}, {}, facts);
    CHECK (asked.needsYes);
    CHECK (plain (opened.mixer) == plain (saved.mixer));
    REQUIRE_FALSE (model::chains::switchChain (opened, set, clap, { "factory.clap", {}, {} }, true, {}, {}, facts).refused);
    CHECK (at (opened, clap).effects.size() == 6);
    CHECK (at (opened, clap).factoryChain.revision == 2);

    // An earlier mono chain does not leave the stereo one that replaces it in mono.
    model::Project drums;
    drums.roleRules = model::RoleRules::catalog;
    const auto kick = model::routing::giveTrackChannel (drums, drums.addTrack ("Kick"));
    at (drums, kick).name = "Kick";
    at (drums, kick).role = "kick";
    REQUIRE_FALSE (model::chains::applyFactory (drums, old, { kick }).refused);
    REQUIRE (at (drums, kick).mono);
    REQUIRE_FALSE (set.chainFor ("clap")->mono);
    REQUIRE_FALSE (model::chains::switchChain (drums, set, kick, { "factory.clap", {}, {} }, true, {}, {}, facts).refused);
    CHECK_FALSE (at (drums, kick).mono);
}
