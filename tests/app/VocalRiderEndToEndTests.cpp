#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "Export.h"
#include "ProjectFile.h"
#include "VocalRiderOffline.h"

#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Routing.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms;

namespace
{
    void writeStereoWav (const juce::File& file, const juce::AudioBuffer<float>& buf, double sr)
    {
        file.deleteFile();
        juce::WavAudioFormat wav;
        auto out = file.createOutputStream();
        REQUIRE (out != nullptr);
        auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (out.release(), sr, 2, 32, {}, 0));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples()));
    }

    [[nodiscard]] float blockRmsDb (const std::vector<float>& buf, int start, int end)
    {
        double sum = 0.0;
        const int n = std::max (1, end - start);
        for (int i = start; i < end; ++i)
            sum += static_cast<double> (buf[static_cast<size_t> (i)]) * buf[static_cast<size_t> (i)];
        const double rms = std::sqrt (sum / n);
        return rms > 1.0e-6 ? static_cast<float> (20.0 * std::log10 (rms)) : -120.0f;
    }

    [[nodiscard]] std::vector<float> renderPlayer (engine::ProjectPlayer& player, double fromBeat, double toBeat, double sr, double bpm)
    {
        const double sec = (toBeat - fromBeat) * 60.0 / bpm;
        const int total = static_cast<int> (std::lround (sec * sr));
        std::vector<float> mono;
        mono.reserve (static_cast<size_t> (total));
        player.setPlayheadBeat (fromBeat);
        player.play();
        juce::AudioBuffer<float> buf (2, 256);
        juce::MidiBuffer emptyMidi;
        int done = 0;
        while (done < total)
        {
            const int n = std::min (256, total - done);
            buf.clear();
            player.process (buf.getArrayOfWritePointers(), 2, n, emptyMidi);
            const auto* l = buf.getReadPointer (0);
            const auto* r = buf.getReadPointer (1);
            for (int i = 0; i < n; ++i)
                mono.push_back (0.5f * (l[i] + r[i]));
            done += n;
        }
        player.stop();
        return mono;
    }
}

