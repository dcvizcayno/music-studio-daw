#include <ms/model/Articulations.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace ms::model::articulation;
using Catch::Approx;

namespace
{
    /** The owner's example map, plus a pizzicato on channel 2 and a staccato without a fallback. */
    Map strings()
    {
        Map m;
        m.name = "Strings";
        m.groups = { { "technique", true }, { "color", false } };
        Articulation legato;
        legato.id = "strings.legato";
        legato.label = "Legato";
        legato.group = "technique";
        legato.timingOffsetMs = -75.0;
        legato.fallback = "strings.sustain";
        legato.on = { { Step::Kind::cc, 32, 20 }, { Step::Kind::note, 0, 100 } };
        legato.lengthPercent = 102.0f;
        Articulation sustain;
        sustain.id = "strings.sustain";
        sustain.group = "technique";
        sustain.on = { { Step::Kind::cc, 32, 10 } };
        Articulation pizz;
        pizz.id = "strings.pizzicato";
        pizz.group = "technique";
        pizz.on = { { Step::Kind::cc, 32, 40 } };
        pizz.channel = 2;
        pizz.velocityScale = 0.5f;
        Articulation sord;
        sord.id = "strings.con_sordino";
        sord.group = "color";
        sord.on = { { Step::Kind::cc, 68, 127 } };
        sord.off = { { Step::Kind::cc, 68, 0 } };
        Articulation trem;
        trem.id = "strings.tremolo_colour";
        trem.group = "color";
        trem.on = { { Step::Kind::cc, 69, 127 } };
        trem.off = { { Step::Kind::cc, 69, 0 } };
        m.articulations = { legato, sustain, pizz, sord, trem };
        return m;
    }

    NoteIn note (double on, double off, int key, std::string technique = {}, std::optional<std::vector<std::string>> addOns = std::nullopt)
    {
        NoteIn n;
        n.on = on;
        n.off = off;
        n.key = key;
        n.wanted.technique = std::move (technique);
        n.wanted.addOns = std::move (addOns);
        return n;
    }

    const auto at120 = [] (double) { return 2.0; };   // 120 BPM: two beats a second

    std::vector<EventOut> only (const std::vector<EventOut>& all, std::uint8_t kind)
    {
        std::vector<EventOut> out;
        std::copy_if (all.begin(), all.end(), std::back_inserter (out), [kind] (const EventOut& e) { return (e.status & 0xf0) == kind; });
        return out;
    }

    bool isNoteOn (const EventOut& e, int key) { return (e.status & 0xf0) == 0x90 && e.data1 == key; }
}

TEST_CASE ("keyFromName reads pitch names with octave -1 at zero", "[articulation]")
{
    CHECK (keyFromName ("C-1") == 0);
    CHECK (keyFromName ("D0") == 14);
    CHECK (keyFromName ("C#1") == 25);
    CHECK (keyFromName ("Eb3") == 51);
    CHECK (keyFromName ("C4") == 60);
    CHECK (keyFromName ("H2") == -1);
    CHECK (keyFromName ("C") == -1);
    CHECK (keyFromName ("G9") == 127);
    CHECK (keyFromName ("A9") == -1);
}

TEST_CASE ("ART-01: chasing from mid-phrase sends the state in force there", "[articulation]")
{
    const auto map = strings();
    const auto r = render (map, { note (4, 5, 60, "strings.legato", std::vector<std::string> { "strings.con_sordino" }),
                                  note (8, 9, 62, "strings.pizzicato", std::vector<std::string> {}) },
                           {}, at120);
    REQUIRE (r.checkpoints.size() == 2);
    // Starting playback at beat 6 (between the two notes): the last checkpoint at or before 6 holds.
    const auto it = std::find_if (r.checkpoints.rbegin(), r.checkpoints.rend(), [] (const auto& c) { return c.first <= 6.0; });
    REQUIRE (it != r.checkpoints.rend());
    CHECK (it->second == State { "strings.legato", "strings.con_sordino" });
    const auto chase = stateEvents (map, it->second, 6.0, 0, {});
    REQUIRE (chase.size() == 4);   // legato CC + key switch on/off, then sordino CC
    CHECK (chase[0].status == 0xb0);
    CHECK (chase[0].data1 == 32);
    CHECK (chase[0].data2 == 20);
    CHECK (chase[3].data1 == 68);
    CHECK (chase[3].data2 == 127);
}

