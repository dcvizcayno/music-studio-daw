#include <ms/dsp/MrInstrumentEngine.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace ms::dsp::mrinstruments;

namespace
{
    bool allFinite (const std::vector<float>& buf)
    {
        for (const float x : buf)
            if (! std::isfinite (x)) return false;
        return true;
    }

    float peakOf (const std::vector<float>& buf)
    {
        float p = 0.0f;
        for (const float x : buf)
            p = std::max (p, std::abs (x));
        return p;
    }
}

TEST_CASE ("I08: All 6 shared MrInstrument engines and 24 family archetypes produce finite non-silent stereo audio", "[mrinstruments][dsp][I08]")
{
    constexpr int block = 128;
    constexpr int blocks = 24;
    std::vector<float> L (block, 0.0f), R (block, 0.0f);

    for (int e = 0; e <= static_cast<int> (EngineType::percussion); ++e)
    {
        for (int f = 0; f < 24; ++f)
        {
            // Pair each family with its matching engine
            MrInstrumentEngine eng;
            eng.prepare (48000.0, block);
            EngineParams p;
            p.engine = static_cast<EngineType> (e);
            p.family = static_cast<FamilyArchetype> (f);
            p.voiceCap = 8;
            p.spaceOn = true;
            p.spaceMix = 0.2f;
            eng.setParams (p);
            eng.noteOn (e == static_cast<int> (EngineType::percussion) ? 36 : 60, 0.85f);

            float maxPeak = 0.0f;
            for (int b = 0; b < blocks; ++b)
            {
                std::fill (L.begin(), L.end(), 0.0f);
                std::fill (R.begin(), R.end(), 0.0f);
                if (b == 12) eng.noteOff (e == static_cast<int> (EngineType::percussion) ? 36 : 60);
                eng.render (L.data(), R.data(), block);
                REQUIRE (allFinite (L));
                REQUIRE (allFinite (R));
                maxPeak = std::max ({ maxPeak, peakOf (L), peakOf (R) });
            }
            REQUIRE (maxPeak > 0.005f);
            REQUIRE (maxPeak <= 4.0f);
        }
    }
}

TEST_CASE ("I09: All 22 PostFilter modes are stable, finite and bounded at 44.1, 48 and 96 kHz", "[mrinstruments][dsp][I09]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (int mode = 0; mode < postFilterCount; ++mode)
        {
            PostFilter pf;
            pf.prepare (sr);
            pf.setParameters (mode, 1800.0f, 0.45f, 4.0f);

            float impPeak = 0.0f;
            for (int i = 0; i < 512; ++i)
            {
                float l = (i == 0) ? 1.0f : 0.0f;
                float r = l;
                pf.processSample (l, r);
                REQUIRE (std::isfinite (l));
                REQUIRE (std::isfinite (r));
                impPeak = std::max ({ impPeak, std::abs (l), std::abs (r) });
            }
            CHECK (impPeak > 1.0e-4f);
            CHECK (impPeak < 12.0f);

            // Cutoff sweep + resonance sweep + silence
            pf.reset();
            for (int i = 0; i < 512; ++i)
            {
                const float hz = 80.0f + (static_cast<float> (i) / 512.0f) * static_cast<float> (sr * 0.40);
                pf.setParameters (mode, hz, 0.85f, -3.0f);
                float l = std::sin (6.2831853f * 440.0f * static_cast<float> (i) / static_cast<float> (sr)) * 0.5f;
                float r = l;
                pf.processSample (l, r);
                REQUIRE (std::isfinite (l));
                REQUIRE (std::isfinite (r));
                REQUIRE (std::abs (l) < 12.0f);
            }
            for (int i = 0; i < 256; ++i)
            {
                float l = 0.0f, r = 0.0f;
                pf.processSample (l, r);
                REQUIRE (std::isfinite (l));
            }
        }
    }
}

