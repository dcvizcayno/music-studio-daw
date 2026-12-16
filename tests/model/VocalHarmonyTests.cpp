#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/model/VocalHarmony.h>

using namespace ms::model;
using namespace ms::model::vocalHarmony;

namespace
{
    Project makeProjectWithKey (const std::string& key, double bpm = 120.0)
    {
        Project p;
        p.bpm = bpm;
        p.info[SongField::key] = key;
        return p;
    }

    void addChord (Project& p, double beat, double len, int degree)
    {
        ChordSymbol cs;
        cs.id = p.newId();
        cs.beat = beat;
        cs.lengthBeats = len;
        cs.degree = degree;
        p.chords.push_back (cs);
    }
}

TEST_CASE ("F03 Harmony Builder - C major E4 held over C then Am yields G4 then A4", "[f03][harmony][model]")
{
    // Brief acceptance test: C major, E4 held over C then Am in next-higher-chord-tone mode -> G4 then A4.
    auto proj = makeProjectWithKey ("C", 120.0);
    addChord (proj, 0.0, 2.0, 0); // C major {C, E, G}
    addChord (proj, 2.0, 2.0, 5); // A minor {A, C, E}

    LeadNoteInput e4;
    e4.id = 1;
    e4.startSec = 0.0;
    e4.endSec = 2.0; // 4 beats at 120 BPM (held across beat 2.0 chord change)
    e4.midi = 64.0f; // E4
    e4.confidence = 0.95f;
    e4.isVoiced = true;

    BuilderConfig cfg;
    cfg.followSongKey = true;
    VoiceSpec v;
    v.name = "Next Higher";
    v.enabled = true;
    v.mode = Mode::chordFollow;
    v.step = 1;
    v.timingVariationMs = 0.0f;
    cfg.voices = { v };

    const auto plan = buildHarmonyPlan (proj, 0.0, 0.0, { e4 }, cfg);
    REQUIRE (plan.resolvedKey.has_value());
    CHECK (plan.resolvedKey->tonic == 0);
    CHECK (plan.resolvedKey->mode == scale::Mode::major);
    CHECK (plan.summaryFallback == FallbackKind::none);
    CHECK (plan.fallbackBanner.empty());

    REQUIRE (plan.voices.size() == 1);
    REQUIRE (plan.voices[0].notes.size() == 2);

    // Segment 1 (over C): E4 (64) -> G4 (67)
    CHECK (plan.voices[0].notes[0].startBeat == Catch::Approx (0.0));
    CHECK (plan.voices[0].notes[0].endBeat == Catch::Approx (2.0));
    CHECK (plan.voices[0].notes[0].targetMidi == 67);
    CHECK (plan.voices[0].notes[0].shiftCents == Catch::Approx (300.0f));

    // Segment 2 (over Am): E4 (64) -> A4 (69)
    CHECK (plan.voices[0].notes[1].startBeat == Catch::Approx (2.0));
    CHECK (plan.voices[0].notes[1].endBeat == Catch::Approx (4.0));
    CHECK (plan.voices[0].notes[1].targetMidi == 69);
    CHECK (plan.voices[0].notes[1].shiftCents == Catch::Approx (500.0f));
}

TEST_CASE ("F03 Harmony Builder - F# minor and mode-only change C major to C minor", "[f03][harmony][model]")
{
    LeadNoteInput c4;
    c4.id = 10;
    c4.startSec = 0.0;
    c4.endSec = 1.0;
    c4.midi = 60.0f; // C4
    c4.confidence = 0.92f;
    c4.isVoiced = true;

    BuilderConfig cfg;
    cfg.followSongKey = true;
    VoiceSpec v;
    v.enabled = true;
    v.mode = Mode::scaleFollow;
    v.step = 2; // diatonic 3rd above
    v.timingVariationMs = 0.0f;
    cfg.voices = { v };

    // C major: C4 + 2 scale steps = E4 (64)
    auto pMaj = makeProjectWithKey ("C", 120.0);
    const auto planMaj = buildHarmonyPlan (pMaj, 0.0, 0.0, { c4 }, cfg);
    REQUIRE (planMaj.voices.size() == 1);
    REQUIRE (planMaj.voices[0].notes.size() == 1);
    CHECK (planMaj.voices[0].notes[0].targetMidi == 64);

    // Mode-only change: C minor -> C4 + 2 scale steps = Eb4 (63)
    auto pMin = makeProjectWithKey ("Cm", 120.0);
    const auto planMin = buildHarmonyPlan (pMin, 0.0, 0.0, { c4 }, cfg);
    REQUIRE (planMin.voices.size() == 1);
    REQUIRE (planMin.voices[0].notes.size() == 1);
    CHECK (planMin.voices[0].notes[0].targetMidi == 63);

    // F# minor: F#4 (66) + 2 scale steps = A4 (69)
    auto pFsm = makeProjectWithKey ("F#m", 120.0);
    LeadNoteInput fs4 = c4;
    fs4.midi = 66.0f; // F#4
    const auto planFsm = buildHarmonyPlan (pFsm, 0.0, 0.0, { fs4 }, cfg);
    REQUIRE (planFsm.resolvedKey.has_value());
    CHECK (planFsm.resolvedKey->tonic == 6);
    CHECK (planFsm.resolvedKey->mode == scale::Mode::minor);
    REQUIRE (planFsm.voices.size() == 1);
    REQUIRE (planFsm.voices[0].notes.size() == 1);
    CHECK (planFsm.voices[0].notes[0].targetMidi == 69); // A4 (minor 3rd above F#4)
}