TEST_CASE ("ART-02: a negative timing offset starts the note early by that many milliseconds", "[articulation]")
{
    const auto r = render (strings(), { note (4, 5, 60, "strings.legato") }, {}, at120);
    const auto ons = only (r.events, 0x90);
    const auto it = std::find_if (ons.begin(), ons.end(), [] (const EventOut& e) { return e.data1 == 60; });
    REQUIRE (it != ons.end());
    const auto earlyMs = (4.0 - it->beat) / 2.0 * 1000.0;
    CHECK (earlyMs == Approx (75.0).margin (3.0));
    // The switch still lands before the note, by the lead.
    const auto cc = only (r.events, 0xb0);
    REQUIRE_FALSE (cc.empty());
    CHECK (cc.front().beat < it->beat);
    CHECK (it->beat - cc.front().beat == Approx (switchLeadBeats));
    // Length follows the technique's 102 %.
    const auto offs = only (r.events, 0x80);
    const auto off = std::find_if (offs.begin(), offs.end(), [] (const EventOut& e) { return e.data1 == 60; });
    REQUIRE (off != offs.end());
    CHECK (off->beat - it->beat == Approx (1.02));
}

TEST_CASE ("ART-03: a shifted note on the first beat is clamped so its switch fits before it", "[articulation]")
{
    const auto r = render (strings(), { note (0, 1, 60, "strings.legato") }, {}, at120);
    REQUIRE_FALSE (r.events.empty());
    for (const auto& e : r.events)
        CHECK (e.beat >= 0.0);
    const auto note60 = std::find_if (r.events.begin(), r.events.end(), [] (const EventOut& e) { return isNoteOn (e, 60); });
    REQUIRE (note60 != r.events.end());
    CHECK (note60->beat == Approx (switchLeadBeats));
    CHECK (r.events.front().beat == Approx (0.0));
    CHECK (r.events.front().status == 0xb0);
}

TEST_CASE ("ART-04: techniques replace each other, colours stack and end on their own", "[articulation]")
{
    const auto map = strings();
    const auto r = render (map, { note (0, 1, 60, "strings.sustain", std::vector<std::string> { "strings.con_sordino" }),
                                  note (1, 2, 62, "", std::vector<std::string> { "strings.con_sordino", "strings.tremolo_colour" }),
                                  note (2, 3, 64, "strings.pizzicato"),
                                  note (3, 4, 65, "", std::vector<std::string> { "strings.tremolo_colour" }) },
                           {}, at120);
    REQUIRE (r.checkpoints.size() == 4);
    CHECK (r.checkpoints[0].second == State { "strings.sustain", "strings.con_sordino" });
    CHECK (r.checkpoints[1].second == State { "strings.sustain", "strings.con_sordino", "strings.tremolo_colour" });
    CHECK (r.checkpoints[2].second == State { "strings.pizzicato", "strings.con_sordino", "strings.tremolo_colour" });
    CHECK (r.checkpoints[3].second == State { "strings.pizzicato", "strings.tremolo_colour" });

    // Note 2 only adds tremolo: one CC 69 on, nothing re-sent for sordino.
    const auto cc = only (r.events, 0xb0);
    const auto around = [&cc] (double beat)
    {
        std::vector<EventOut> out;
        std::copy_if (cc.begin(), cc.end(), std::back_inserter (out), [beat] (const EventOut& e) { return std::abs (e.beat - beat) < 0.01; });
        return out;
    };
    const auto second = around (1.0);
    REQUIRE (second.size() == 1);
    CHECK (second[0].data1 == 69);
    CHECK (second[0].data2 == 127);
    // Note 4 ends sordino (its off) and leaves tremolo alone.
    const auto fourth = around (3.0);
    REQUIRE (fourth.size() == 1);
    CHECK (fourth[0].data1 == 68);
    CHECK (fourth[0].data2 == 0);
    // A technique asked for as a colour is ignored as a colour.
    const auto wrong = render (map, { note (0, 1, 60, "", std::vector<std::string> { "strings.pizzicato" }) }, {}, at120);
    CHECK (wrong.checkpoints.front().second.empty());
}

TEST_CASE ("ART-04b: offs go before ons at the same beat", "[articulation]")
{
    auto map = strings();
    for (auto& a : map.articulations)
        if (a.id == "strings.sustain")
            a.off = { { Step::Kind::cc, 33, 0 } };
    const auto r = render (map, { note (0, 1, 60, "strings.sustain"), note (1, 2, 62, "strings.pizzicato") }, {}, at120);
    const auto cc = only (r.events, 0xb0);
    const auto offIt = std::find_if (cc.begin(), cc.end(), [] (const EventOut& e) { return e.data1 == 33; });
    const auto onIt = std::find_if (cc.begin(), cc.end(), [] (const EventOut& e) { return e.data1 == 32 && e.data2 == 40; });
    REQUIRE (offIt != cc.end());
    REQUIRE (onIt != cc.end());
    CHECK (offIt < onIt);
}

