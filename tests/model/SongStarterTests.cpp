#include <catch2/catch_test_macros.hpp>

#include <ms/model/SongStarter.h>

#include <algorithm>
#include <cmath>

using namespace ms::model;

TEST_CASE ("SongStarter generates deterministic, musically valid multi-part packs across all 8 styles", "[starter][model]")
{
    const scale::SongKey keys[] {
        { 0, scale::Mode::major },    // C major
        { 9, scale::Mode::minor },    // A minor
        { 2, scale::Mode::dorian },   // D Dorian
        { 7, scale::Mode::mixolydian }
    };

    for (const auto& info : rhythm::allStyles())
    {
        for (const auto key : keys)
        {
            starter::Spec spec;
            spec.style = info.style;
            spec.key = key;
            spec.bars = 4;
            spec.energy = 0.65;
            spec.density = 0.60;
            spec.syncopation = 0.40;
            spec.complexity = 0.55;
            spec.humanize = 0.25;
            spec.includeMelody = true;
            spec.seed = 42;

            const auto a = starter::generate (spec);
            const auto b = starter::generate (spec);

            REQUIRE (a.bars == 4);
            REQUIRE (a.bpm == info.defaultBpm);
            REQUIRE (a.chords == b.chords);
            REQUIRE (a.drums.totalHits() == b.drums.totalHits());
            for (const auto& [voice, aSteps] : a.drums.grid.rows)
            {
                const auto* bSteps = b.drums.stepsFor (voice);
                REQUIRE (bSteps != nullptr);
                REQUIRE (*bSteps == aSteps);
            }
            REQUIRE (a.bassNotes == b.bassNotes);
            REQUIRE (a.compNotes == b.compNotes);
            REQUIRE (a.melodyNotes == b.melodyNotes);

            REQUIRE (! a.progressionName.empty());
            REQUIRE (! a.progressionNumerals.empty());
            REQUIRE (a.chords.size() == 4);
            REQUIRE (a.drums.totalHits() > 8);
            REQUIRE (! a.bassNotes.empty());
            REQUIRE (! a.compNotes.empty());
            REQUIRE (! a.melodyNotes.empty());

            // Chords fill [0, 16) cleanly without overlap
            double cursor = 0.0;
            for (const auto& c : a.chords)
            {
                REQUIRE (std::abs (c.beat - cursor) < 1e-6);
                REQUIRE (c.lengthBeats > 0.0);
                cursor += c.lengthBeats;
            }
            REQUIRE (std::abs (cursor - 16.0) < 1e-6);

            // Bass stays in bass register, inside [0, 16), and non-overlapping
            for (size_t i = 0; i < a.bassNotes.size(); ++i)
            {
                const auto& n = a.bassNotes[i];
                REQUIRE (n.key >= 28);
                REQUIRE (n.key <= 56);
                REQUIRE (n.startBeat >= 0.0);
                REQUIRE (n.startBeat + n.lengthBeats <= 16.0 + 1e-6);
                if (i + 1 < a.bassNotes.size())
                    REQUIRE (n.startBeat + n.lengthBeats <= a.bassNotes[i + 1].startBeat + 1e-6);
            }

            // Melody stays in-key, in vocal/lead register [60..84], and non-overlapping
            for (size_t i = 0; i < a.melodyNotes.size(); ++i)
            {
                const auto& n = a.melodyNotes[i];
                REQUIRE (n.key >= 60);
                REQUIRE (n.key <= 84);
                REQUIRE (scale::inKey (n.key, key));
                REQUIRE (n.startBeat >= 0.0);
                REQUIRE (n.startBeat + n.lengthBeats <= 16.0 + 1e-6);
                if (i + 1 < a.melodyNotes.size())
                    REQUIRE (n.startBeat + n.lengthBeats <= a.melodyNotes[i + 1].startBeat + 1e-6);
            }
        }
    }
}

TEST_CASE ("SongStarter supports Keys, Guitar strum, Pad comp modes and bar lengths 1/2/4/8", "[starter][model]")
{
    for (int bars : { 1, 2, 4, 8 })
    {
        for (auto mode : { starter::CompInstrument::keys, starter::CompInstrument::guitar, starter::CompInstrument::pad })
        {
            starter::Spec spec;
            spec.style = rhythm::Style::popRock;
            spec.key = { 7, scale::Mode::major }; // G major
            spec.bars = bars;
            spec.compInstrument = mode;
            spec.includeMelody = false;
            spec.seed = 7;

            const auto pack = starter::generate (spec);
            const double totalBeats = bars * 4.0;
            REQUIRE (pack.bars == bars);
            REQUIRE (pack.drums.steps == bars * 16);
            REQUIRE (pack.melodyNotes.empty());
            REQUIRE (! pack.compNotes.empty());

            for (const auto& n : pack.compNotes)
            {
                REQUIRE (n.key >= 0);
                REQUIRE (n.key <= 127);
                REQUIRE (n.startBeat >= 0.0);
                REQUIRE (n.startBeat + n.lengthBeats <= totalBeats + 1e-6);
            }

            if (mode == starter::CompInstrument::guitar)
            {
                // Guitar strum offsets individual strings by a few milliseconds (> 0 fractional beats)
                bool hasStagger = false;
                for (size_t i = 1; i < pack.compNotes.size(); ++i)
                {
                    const double dt = std::abs (pack.compNotes[i].startBeat - pack.compNotes[i - 1].startBeat);
                    if (dt > 1e-4 && dt < 0.15)
                    {
                        hasStagger = true;
                        break;
                    }
                }
                REQUIRE (hasStagger);
            }
        }
    }
}

