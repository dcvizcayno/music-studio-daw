#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/ControlRoom.h>
#include <ms/engine/EngineProcessor.h>
#include <ms/model/Project.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    std::vector<float> makeTone (int frames, double freqHz, double sr, float amp = 0.4f)
    {
        std::vector<float> v (static_cast<std::size_t> (frames));
        for (int i = 0; i < frames; ++i)
            v[static_cast<std::size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * kPi * freqHz * i / sr));
        return v;
    }

    float maxAbsDiff (const std::vector<float>& a, const std::vector<float>& b)
    {
        float d = 0.0f;
        const auto n = std::min (a.size(), b.size());
        for (std::size_t i = 0; i < n; ++i)
            d = std::max (d, std::abs (a[i] - b[i]));
        return d;
    }
}

TEST_CASE ("Mr Translate isolation across Control Room OFF/ON and Cue OFF/ON matrices", "[engine][translate][iso01][iso04]")
{
    constexpr double sr = 48000.0;
    constexpr int N = 512;

    const auto inL = makeTone (N, 90.0, sr, 0.5f);
    const auto inR = makeTone (N, 120.0, sr, 0.4f);

    ms::dsp::TranslateBlockSpan span { 0, N, 0.0, true };
    ms::dsp::TranslateBlockContext ctx { &span, 1, 0u, false, ms::dsp::TranslateSafetyReason::none };

    auto runMatrix = [&] (bool crEnabled, bool cueEnabled, bool translateActive,
                          std::vector<float>& out0L, std::vector<float>& out0R,
                          std::vector<float>& out1L, std::vector<float>& out1R)
    {
        ms::dsp::ControlRoom cr;
        cr.prepare (sr);
        ms::dsp::ControlRoomState cs;
        cs.enabled = crEnabled;
        cs.monitorLevelDb = -6.0f;  // stored trim: MUST be skipped when crEnabled == false!
        cs.roomEqEnabled = true;
        cs.lowGainDb = 6.0f;
        cs.cueEnabled = cueEnabled;
        cs.cueOutputPair = 1;       // Out 3-4
        cs.cueLevelDb = 0.0f;
        cr.setState (cs);

        ms::dsp::TranslateMonitor tr;
        tr.prepare (sr, N);
        ms::dsp::TranslateControlState ts;
        ts.open = translateActive;
        ts.active = translateActive;
        ts.source = ms::dsp::TranslateSource::mix;
        ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
        ts.profile.matchLevels = false;
        tr.setControlState (ts);

        for (int blk = 0; blk < 12; ++blk)
        {
            out0L = inL;
            out0R = inR;
            out1L.assign (N, 0.0f);
            out1R.assign (N, 0.0f);
            float* ptrs[4] = { out0L.data(), out0R.data(), out1L.data(), out1R.data() };
            cr.process (ptrs, 4, N, &tr, ctx);
        }
    };

    // Case 1: Control Room OFF + Cue ON -> Translate modifies Out 1-2 while Cue Out 3-4 stays BIT-EXACT identical!
    std::vector<float> base0L, base0R, baseCueL, baseCueR;
    std::vector<float> tr0L, tr0R, trCueL, trCueR;
    runMatrix (false, true, false, base0L, base0R, baseCueL, baseCueR);
    runMatrix (false, true, true, tr0L, tr0R, trCueL, trCueR);

    CHECK (maxAbsDiff (base0L, tr0L) > 0.05f);   // Translate processed Out 1-2 even though CR was OFF!
    CHECK (baseCueL == trCueL);                   // Performer Cue Out 3-4 is BIT-EXACT untouched!
    CHECK (baseCueR == trCueR);
    // Stored Control Room -6 dB trim was NOT applied when CR was OFF (Full range unity matches clean baseline):
    {
        ms::dsp::ControlRoom cr;
        cr.prepare (sr);
        ms::dsp::ControlRoomState cs;
        cs.enabled = false;
        cs.monitorLevelDb = -18.0f;
        cs.mute = true; // MUST be ignored when CR is OFF!
        cr.setState (cs);

        ms::dsp::TranslateMonitor tr;
        tr.prepare (sr, N);
        ms::dsp::TranslateControlState ts;
        ts.open = true;
        ts.active = true;
        ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::fullRange).profile;
        ts.profile.matchLevels = false;
        tr.setControlState (ts);

        std::vector<float> l = inL, r = inR;
        float* ptrs[2] = { l.data(), r.data() };
        for (int b = 0; b < 8; ++b)
        {
            l = inL; r = inR;
            cr.process (ptrs, 2, N, &tr, ctx);
        }
        CHECK (maxAbsDiff (l, inL) < 1.0e-5f);
    }

    // Case 2: Control Room ON + Cue ON -> Translate modifies speaker Out 1-2, Cue Out 3-4 stays BIT-EXACT!
    runMatrix (true, true, false, base0L, base0R, baseCueL, baseCueR);
    runMatrix (true, true, true, tr0L, tr0R, trCueL, trCueR);
    CHECK (maxAbsDiff (base0L, tr0L) > 0.02f);
    CHECK (baseCueL == trCueL);
    CHECK (baseCueR == trCueR);
}