TEST_CASE ("ART-05: a channel technique plays the note there and its note-off follows it", "[articulation]")
{
    const auto r = render (strings(), { note (0, 2, 60, "strings.pizzicato"), note (1, 3, 62, "strings.sustain") }, {}, at120);
    const auto on60 = std::find_if (r.events.begin(), r.events.end(), [] (const EventOut& e) { return isNoteOn (e, 60); });
    const auto off60 = std::find_if (r.events.begin(), r.events.end(), [] (const EventOut& e) { return (e.status & 0xf0) == 0x80 && e.data1 == 60; });
    REQUIRE (on60 != r.events.end());
    REQUIRE (off60 != r.events.end());
    CHECK ((on60->status & 0x0f) == 1);    // channel 2
    CHECK ((off60->status & 0x0f) == 1);   // stays on channel 2 though sustain (channel 1) started meanwhile
    CHECK (on60->data2 == 51);             // velocity 0.8 x 0.5
    const auto on62 = std::find_if (r.events.begin(), r.events.end(), [] (const EventOut& e) { return isNoteOn (e, 62); });
    REQUIRE (on62 != r.events.end());
    CHECK ((on62->status & 0x0f) == 0);
}

TEST_CASE ("ART-06: transposing notes leaves the switches and states alone", "[articulation]")
{
    const auto map = strings();
    const std::vector<NoteIn> notes { note (0, 1, 60, "strings.legato"), note (1, 2, 62, "strings.pizzicato") };
    auto up = notes;
    for (auto& n : up)
        n.key += 12;
    const auto a = render (map, notes, {}, at120);
    const auto b = render (map, up, {}, at120);
    CHECK (a.checkpoints == b.checkpoints);
    const auto sa = only (a.events, 0xb0), sb = only (b.events, 0xb0);
    REQUIRE (sa.size() == sb.size());
    for (size_t i = 0; i < sa.size(); ++i)
        CHECK ((sa[i].data1 == sb[i].data1 && sa[i].data2 == sb[i].data2 && sa[i].beat == Approx (sb[i].beat)));
    // The key switch (C-1 = key 0) is not transposed.
    CHECK (std::any_of (b.events.begin(), b.events.end(), [] (const EventOut& e) { return isNoteOn (e, 0); }));
    CHECK (std::none_of (b.events.begin(), b.events.end(), [] (const EventOut& e) { return isNoteOn (e, 12); }));
}

TEST_CASE ("ART-07: a missing articulation falls back, and warns once when nothing fits", "[articulation]")
{
    auto other = strings();
    other.articulations.erase (other.articulations.begin());   // a library without legato
    // The map's own entry says legato falls back to sustain, but that entry is gone with legato,
    // so the learnt fallbacks (from maps used before) carry it.
    const std::map<std::string, std::string> learnt { { "strings.legato", "strings.sustain" } };
    const auto r = render (other, { note (0, 1, 60, "strings.legato") }, learnt, at120);
    CHECK (r.warnings.empty());
    REQUIRE (r.checkpoints.size() == 1);
    CHECK (r.checkpoints[0].second == State { "strings.sustain" });

    const auto lost = render (other, { note (0, 1, 60, "strings.spiccato"), note (1, 2, 62, "strings.spiccato") }, learnt, at120);
    REQUIRE (lost.warnings.size() == 1);
    CHECK (lost.warnings[0].find ("strings.spiccato") != std::string::npos);
    CHECK (std::count_if (lost.events.begin(), lost.events.end(), [] (const EventOut& e) { return (e.status & 0xf0) == 0x90; }) == 2);
}

TEST_CASE ("P2-3 Articulation PDC negative-delay lookahead computes exact bar-1 pre-roll and preserves relative legato vs staccato alignment",
           "[p2-3][articulation]")
{
    const auto map = strings();   // strings.legato = -75 ms, strings.pizzicato = 0 ms
    CHECK (maxNegativeLookaheadMs (map) == Approx (75.0));

    // Note after beat 1 (500 ms at 120 BPM) has plenty of headroom -> 0 ms pre-roll required
    CHECK (requiredPreRollMs (map, { note (1.0, 2.0, 60, "strings.legato") }, {}, at120) == Approx (0.0));

    // Bar-1 beat-0 legato note (-75 ms) requires 75 ms pre-roll so beat-0 legato and beat-0 pizzicato stay 75 ms apart!
    const std::vector<NoteIn> bar1 { note (0.0, 1.0, 60, "strings.legato"), note (0.0, 0.5, 64, "strings.pizzicato") };
    const double preRoll = requiredPreRollMs (map, bar1, {}, at120);
    CHECK (preRoll == Approx (75.0).margin (0.5));

    const auto r = render (map, bar1, {}, at120, preRoll);
    const auto onLegato = std::find_if (r.events.begin(), r.events.end(), [] (const EventOut& e) { return isNoteOn (e, 60); });
    const auto onPizz = std::find_if (r.events.begin(), r.events.end(), [] (const EventOut& e) { return isNoteOn (e, 64); });
    REQUIRE (onLegato != r.events.end());
    REQUIRE (onPizz != r.events.end());
    // At 120 BPM (2 beats/sec), 75 ms == 0.15 beats. Legato fires 0.15 beats BEFORE pizzicato even at bar 1!
    CHECK ((onPizz->beat - onLegato->beat) == Approx (0.15).margin (0.005));
}