TEST_CASE ("SongStarter applyToProject respects per-part locks, reuses instruments, and follows locked chords", "[starter][model]")
{
    Project song;
    const Id patId = song.addPattern ("Pattern 1");
    REQUIRE (patId != invalidId);

    // First apply: creates starter kit + Bass + Keys + Melody
    starter::Spec firstSpec;
    firstSpec.style = rhythm::Style::rnb;
    firstSpec.key = { 5, scale::Mode::major }; // F major
    firstSpec.bars = 4;
    firstSpec.compInstrument = starter::CompInstrument::keys;
    firstSpec.includeMelody = true;
    firstSpec.seed = 11;

    const auto firstPack = starter::generate (firstSpec);
    const auto res1 = starter::applyToProject (song, patId, firstPack);

    REQUIRE (res1.chordsWritten == 4);
    REQUIRE (res1.drumStepsWritten > 8);
    REQUIRE (res1.bassNotesWritten > 0);
    REQUIRE (res1.compNotesWritten > 0);
    REQUIRE (res1.melodyNotesWritten > 0);
    REQUIRE (song.info[SongField::key] == "F");
    REQUIRE (song.bpm == firstPack.bpm);
    REQUIRE (song.chords.size() == 4);

    const size_t instCountAfterFirst = song.instruments.size();
    const auto savedChords = song.chords;
    const auto savedBassNotes = song.findPattern (patId)->notes.at (res1.bassInstrument);

    // Second apply: lock Chords and Bass, regenerate Drums, Comp, Melody with a new seed
    starter::Spec secondSpec = firstSpec;
    secondSpec.seed = 99;
    secondSpec.style = rhythm::Style::funk;

    starter::PartLocks locks;
    locks.chords = true;
    locks.bass = true;

    const auto lockedPack = starter::generateForProject (song, secondSpec, locks);
    REQUIRE (lockedPack.progressionName == "Locked progression");
    REQUIRE (lockedPack.chords.size() == savedChords.size());
    for (size_t i = 0; i < savedChords.size(); ++i)
        REQUIRE (lockedPack.chords[i].sameChord (savedChords[i]));

    starter::ApplyOptions applyOpt;
    applyOpt.locks = locks;
    const auto res2 = starter::applyToProject (song, patId, lockedPack, applyOpt);

    REQUIRE (res2.chordsWritten == 0);
    REQUIRE (res2.bassNotesWritten == 0);
    REQUIRE (res2.drumStepsWritten > 0);
    REQUIRE (res2.compNotesWritten > 0);
    REQUIRE (res2.melodyNotesWritten > 0);

    // Existing melodic/comp instruments reused cleanly (no duplicate Keys/Melody)
    REQUIRE (res2.compInstrument == res1.compInstrument);
    REQUIRE (res2.melodyInstrument == res1.melodyInstrument);

    // Locked Chords and Bass are preserved verbatim
    REQUIRE (song.chords == savedChords);
    REQUIRE (song.findPattern (patId)->notes.at (res1.bassInstrument) == savedBassNotes);

    // Re-applying the same style adds zero new instruments
    const size_t instCountBeforeThird = song.instruments.size();
    const auto res3 = starter::applyToProject (song, patId, lockedPack, applyOpt);
    REQUIRE (res3.instrumentsAdded == 0);
    REQUIRE (song.instruments.size() == instCountBeforeThird);
}

TEST_CASE ("SongStarter makeAuditionCopy builds isolated playback clip without mutating source song", "[starter][model]")
{
    Project source;
    (void) source.addPattern ("Pattern 1");
    const auto snapshotChords = source.chords;
    const auto snapshotTracks = source.tracks;

    starter::Spec spec;
    spec.style = rhythm::Style::lofiChill;
    spec.key = { 2, scale::Mode::minor }; // D minor
    spec.bars = 2;
    spec.compInstrument = starter::CompInstrument::guitar;
    spec.includeMelody = true;
    spec.seed = 21;

    const auto pack = starter::generate (spec);
    Project audition = source;
    const double auditionBeats = starter::makeAuditionCopy (audition, pack, {}, 3);

    REQUIRE (std::abs (auditionBeats - 24.0) < 1e-6);
    REQUIRE (audition.tracks.size() == 1);
    REQUIRE (audition.tracks.front().clips.size() == 1);
    REQUIRE (std::abs (audition.tracks.front().clips.front().lengthBeats - 24.0) < 1e-6);
    REQUIRE (audition.chords.size() == pack.chords.size());

    // Source song completely untouched
    REQUIRE (source.chords == snapshotChords);
    REQUIRE (source.tracks == snapshotTracks);
}