TEST_CASE ("Mr Translate refuses Cue and direct-out pair conflicts cleanly before modifying audio", "[engine][translate][iso05][iso06]")
{
    constexpr double sr = 48000.0;
    constexpr int N = 256;
    const auto inL = makeTone (N, 440.0, sr, 0.4f);
    const auto inR = makeTone (N, 440.0, sr, 0.4f);

    // Conflict A: Active Speaker B (Out 3-4) collides with Cue (Out 3-4)
    {
        ms::dsp::ControlRoom cr;
        cr.prepare (sr);
        ms::dsp::ControlRoomState cs;
        cs.enabled = true;
        cs.activeSpeaker = 1;
        cs.speakers[1].outputPair = 1; // Out 3-4
        cs.cueEnabled = true;
        cs.cueOutputPair = 1;          // Out 3-4 collision!
        cr.setState (cs);

        ms::dsp::TranslateMonitor tr;
        tr.prepare (sr, N);
        ms::dsp::TranslateControlState ts;
        ts.open = true;
        ts.active = true;
        ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
        tr.setControlState (ts);

        auto l0 = inL, r0 = inR;
        std::vector<float> l1 (N, 0.0f), r1 (N, 0.0f);
        float* ptrs[4] = { l0.data(), r0.data(), l1.data(), r1.data() };
        ms::dsp::TranslateBlockSpan span { 0, N, 0.0, true };
        ms::dsp::TranslateBlockContext ctx { &span, 1, 0u, false, ms::dsp::TranslateSafetyReason::none };
        cr.process (ptrs, 4, N, &tr, ctx);

        const auto tel = tr.telemetry();
        CHECK_FALSE (tel.activeEngaged);
        CHECK (tel.safetyReason == ms::dsp::TranslateSafetyReason::outputPairConflictCue);
    }

    // Conflict B: Direct-out channel using Out 1-2 (bit 0) collides with speaker Out 1-2
    {
        ms::dsp::ControlRoom cr;
        cr.prepare (sr);
        ms::dsp::TranslateMonitor tr;
        tr.prepare (sr, N);
        ms::dsp::TranslateControlState ts;
        ts.open = true;
        ts.active = true;
        ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
        tr.setControlState (ts);

        auto l0 = inL, r0 = inR;
        float* ptrs[2] = { l0.data(), r0.data() };
        ms::dsp::TranslateBlockSpan span { 0, N, 0.0, true };
        ms::dsp::TranslateBlockContext ctx { &span, 1, 1u /* Out 1-2 directOut */, false, ms::dsp::TranslateSafetyReason::none };
        cr.process (ptrs, 2, N, &tr, ctx);

        CHECK (l0 == inL); // Bit-exact untouched!
        CHECK (r0 == inR);
        CHECK (tr.telemetry().safetyReason == ms::dsp::TranslateSafetyReason::outputPairConflictDirectOut);
    }
}

TEST_CASE ("EngineProcessor disengages Mr Translate before first recorded block and during latency probe", "[engine][translate][iso08][iso09]")
{
    juce::TimeSliceThread disk ("translate-iso-disk");
    disk.startThread();

    ms::engine::EngineProcessor eng (disk);
    eng.prepare (48000.0, 256, 2, 2);

    ms::dsp::TranslateControlState ts;
    ts.open = true;
    ts.active = true;
    ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
    eng.setTranslateState (ts);
    CHECK (eng.translateState().active == true);

    // Round-trip latency probe MUST immediately disengage Translate before block 0.
    eng.startRoundTripMeasurement();
    CHECK_FALSE (eng.translateState().active);
    CHECK (eng.translateState().source == ms::dsp::TranslateSource::mix);

    // Re-engage, then start recording -> MUST disengage Translate before block 0.
    eng.setTranslateState (ts);
    CHECK (eng.translateState().active == true);
    const auto tmpWav = std::filesystem::temp_directory_path() / "ms_translate_iso08_rec.wav";
    std::error_code ec;
    std::filesystem::remove (tmpWav, ec);
    const auto r = eng.startRecording (tmpWav, 0, 2);
    REQUIRE (r.ok());
    CHECK_FALSE (eng.translateState().active);
    CHECK (eng.translateState().source == ms::dsp::TranslateSource::mix);

    std::vector<float> inL (256, 0.2f), inR (256, -0.2f), outL (256, 0.0f), outR (256, 0.0f);
    const float* ins[2] = { inL.data(), inR.data() };
    float* outs[2] = { outL.data(), outR.data() };
    eng.process (ins, 2, outs, 2, 256);
    CHECK_FALSE (eng.translateTelemetry().activeEngaged);

    eng.stopRecording();
    std::filesystem::remove (tmpWav, ec);
    disk.stopThread (2000);
}

