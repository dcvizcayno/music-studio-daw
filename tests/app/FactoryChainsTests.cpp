#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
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
    CHECK (set.revision == 1);
    CHECK (set.chains.size() == 48);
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
    CHECK (returns == 30);
    CHECK (sends == 53);
    CHECK (inserts == 244);
    CHECK (on == 141);      // 142 in the workbook; Vocal PitchTune starts off (O1)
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
    REQUIRE (rows.size() == 244 + 26);   // and the 26 reverb and delay returns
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
    CHECK (exact == 69 + 13);
    CHECK (read == 175 + 13);
}

TEST_CASE ("Factory roles, groups, returns and sends match their approved rows", "[chains][factory]")
{
    const auto& set = app::signalChains::factory();
    std::map<juce::String, std::string> returnId { { "None", {} } };
    for (const auto& row : approvedRows ("return"))
        returnId[cells (row)[6]] = cells (row)[2].toStdString();
    CHECK (returnId.size() == 31);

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
    CHECK (app::signalChains::loadLayered (nowhere, problems).set.chains.size() == 48);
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
    CHECK (over.set.chains.size() == 48);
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
    CHECK (report.chained.size() == 48);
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