TEST_CASE ("SongStarter buildArrangement expands into multi-section songs across all 3 forms with markers, drop-outs and fills (ADR-0134)", "[starter][model]")
{
    for (auto form : { starter::ArrangementForm::popStandard,
                       starter::ArrangementForm::clubBuild,
                       starter::ArrangementForm::compactSketch })
    {
        Project song;
        starter::Spec spec;
        spec.style = rhythm::Style::popRock;
        spec.key = { 4, scale::Mode::minor }; // E minor
        spec.bars = 4;
        spec.energy = 0.60;
        spec.density = 0.55;
        spec.compInstrument = starter::CompInstrument::guitar;
        spec.includeMelody = true;
        spec.seed = 5;

        starter::ArrangementOptions opt;
        opt.form = form;
        opt.startBeat = 0.0;

        const auto res = starter::buildArrangement (song, spec, opt);
        const auto& tpl = starter::arrangementTemplate (form);
        const int expectedBars = starter::arrangementTotalBars (form);

        REQUIRE (res.sectionsBuilt == static_cast<int> (tpl.size()));
        REQUIRE (res.markersAdded == static_cast<int> (tpl.size()));
        REQUIRE (res.tracksCreated == 4); // Drums, Bass, Guitar, Melody
        REQUIRE (res.clipsPlaced > res.sectionsBuilt * 2);
        REQUIRE (res.chordsWritten >= res.sectionsBuilt * 4);
        REQUIRE (std::abs (res.endBeat - expectedBars * 4.0) < 1e-6);
        REQUIRE (song.chordLaneShown);
        REQUIRE (song.markers.size() == tpl.size());
        REQUIRE (song.tracks.size() == 4);

        // Verify section markers land on exact cumulative bar boundaries
        double beat = 0.0;
        for (size_t i = 0; i < tpl.size(); ++i)
        {
            REQUIRE (std::abs (song.markers[i].beat - beat) < 1e-6);
            REQUIRE (song.markers[i].name == tpl[i].name);
            beat += tpl[i].bars * 4.0;
        }

        // Verify drop-out discipline: Intro has no bass clip on Pop/Club/Compact, while Chorus/Drop has bass
        const auto& bassTrack = song.tracks[1];
        bool hasBassAtZero = false;
        for (const auto& clip : bassTrack.clips)
            if (clip.startBeat < 1.0)
                hasBassAtZero = true;
        REQUIRE_FALSE (hasBassAtZero);
        REQUIRE (! bassTrack.clips.empty());
    }
}

TEST_CASE ("SongStarter buildArrangement respects includeMelody=false, startBeat offset, and locked chords (ADR-0134)", "[starter][model]")
{
    Project song;
    // Place a 4-bar locked chord progression on the song
    const scale::SongKey key { 0, scale::Mode::major };
    (void) harmony::placeChord (song, harmony::diatonic (0, 3), 0.0, 4.0);
    (void) harmony::placeChord (song, harmony::diatonic (3, 3), 4.0, 4.0);
    (void) harmony::placeChord (song, harmony::diatonic (4, 3), 8.0, 4.0);
    (void) harmony::placeChord (song, harmony::diatonic (0, 3), 12.0, 4.0);
    const auto lockedSnapshot = song.chords;

    starter::Spec spec;
    spec.style = rhythm::Style::house;
    spec.key = key;
    spec.bars = 4;
    spec.compInstrument = starter::CompInstrument::keys;
    spec.includeMelody = false;
    spec.seed = 12;

    starter::ArrangementOptions opt;
    opt.form = starter::ArrangementForm::compactSketch;
    opt.startBeat = 16.0;
    opt.apply.locks.chords = true;

    const auto res = starter::buildArrangement (song, spec, opt);
    REQUIRE (res.tracksCreated == 3); // Drums, Bass, Keys (no Melody track)
    REQUIRE (res.chordsWritten == 0); // Locked chords untouched
    REQUIRE (song.chords == lockedSnapshot);
    REQUIRE (std::abs (res.startBeat - 16.0) < 1e-6);
    REQUIRE (std::abs (res.endBeat - (16.0 + 24.0 * 4.0)) < 1e-6);
    REQUIRE (song.markers.front().beat == 16.0);
}