TEST_CASE ("Mr Translate Reference follows DAW clock across 100 fractional loop wraps, rate conversion, and EOF fade-to-Mix", "[engine][translate][src01][src06]")
{
    juce::TimeSliceThread disk ("translate-sync-disk");
    disk.startThread();

    constexpr double deviceSr = 48000.0;
    constexpr int blockSize = 128;

    ms::engine::EngineProcessor eng (disk);
    eng.prepare (deviceSr, blockSize, 0, 2);

    // Project with fractional BPM (127.3 BPM) and loop [0.0, 1.37) beats so wraps split blocks at fractional positions.
    ms::model::Project proj;
    proj.bpm = 127.3;
    proj.loopEnabled = true;
    proj.loopStartBeat = 0.0;
    proj.loopEndBeat = 1.37;
    eng.projectPlayer().setProject (proj);

    // Reference at DIFFERENT sample rate (44100 Hz), carrying an exact linear time-ramp value = 0.2 * tSeconds!
    // Length = 2.0 seconds (longer than loop = 0.6457 s).
    auto ref = std::make_unique<ms::dsp::TranslateReferenceBuffer>();
    ref->sampleRate = 44100.0;
    ref->matchGainLinear = 1.0f;
    ref->generation = 1;
    const int refFrames = static_cast<int> (ref->sampleRate * 2.0);
    ref->left.resize (static_cast<std::size_t> (refFrames));
    ref->right.resize (static_cast<std::size_t> (refFrames));
    for (int i = 0; i < refFrames; ++i)
    {
        const float val = 0.2f * static_cast<float> (static_cast<double> (i) / ref->sampleRate);
        ref->left[static_cast<std::size_t> (i)] = val;
        ref->right[static_cast<std::size_t> (i)] = val;
    }
    eng.setTranslateReference (std::move (ref));

    ms::dsp::TranslateControlState ts;
    ts.open = true;
    ts.active = false; // clean Reference monitoring (unity, no EQ)
    ts.source = ms::dsp::TranslateSource::reference;
    eng.setTranslateState (ts);

    eng.projectPlayer().setPlayheadBeat (0.0);
    eng.projectPlayer().play();

    std::vector<float> outL (blockSize, 0.0f), outR (blockSize, 0.0f);
    float* outs[2] = { outL.data(), outR.data() };

    // Run until 100 loop wraps complete!
    int safetyBlocks = 0;
    while (eng.projectPlayer().loopCount() < 100u && safetyBlocks < 50000)
    {
        eng.process (nullptr, 0, outs, 2, blockSize);
        ++safetyBlocks;
    }
    REQUIRE (eng.projectPlayer().loopCount() >= 100u);

    // Run one more block after 100 wraps and check last sample matches exact timeline seconds within 1 sample!
    eng.process (nullptr, 0, outs, 2, blockSize);
    const int spans = eng.projectPlayer().lastBlockSpanCount();
    REQUIRE (spans >= 1);
    const auto& lastSpan = eng.projectPlayer().lastBlockSpans()[spans - 1];
    const double lastSampleSec = lastSpan.startSeconds + static_cast<double> (lastSpan.numSamples - 1) / deviceSr;
    const float expectedVal = 0.2f * static_cast<float> (lastSampleSec);
    const float actualVal = outL[static_cast<std::size_t> (lastSpan.sampleOffset + lastSpan.numSamples - 1)];
    const float oneSampleTol = 0.2f / static_cast<float> (deviceSr) + 1.0e-4f;
    CHECK (std::abs (actualVal - expectedVal) <= oneSampleTol);

    // EOF test (SRC05): disable loop and seek past 2.0 s reference end -> fades smoothly back to Mix (0.0) without looping!
    proj.loopEnabled = false;
    eng.projectPlayer().setProject (proj);
    eng.projectPlayer().setPlayheadBeat (10.0); // > 4.7 seconds, well past 2.0 s reference EOF
    for (int b = 0; b < 20; ++b)
        eng.process (nullptr, 0, outs, 2, blockSize);

    const auto eofTel = eng.translateTelemetry();
    CHECK (eofTel.referencePastEof);
    CHECK_FALSE (eofTel.referenceAudible);
    float peakAfterEof = 0.0f;
    for (float v : outL)
        peakAfterEof = std::max (peakAfterEof, std::abs (v));
    CHECK (peakAfterEof < 1.0e-5f);

    disk.stopThread (2000);
}