TEST_CASE ("F03 Harmony Builder - missing key never invents C major and reports explicit fallback", "[f03][harmony][model]")
{
    auto proj = makeProjectWithKey ("", 120.0); // No Song Info key, no chords
    LeadNoteInput db4;
    db4.id = 2;
    db4.startSec = 0.0;
    db4.endSec = 1.0;
    db4.midi = 61.0f; // Db4
    db4.confidence = 0.9f;
    db4.isVoiced = true;

    BuilderConfig cfg;
    cfg.followSongKey = true;
    VoiceSpec v;
    v.enabled = true;
    v.mode = Mode::chordFollow;
    v.step = 1;
    v.timingVariationMs = 0.0f;
    cfg.voices = { v };

    const auto plan = buildHarmonyPlan (proj, 0.0, 0.0, { db4 }, cfg);
    CHECK_FALSE (plan.resolvedKey.has_value());
    CHECK (plan.summaryFallback == FallbackKind::missingKeyAndChordChromatic);
    CHECK_FALSE (plan.fallbackBanner.empty());
    CHECK (plan.keyDisplay.find ("Chromatic") != std::string::npos);

    // Explicit chromatic fallback (+4 st from Db4 = F4 (65)), never snapped into C major (E4/G4).
    REQUIRE (plan.voices.size() == 1);
    REQUIRE (plan.voices[0].notes.size() == 1);
    CHECK (plan.voices[0].notes[0].targetMidi == 65);
    CHECK (plan.voices[0].notes[0].fallbackUsed == FallbackKind::missingKeyAndChordChromatic);

    // Now assign Song Info key "D" but keep chord lane empty -> explicit fallback to Song Key scale!
    proj.info[SongField::key] = "D";
    LeadNoteInput d4 = db4;
    d4.midi = 62.0f; // D4
    const auto planScaleFallback = buildHarmonyPlan (proj, 0.0, 0.0, { d4 }, cfg);
    REQUIRE (planScaleFallback.resolvedKey.has_value());
    CHECK (planScaleFallback.summaryFallback == FallbackKind::missingChordUsingScale);
    CHECK_FALSE (planScaleFallback.fallbackBanner.empty());
    REQUIRE (planScaleFallback.voices.size() == 1);
    REQUIRE (planScaleFallback.voices[0].notes.size() == 1);
    CHECK (planScaleFallback.voices[0].notes[0].targetMidi == 66); // F#4 in D major
}

TEST_CASE ("F03 Harmony Builder - skips ambiguous pitch, sibilants, silence, and honors chorus-only range", "[f03][harmony][model]")
{
    auto proj = makeProjectWithKey ("C", 120.0);
    addChord (proj, 0.0, 8.0, 0); // C major

    std::vector<LeadNoteInput> notes;
    // Note 1: Verse (beats 0..2), valid voiced -> excluded when range = [4..8]
    notes.push_back ({ 1, 0.0, 1.0, 64.0f, 0.95f, -16.0f, true });
    // Note 2: Chorus (beats 4..5), ambiguous pitch (low confidence) -> skipped
    notes.push_back ({ 2, 2.0, 2.5, 64.0f, 0.25f, -18.0f, true });
    // Note 3: Chorus (beats 5..5.5), unvoiced 's' sibilant -> skipped
    notes.push_back ({ 3, 2.5, 2.75, 64.0f, 0.95f, -24.0f, false });
    // Note 4: Chorus (beats 5.5..6), silence (-65 dB) -> skipped
    notes.push_back ({ 4, 2.75, 3.0, 64.0f, 0.95f, -65.0f, true });
    // Note 5: Chorus (beats 6..8), clean voiced E4 -> harmonized!
    notes.push_back ({ 5, 3.0, 4.0, 64.0f, 0.94f, -14.0f, true });

    BuilderConfig cfg;
    cfg.followSongKey = true;
    cfg.rangeStartBeat = 4.0;
    cfg.rangeEndBeat = 8.0; // Chorus-only
    cfg.voices = defaultVoices();
    for (auto& v : cfg.voices)
        v.enabled = true;
    cfg.voices[1].muted = true; // Independently muted voice 2

    const auto plan = buildHarmonyPlan (proj, 0.0, 0.0, notes, cfg);
    CHECK (plan.skippedOutOfRangeCount == 1);
    CHECK (plan.skippedAmbiguousCount == 1);
    CHECK (plan.skippedUnvoicedCount == 2); // sibilant + silence
    REQUIRE (plan.voices.size() == 4);
    CHECK_FALSE (plan.voices[0].spec.muted);
    CHECK (plan.voices[1].spec.muted);
    for (const auto& vp : plan.voices)
    {
        REQUIRE (vp.notes.size() == 1);
        CHECK (vp.notes[0].sourceNoteId == 5);
        CHECK (vp.notes[0].startBeat >= 5.9);
        CHECK (vp.notes[0].endBeat <= 8.1);
    }

    // Determinism check: calling again with same humanizeSeed gives identical timing offsets
    const auto plan2 = buildHarmonyPlan (proj, 0.0, 0.0, notes, cfg);
    REQUIRE (plan2.voices.size() == 4);
    for (size_t i = 0; i < 4; ++i)
    {
        CHECK (plan.voices[i].notes[0].targetMidi == plan2.voices[i].notes[0].targetMidi);
        CHECK (plan.voices[i].notes[0].timingOffsetSec == Catch::Approx (plan2.voices[i].notes[0].timingOffsetSec));
    }
}