TEST_CASE ("F01 Vocal Rider end-to-end: preview matches committed curve, manual ride renders, no double application, project round-trips", "[export][vocalRider]")
{
    constexpr double sr = 48000.0;
    constexpr double bpm = 120.0; // 1 beat = 0.5 s, 8 beats = 4.0 s
    constexpr int total = static_cast<int> (sr * 4.0);

    juce::AudioBuffer<float> vocalBuf (2, total);
    juce::AudioBuffer<float> musicBuf (2, total);
    vocalBuf.clear();
    musicBuf.clear();

    for (int i = 0; i < total; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        // Quiet verse (0.2..1.4 s, -22 dBFS), silent gap (1.4..2.0 s), loud chorus (2.0..3.6 s, -10 dBFS)
        float vAmp = 0.0f;
        if (t >= 0.2 && t < 1.4) vAmp = 0.11f;
        else if (t >= 2.0 && t < 3.6) vAmp = 0.44f;
        const float vs = vAmp * static_cast<float> (std::sin (2.0 * std::numbers::pi * 300.0 * t));
        const float mAmp = (t >= 2.0) ? 0.22f : 0.16f;
        const float ms = mAmp * static_cast<float> (std::sin (2.0 * std::numbers::pi * 120.0 * t));
        vocalBuf.setSample (0, i, vs);
        vocalBuf.setSample (1, i, vs);
        musicBuf.setSample (0, i, ms);
        musicBuf.setSample (1, i, ms);
    }

    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-f01-e2e-test");
    tmpDir.createDirectory();
    const auto vocalWav = tmpDir.getChildFile ("lead_vocal.wav");
    const auto musicWav = tmpDir.getChildFile ("instrumental.wav");
    writeStereoWav (vocalWav, vocalBuf, sr);
    writeStereoWav (musicWav, musicBuf, sr);

    model::Project proj;
    proj.bpm = bpm;
    while (proj.mixer.size() < 4)
        proj.mixer.push_back (model::MixerChannel {});
    proj.mixer[0].volume = 1.0f;
    proj.mixer[1].name = "Lead Vocal";
    proj.mixer[1].volume = 1.0f;
    proj.mixer[2].name = "Instrumental";
    proj.mixer[2].volume = 1.0f;
    proj.mixer[3].name = "Vocal Bus";
    proj.mixer[3].volume = 1.0f;
    REQUIRE (model::routing::setOutput (proj, 1, 3));

    const auto vTrack = proj.addTrack ("Lead Vocal", model::TrackKind::audio);
    const auto mTrack = proj.addTrack ("Instrumental", model::TrackKind::audio);
    proj.findTrack (vTrack)->mixerChannel = 1;
    proj.findTrack (mTrack)->mixerChannel = 2;
    (void) proj.addAudioClip (vTrack, vocalWav.getFullPathName().toStdString(), 0.0, 8.0);
    (void) proj.addAudioClip (mTrack, musicWav.getFullPathName().toStdString(), 0.0, 8.0);
    const auto riderId = proj.addEffect (1, "mrVocalRider");
    REQUIRE (riderId != model::invalidId);

    // 1. Backing bus containing lead (Ch 3 Vocal Bus) MUST be rejected
    app::vocalRiderOffline::AnalyzeRequest badReq;
    badReq.vocalChannel = 1;
    badReq.riderEffectId = riderId;
    badReq.backingBus = 3;
    badReq.fromBeat = 0.0;
    badReq.toBeat = 8.0;
    const auto badOut = app::vocalRiderOffline::analyzeProject (proj, badReq);
    REQUIRE_FALSE (badOut.status.ok());

    // 2. Analyze against lead-free Instrumental bus (Ch 2)
    app::vocalRiderOffline::AnalyzeRequest req;
    req.vocalChannel = 1;
    req.riderEffectId = riderId;
    req.backingBus = 2;
    req.fromBeat = 0.0;
    req.toBeat = 8.0;
    req.sampleRate = sr;
    req.settings.maxUpDb = 3.0f;
    req.settings.maxDownDb = 3.0f;
    req.settings.sensitivity = 0.85f;
    const auto outcome = app::vocalRiderOffline::analyzeProject (proj, req);
    REQUIRE (outcome.status.ok());
    REQUIRE (outcome.analysis.valid);
    REQUIRE (outcome.analysis.hasActiveBacking);
    REQUIRE (outcome.analysis.phrases.size() >= 2);
    REQUIRE (outcome.analysis.gapMaxUpwardDb <= 0.05f);
    REQUIRE (outcome.analysis.voicedSpreadAfterDb < outcome.analysis.voicedSpreadBeforeDb - 1.5f);

    const auto curve = dsp::vocalRider::buildCurve (outcome.analysis);
    const auto previewPts = app::vocalRiderOffline::curveToAutomationPoints (proj, curve);

    // 3. Compare live preview audio (transient preview override) vs committed rideGain automation audio
    model::Project soloVocal = proj;
    soloVocal.mixer[2].muted = true; // isolate vocal to compare exact ride gain sample-for-sample
    soloVocal.findEffect (riderId)->params["mode"] = 1.0f; // start in RT mode to verify preview & commit suppress double-riding

    engine::ProjectPlayer previewPlayer;
    previewPlayer.prepare (sr, 256);
    previewPlayer.setVocalRiderPreview ({ riderId, 1, previewPts });
    previewPlayer.setProject (soloVocal);
    const auto previewAudio = renderPlayer (previewPlayer, 0.0, 8.0, sr, bpm);

    // Commit accepted curve into soloVocal (must switch mode -> 0 Written Curve!)
    model::vocalRider::CommitOptions commitOpts;
    commitOpts.vocalChannel = 1;
    commitOpts.effectId = riderId;
    commitOpts.target = model::AutomationTarget::effectParam;
    commitOpts.regionStartBeat = 0.0;
    commitOpts.regionEndBeat = 8.0;
    commitOpts.policy = model::vocalRider::CommitConflictPolicy::replaceRange;
    const auto summary = model::vocalRider::commitRiderCurve (
        soloVocal, commitOpts, app::vocalRiderOffline::curveToBeatPairs (soloVocal, curve));
    REQUIRE (summary.switchedToWrittenMode);
    REQUIRE (soloVocal.findEffect (riderId)->params["mode"] == Approx (0.0f));

    engine::ProjectPlayer committedPlayer;
    committedPlayer.prepare (sr, 256);
    committedPlayer.setProject (soloVocal);
    const auto committedAudio = renderPlayer (committedPlayer, 0.0, 8.0, sr, bpm);

    REQUIRE (previewAudio.size() == committedAudio.size());
    float maxDiff = 0.0f;
    for (size_t i = 0; i < previewAudio.size(); ++i)
        maxDiff = std::max (maxDiff, std::abs (previewAudio[i] - committedAudio[i]));
    // Preview and committed curve run the exact same AutomationPlay + Written Curve DSP path -> bit-identical!
    REQUIRE (maxDiff < 1.0e-5f);

    // 4. Verify manual drawn ride on rideGain lane (+4 dB across [0.4s..1.2s]) works cleanly
    auto* lane = soloVocal.findLane (summary.laneId);
    REQUIRE (lane != nullptr);
    lane->points = { { 0.0, 0.0f, 0.0f }, { 0.8, 4.0f, 0.0f }, { 2.4, 4.0f, 0.0f }, { 2.6, 0.0f, 0.0f } };
    engine::ProjectPlayer manualPlayer;
    manualPlayer.prepare (sr, 256);
    manualPlayer.setProject (soloVocal);
    const auto manualAudio = renderPlayer (manualPlayer, 0.0, 4.0, sr, bpm);

    // Compare verse RMS against raw un-ridden vocal
    model::Project dryVocal = proj;
    dryVocal.mixer[2].muted = true;
    dryVocal.findEffect (riderId)->bypassed = true;
    engine::ProjectPlayer dryPlayer;
    dryPlayer.prepare (sr, 256);
    dryPlayer.setProject (dryVocal);
    const auto dryAudio = renderPlayer (dryPlayer, 0.0, 4.0, sr, bpm);

    const float dryVerseDb = blockRmsDb (dryAudio, static_cast<int> (0.5 * sr), static_cast<int> (1.1 * sr));
    const float manVerseDb = blockRmsDb (manualAudio, static_cast<int> (0.5 * sr), static_cast<int> (1.1 * sr));
    REQUIRE ((manVerseDb - dryVerseDb) == Approx (4.0f).margin (0.2f));

    // 5. Project save/reopen JSON round-trip preserves Mr Vocal Rider effect & committed rideGain automation
    const auto savedFile = tmpDir.getChildFile ("vocal_rider_roundtrip.mssong");
    REQUIRE (app::saveProject (soloVocal, savedFile).ok());
    model::Project reloaded;
    REQUIRE (app::loadProject (savedFile, reloaded).ok());
    REQUIRE (reloaded.mixer.size() > 1);
    REQUIRE (reloaded.mixer[1].effects.size() == 1);
    const auto& reloadedFx = reloaded.mixer[1].effects[0];
    REQUIRE (reloadedFx.type == "mrVocalRider");
    REQUIRE (reloadedFx.params.at ("mode") == Approx (0.0f));
    const auto* reloadedLane = reloaded.findLaneFor (model::AutomationTarget::effectParam, 1, reloadedFx.id, "rideGain");
    REQUIRE (reloadedLane != nullptr);
    REQUIRE (reloadedLane->points.size() == 4);

    // 6. Reviewed Write-to-curve capture converts loop-wrapped live history into an editable draft
    std::vector<dsp::vocalRider::HistoryPoint> captured;
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int k = 0; k < 40; ++k)
        {
            dsp::vocalRider::HistoryPoint hp;
            hp.beat = static_cast<double> (k) * 0.1;
            hp.timeSec = proj.secondsAt (hp.beat);
            hp.vocalDb = (k >= 4 && k <= 34) ? -20.0f : -72.0f;
            hp.gainDb = (k >= 4 && k <= 34) ? (pass == 0 ? 1.0f : 2.4f) : 0.0f;
            hp.isPause = (k < 4 || k > 34);
            hp.playing = true;
            hp.discontinuity = (k == 0 && pass == 1);
            captured.push_back (hp);
        }
    }
    const auto capOutcome = app::vocalRiderOffline::buildCapturedDraft (proj, captured, req.settings, sr);
    REQUIRE (capOutcome.status.ok());
    REQUIRE (capOutcome.analysis.valid);
    REQUIRE (capOutcome.fromBeat == Approx (0.0).margin (0.01));
    REQUIRE (capOutcome.toBeat == Approx (3.9).margin (0.05));
    REQUIRE (! capOutcome.analysis.phrases.empty());
    const auto capCurve = dsp::vocalRider::buildCurve (capOutcome.analysis);
    // Latest loop pass (+2.4 dB) kept cleanly without tangling with earlier pass
    REQUIRE (dsp::vocalRider::evaluateCurveDb (capCurve, proj.secondsAt (2.0)) == Approx (2.4f).margin (0.2f));

    tmpDir.deleteRecursively();
}
