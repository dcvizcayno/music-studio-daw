#include <ms/model/TrackGroups.h>
#include <ms/model/Arrangements.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    /** Three drum mics with takes at the same time, and a vocal. */
    struct Kit
    {
        Project p;
        Id kick = invalidId, snare = invalidId, overheads = invalidId, vocal = invalidId;

        Kit()
        {
            p.tracks.clear();
            for (auto* id : { &kick, &snare, &overheads, &vocal })
            {
                *id = p.addTrack (id == &kick ? "Kick in" : id == &snare ? "Snare top" : id == &overheads ? "Overheads" : "Vocal");
                (void) routing::giveTrackChannel (p, *id);
                (void) p.addAudioClip (*id, "take.wav", 0.0, 16.0);
            }
            (void) p.addAudioClip (vocal, "vocal2.wav", 20.0, 4.0);
        }
    };
}

TEST_CASE ("Ctrl+G sums, links and folds the tracks (ADR-0090)", "[groups]")
{
    Kit kit;
    auto& p = kit.p;
    groups::Options o;
    o.name = "Drums";
    const auto g = groups::create (p, { kit.kick, kit.snare, kit.overheads }, o);
    REQUIRE (g != invalidId);
    const auto* group = groups::find (p, g);
    REQUIRE (group != nullptr);

    // Sum: every member's channel plays into the new "Drums" bus.
    REQUIRE (group->bus > 0);
    CHECK (p.mixer[static_cast<size_t> (group->bus)].name == "Drums");
    for (const auto id : { kit.kick, kit.snare, kit.overheads })
        CHECK (p.mixer[static_cast<size_t> (p.findTrack (id)->mixerChannel)].output == group->bus);
    CHECK (p.mixer[static_cast<size_t> (p.findTrack (kit.vocal)->mixerChannel)].output == 0);

    // Fold: a folder named after the group, where the first member was, holding them in order.
    const auto* folder = p.findTrack (group->folder);
    REQUIRE (folder != nullptr);
    CHECK (folder->kind == TrackKind::folder);
    CHECK (p.trackIndex (group->folder) == 0);
    CHECK (p.tracks[1].id == kit.kick);
    CHECK (p.tracks[2].id == kit.snare);
    CHECK (p.tracks[3].id == kit.overheads);
    for (const auto id : { kit.kick, kit.snare, kit.overheads })
        CHECK (p.findTrack (id)->folder == group->folder);

    CHECK (groups::members (p, g) == std::vector<Id> { kit.kick, kit.snare, kit.overheads });
    CHECK (groups::groupOf (p, kit.vocal) == invalidId);
}

TEST_CASE ("A group needs two tracks; buses and folders stay out (ADR-0090)", "[groups]")
{
    Kit kit;
    CHECK (groups::create (kit.p, { kit.kick }, {}) == invalidId);
    const auto bus = kit.p.addTrack ("Bus", TrackKind::bus);
    CHECK (groups::create (kit.p, { kit.kick, bus }, {}) == invalidId);
    groups::Options plain;
    plain.sum = plain.fold = false;
    const auto g = groups::create (kit.p, { kit.kick, kit.snare }, plain);
    REQUIRE (g != invalidId);
    CHECK (groups::find (kit.p, g)->bus == -1);
    CHECK (groups::find (kit.p, g)->folder == invalidId);
    CHECK (groups::find (kit.p, g)->name == "Group 1");
}

TEST_CASE ("Linked controls move mute, solo, arm and volume with offsets (ADR-0090)", "[groups]")
{
    Kit kit;
    auto& p = kit.p;
    groups::Options o;
    o.sum = o.fold = false;
    (void) groups::create (p, { kit.kick, kit.snare }, o);
    p.findTrack (kit.kick)->muted = true;
    groups::copyFlags (p, kit.kick);
    CHECK (p.findTrack (kit.snare)->muted);
    CHECK_FALSE (p.findTrack (kit.vocal)->muted);

    const auto kickCh = p.findTrack (kit.kick)->mixerChannel;
    const auto snareCh = p.findTrack (kit.snare)->mixerChannel;
    p.mixer[static_cast<size_t> (snareCh)].volume = 0.5f;
    const auto vocalBefore = p.mixer[static_cast<size_t> (p.findTrack (kit.vocal)->mixerChannel)].volume;
    const auto old = p.mixer[static_cast<size_t> (kickCh)].volume;
    p.mixer[static_cast<size_t> (kickCh)].volume = old * 0.5f;
    CHECK (groups::moveLinkedVolume (p, kickCh, old, old * 0.5f) == 1);
    CHECK_THAT (p.mixer[static_cast<size_t> (snareCh)].volume, WithinAbs (0.25, 1e-6));   // -6 dB, as the kick
    CHECK (p.mixer[static_cast<size_t> (p.findTrack (kit.vocal)->mixerChannel)].volume == vocalBefore);   // not in the group

    groups::find (p, groups::groupOf (p, kit.kick))->linkControls = false;
    CHECK (groups::moveLinkedVolume (p, kickCh, 1.0f, 0.5f) == 0);
    CHECK (groups::linkedTracks (p, kit.kick).empty());
}