TEST_CASE ("VS-14 Eight-voice Harmony Builder - 8 independent voices, mute/solo/pan/formant/timing, chord-boundary follow", "[f03][harmony][model][vocalstudio]")
{
    CHECK (maxVoices == 8);
    CHECK (defaultVoices().size() == 4);

    const auto eight = defaultEightVoices();
    REQUIRE (eight.size() == 8);

    auto proj = makeProjectWithKey ("C", 120.0);
    addChord (proj, 0.0, 2.0, 0); // C major {C, E, G}
    addChord (proj, 2.0, 2.0, 5); // A minor {A, C, E}

    LeadNoteInput e4;
    e4.id = 42;
    e4.startSec = 0.0;
    e4.endSec = 2.0; // 4 beats at 120 BPM (splits at beat 2.0 chord boundary)
    e4.midi = 64.0f; // E4
    e4.confidence = 0.96f;
    e4.rmsDb = -16.0f;
    e4.isVoiced = true;

    BuilderConfig cfg;
    cfg.followSongKey = true;
    cfg.voices = eight;
    for (size_t i = 0; i < cfg.voices.size(); ++i)
    {
        cfg.voices[i].enabled = true;
        cfg.voices[i].timingVariationMs = 0.0f;
    }

    // Exercise VS-14 per-voice extensions across voices 5..8
    cfg.voices[4].mute = true;
    cfg.voices[5].solo = true;
    cfg.voices[5].pan = -0.8f;
    cfg.voices[6].formantSemitones = 2.5f;
    cfg.voices[7].timingOffsetMs = 18.0f;
    cfg.voices[7].pan = 0.9f;

    const auto plan = buildHarmonyPlan (proj, 0.0, 0.0, { e4 }, cfg);
    REQUIRE (plan.resolvedKey.has_value());
    CHECK (plan.summaryFallback == FallbackKind::none);
    REQUIRE (plan.voices.size() == 8);

    // Every chordFollow voice splits cleanly at beat 2.0; scaleFollow voices hold across 0..4 beats.
    for (size_t i = 0; i < 8; ++i)
    {
        INFO ("voice " << i << " (" << plan.voices[i].spec.name << ")");
        CHECK (plan.voices[i].voiceIndex == static_cast<int> (i));
        REQUIRE_FALSE (plan.voices[i].notes.empty());
        if (plan.voices[i].spec.mode == Mode::chordFollow)
        {
            REQUIRE (plan.voices[i].notes.size() == 2);
            CHECK (plan.voices[i].notes[0].startBeat == Catch::Approx (0.0));
            CHECK (plan.voices[i].notes[0].endBeat == Catch::Approx (2.0));
            CHECK (plan.voices[i].notes[1].startBeat == Catch::Approx (2.0));
            CHECK (plan.voices[i].notes[1].endBeat == Catch::Approx (4.0));
        }
        else
        {
            REQUIRE (plan.voices[i].notes.size() == 1);
        }
    }

    // Verify Voice 1 (High 3rd) still follows C -> Am as G4 (67) -> A4 (69)
    CHECK (plan.voices[0].notes[0].targetMidi == 67);
    CHECK (plan.voices[0].notes[1].targetMidi == 69);

    // Verify per-voice extensions survive into the plan
    CHECK (plan.voices[4].spec.isMuted());
    CHECK (plan.voices[5].spec.solo);
    CHECK (plan.voices[5].spec.pan == Catch::Approx (-0.8f));
    CHECK (plan.voices[6].spec.effectiveFormantShiftSt() == Catch::Approx (2.5f));
    CHECK (plan.voices[7].spec.pan == Catch::Approx (0.9f));
    CHECK (plan.voices[7].notes[0].timingOffsetSec == Catch::Approx (0.018).margin (1.0e-4));

    // Voice 6 (Octave Down) targets E3 (52)
    CHECK (plan.voices[5].notes[0].targetMidi == 52);

    // Providing more than 8 voices caps safely at maxVoices == 8 without crashing
    cfg.voices.push_back (eight[0]);
    cfg.voices.push_back (eight[1]);
    const auto capped = buildHarmonyPlan (proj, 0.0, 0.0, { e4 }, cfg);
    CHECK (capped.voices.size() == 8);
}