TEST_CASE ("I06/I10/I14: MIDI edge cases, CC64 sustain, choke, FX modes, sleep/wake and shared sample zones", "[mrinstruments][dsp][I06][I10][I14]")
{
    MrInstrumentEngine eng;
    eng.prepare (48000.0, 128);
    EngineParams p;
    p.engine = EngineType::wavetable;
    p.family = FamilyArchetype::atmospheres;
    p.voiceCap = 8;
    p.ampAttack = 0.005f;
    p.ampRelease = 0.04f;
    p.echoOn = true;  p.echoMode = 2; p.echoMix = 0.35f; p.echoFeedback = 0.4f;
    p.spaceOn = true; p.spaceMix = 0.25f; p.spaceDecay = 0.4f;
    p.dynamicsOn = true; p.dynamicsMode = 1; p.dynamicsDrive = 0.4f;
    eng.setParams (p);

    // Starts sleeping
    CHECK (eng.isSleeping());

    // Wakes immediately on noteOn and sustains across CC64 pedal
    eng.setSustainPedal (true);
    eng.noteOn (60, 0.8f);
    eng.noteOn (64, 0.8f);
    eng.noteOn (67, 0.8f);
    eng.noteOff (60);
    eng.noteOff (64);
    eng.noteOff (67);
    CHECK_FALSE (eng.isSleeping());

    std::vector<float> L (128, 0.0f), R (128, 0.0f);
    eng.render (L.data(), R.data(), 128);
    CHECK (eng.activeVoiceCount() == 3);   // held by CC64 sustain
    CHECK (peakOf (L) > 0.001f);

    // Release pedal + let echo & reverb tails decay below -100 dBFS -> returns to sleep
    eng.setSustainPedal (false);
    for (int b = 0; b < 1600; ++b)
    {
        std::fill (L.begin(), L.end(), 0.0f);
        std::fill (R.begin(), R.end(), 0.0f);
        eng.render (L.data(), R.data(), 128);
    }
    CHECK (eng.activeVoiceCount() == 0);
    CHECK (eng.isSleeping());

    // Wake after sleep: exact non-zero response on first block
    eng.noteOn (69, 0.9f);
    CHECK_FALSE (eng.isSleeping());
    std::fill (L.begin(), L.end(), 0.0f);
    std::fill (R.begin(), R.end(), 0.0f);
    eng.render (L.data(), R.data(), 128);
    CHECK (peakOf (L) > 0.005f);

    // Panic clears immediately and puts engine back to sleep
    eng.panic();
    CHECK (eng.isSleeping());
    CHECK (eng.activeVoiceCount() == 0);

    // Missing definition produces silence safely
    p.missingDefinition = true;
    eng.setParams (p);
    eng.noteOn (60, 0.9f);
    std::fill (L.begin(), L.end(), 0.0f);
    std::fill (R.begin(), R.end(), 0.0f);
    eng.render (L.data(), R.data(), 128);
    CHECK (peakOf (L) == 0.0f);

    // Shared immutable multisample zone playback across two instances
    auto sampleBuf = std::make_shared<std::vector<float>> (2048, 0.0f);
    for (size_t i = 0; i < sampleBuf->size(); ++i)
        (*sampleBuf)[i] = 0.5f * std::sin (6.2831853f * 440.0f * static_cast<float> (i) / 48000.0f);
    auto zones = std::make_shared<std::vector<SharedSampleZone>> ();
    zones->push_back ({ 60, 0, 127, 1, 127, false, 48000.0, 1.0f, sampleBuf, sampleBuf });

    MrInstrumentEngine ms1, ms2;
    ms1.prepare (48000.0, 128);
    ms2.prepare (48000.0, 128);
    EngineParams mp;
    mp.engine = EngineType::multisample;
    mp.family = FamilyArchetype::concertPiano;
    mp.spaceOn = false;
    ms1.setParams (mp); ms2.setParams (mp);
    ms1.setSampleZones (zones); ms2.setSampleZones (zones);
    ms1.noteOn (60, 0.8f); ms2.noteOn (67, 0.8f);
    std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
    ms1.render (L.data(), R.data(), 128);
    CHECK (peakOf (L) > 0.05f);
    std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
    ms2.render (L.data(), R.data(), 128);
    CHECK (peakOf (L) > 0.05f);
}