TEST_CASE ("A linked fader pulled to -inf and back restores the group's balance", "[groups]")
{
    // Audit M8: once a linked fader reached -inf the others followed, but moving it back up did
    // nothing (the ratio from zero is undefined), so the group stayed silent.
    Kit kit;
    auto& p = kit.p;
    groups::Options o;
    o.sum = o.fold = false;
    (void) groups::create (p, { kit.kick, kit.snare }, o);
    const auto kickCh = p.findTrack (kit.kick)->mixerChannel;
    const auto snareCh = p.findTrack (kit.snare)->mixerChannel;
    auto& kick = p.mixer[static_cast<size_t> (kickCh)].volume;
    auto& snare = p.mixer[static_cast<size_t> (snareCh)].volume;
    kick = 1.0f;
    snare = 0.5f;

    kick = 0.0f;
    CHECK (groups::moveLinkedVolume (p, kickCh, 1.0f, 0.0f) == 1);
    CHECK (snare == 0.0f);

    kick = 0.8f;
    CHECK (groups::moveLinkedVolume (p, kickCh, 0.0f, 0.8f) == 1);
    CHECK_THAT (snare, WithinAbs (0.4, 1e-6));   // half the kick, as before

    // Bringing back the other member works the same way.
    kick = 0.0f;
    (void) groups::moveLinkedVolume (p, kickCh, 0.8f, 0.0f);
    snare = 0.25f;
    CHECK (groups::moveLinkedVolume (p, snareCh, 0.0f, 0.25f) == 1);
    CHECK_THAT (kick, WithinAbs (0.5, 1e-6));

    // The fader's top is 1.25; a member already there stays there.
    CHECK (groups::moveLinkedVolume (p, snareCh, 0.25f, 1.0f) == 1);
    CHECK_THAT (kick, WithinAbs (1.25, 1e-6));
}

TEST_CASE ("Linked edits take the overlapping clips of the other tracks (ADR-0090)", "[groups]")
{
    Kit kit;
    auto& p = kit.p;
    groups::Options o;
    o.sum = o.fold = false;
    (void) groups::create (p, { kit.kick, kit.snare, kit.overheads }, o);
    const auto kickClip = p.findTrack (kit.kick)->clips[0].id;
    const auto linked = arrangements::withGroups (p, { kickClip });
    CHECK (linked.size() == 3);   // the three drum takes; the vocal is not in the group
    CHECK (std::find (linked.begin(), linked.end(), p.findTrack (kit.snare)->clips[0].id) != linked.end());

    groups::find (p, groups::groupOf (p, kit.kick))->linkEdits = false;
    CHECK (arrangements::withGroups (p, { kickClip }).size() == 1);
}

TEST_CASE ("Ungroup removes the folder and, when asked, the bus (ADR-0090)", "[groups]")
{
    Kit kit;
    auto& p = kit.p;
    const auto mixerBefore = p.mixer.size();
    const auto g = groups::create (p, { kit.kick, kit.snare }, {});
    REQUIRE (p.mixer.size() == mixerBefore + 1);
    REQUIRE (groups::ungroup (p, g, true));
    CHECK (p.trackGroups.empty());
    CHECK (p.mixer.size() == mixerBefore);
    CHECK (p.findTrack (kit.kick)->group == invalidId);
    CHECK (p.findTrack (kit.kick)->folder == invalidId);
    CHECK (p.mixer[static_cast<size_t> (p.findTrack (kit.kick)->mixerChannel)].output == 0);
    CHECK (std::none_of (p.tracks.begin(), p.tracks.end(), [] (const Track& t) { return t.kind == TrackKind::folder; }));

    // Keeping the bus leaves it as a plain bus the tracks still play into.
    const auto g2 = groups::create (p, { kit.kick, kit.snare }, {});
    const auto bus = groups::find (p, g2)->bus;
    REQUIRE (groups::ungroup (p, g2, false));
    CHECK (p.mixer[static_cast<size_t> (p.findTrack (kit.kick)->mixerChannel)].output == bus);
}

TEST_CASE ("Removing a track dissolves a group left with one (ADR-0090)", "[groups]")
{
    Kit kit;
    auto& p = kit.p;
    groups::Options o;
    o.sum = o.fold = false;
    (void) groups::create (p, { kit.kick, kit.snare }, o);
    (void) routing::removeTrack (p, kit.snare);
    CHECK (p.trackGroups.empty());
    CHECK (p.findTrack (kit.kick)->group == invalidId);

    // A group bus that is moved keeps the group pointing at it.
    Kit other;
    const auto g = groups::create (other.p, { other.kick, other.snare }, {});
    const auto bus = groups::find (other.p, g)->bus;
    REQUIRE (routing::moveChannel (other.p, bus, 1));
    CHECK (groups::find (other.p, g)->bus == 1);
}

TEST_CASE ("Linked edits name the tracks a cut reaches (ADR-0090)", "[groups]")
{
    Kit kit;
    groups::Options o;
    o.sum = o.fold = false;
    (void) groups::create (kit.p, { kit.kick, kit.snare }, o);
    CHECK (groups::linkedEditTracks (kit.p, kit.kick) == std::vector<Id> { kit.kick, kit.snare });
    CHECK (groups::linkedEditTracks (kit.p, kit.vocal) == std::vector<Id> { kit.vocal });
    groups::find (kit.p, groups::groupOf (kit.p, kit.kick))->linkEdits = false;
    CHECK (groups::linkedEditTracks (kit.p, kit.kick) == std::vector<Id> { kit.kick });
}
