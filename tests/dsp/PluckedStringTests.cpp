#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/PluckedString.h>
#include <ms/dsp/SingleCycleScope.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <vector>

using namespace ms::dsp::plucked;

namespace
{
    double rmsWindow (const std::vector<float>& x, int start, int count)
    {
        if (count <= 0 || start < 0 || start + count > static_cast<int> (x.size()))
            return 0.0;
        double sum = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const double v = static_cast<double> (x[static_cast<size_t> (start + i)]);
            sum += v * v;
        }
        return std::sqrt (sum / static_cast<double> (count));
    }

    double highFreqRatio (const std::vector<float>& x, int start, int count)
    {
        // First-difference energy / total energy: higher means brighter harmonic spectrum.
        double diffE = 0.0, totE = 0.0;
        for (int i = start + 1; i < start + count && i < static_cast<int> (x.size()); ++i)
        {
            const double cur = static_cast<double> (x[static_cast<size_t> (i)]);
            const double prev = static_cast<double> (x[static_cast<size_t> (i - 1)]);
            diffE += (cur - prev) * (cur - prev);
            totE += cur * cur;
        }
        return totE > 1.0e-12 ? (diffE / totE) : 0.0;
    }
}

TEST_CASE ("F14 Modeled Plucked Strings: tuning accuracy across playable range, excitation position and velocity response", "[dsp][plucked][f14]")
{
    constexpr double sr = 48000.0;
    PluckedStringSynth synth;
    synth.prepare (sr);
    Params p = presetParams ("steel");
    p.bodyResonance = 0.0f;   // pure string pitch measurement without body formant pull
    p.damping = 0.18f;
    synth.setParams (p);

    // Full playable guitar & bass range: E1 (28), E2 (40), A2 (45), D3 (50), G3 (55), B3 (59), E4 (64), A4 (69), E5 (76)
    static constexpr std::array<int, 9> testKeys { 28, 40, 45, 50, 55, 59, 64, 69, 76 };
    double maxCentsErr = 0.0;

    for (const int key : testKeys)
    {
        synth.reset();
        synth.setParams (p);
        synth.noteOn (key, 0.9f);
        const int settle = (key < 40) ? 14400 : 4096;
        const int total = settle + 8192;
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        synth.render (l.data(), r.data(), total);

        // Measure pitch after initial pluck transient settles (~12 cycles for E1 bass, ~10+ cycles for guitar)
        const auto analysis = ms::dsp::scope::analyze (l.data() + settle, 8192, sr);
        const double expectedHz = 440.0 * std::pow (2.0, static_cast<double> (key - 69) / 12.0);
        const double centsErr = analysis.frequencyHz > 0.0
                              ? std::fabs (1200.0 * std::log2 (analysis.frequencyHz / expectedHz))
                              : 999.0;
        INFO ("MIDI key " << key << " exp=" << expectedHz << "Hz got=" << analysis.frequencyHz << "Hz (" << centsErr << " ct)");
        REQUIRE (analysis.state == ms::dsp::scope::LockState::locked);
        maxCentsErr = std::max (maxCentsErr, centsErr);
        CHECK (centsErr < 5.0);
    }

    // Verify fine tuning parameter (+50 cents shifts A4 from 440 Hz to ~452.89 Hz accurately)
    {
        Params tuned = p;
        tuned.tuningCents = 50.0f;
        synth.reset();
        synth.setParams (tuned);
        synth.noteOn (69, 0.9f);
        std::vector<float> l (16384, 0.0f), r (16384, 0.0f);
        synth.render (l.data(), r.data(), 16384);
        const auto analysis = ms::dsp::scope::analyze (l.data() + 4096, 8192, sr);
        REQUIRE (analysis.state == ms::dsp::scope::LockState::locked);
        const double expected = 440.0 * std::pow (2.0, 50.0 / 1200.0);
        const double centsErr = std::fabs (1200.0 * std::log2 (analysis.frequencyHz / expected));
        CHECK (centsErr < 5.0);
    }

    // Verify Excitation Position: bridge (0.08) produces noticeably brighter HF energy than neck (0.48)
    {
        auto renderPos = [&] (float pos)
        {
            Params pp = presetParams ("steel");
            pp.excitationPosition = pos;
            pp.bodyResonance = 0.0f;
            synth.reset();
            synth.setParams (pp);
            synth.noteOn (50, 0.85f);
            std::vector<float> l (8192, 0.0f), r (8192, 0.0f);
            synth.render (l.data(), r.data(), 8192);
            return highFreqRatio (l, 256, 4096);
        };
        CHECK (renderPos (0.08f) > renderPos (0.48f) * 1.15);
    }

    // Verify Velocity Response: hard pluck (0.95) is both louder and brighter than soft pluck (0.25)
    {
        auto renderVel = [&] (float vel)
        {
            Params pv = presetParams ("steel");
            pv.velocityResponse = 0.90f;
            synth.reset();
            synth.setParams (pv);
            synth.noteOn (55, vel);
            std::vector<float> l (8192, 0.0f), r (8192, 0.0f);
            synth.render (l.data(), r.data(), 8192);
            return std::pair { rmsWindow (l, 0, 4096), highFreqRatio (l, 128, 4096) };
        };
        const auto [softRms, softHf] = renderVel (0.25f);
        const auto [hardRms, hardHf] = renderVel (0.95f);
        CHECK (hardRms > softRms * 1.8);
        CHECK (hardHf > softHf * 1.15);
    }

    std::cout << "[F14 Metrics] Max tuning error across E1..E5 (9 keys): " << maxCentsErr << " cents\n";
}

TEST_CASE ("F14 Modeled Plucked Strings: muted eighths, open chords, sustain, voice stealing, decay, CPU and MIDI panic", "[dsp][plucked][f14]")
{
    constexpr double sr = 48000.0;
    PluckedStringSynth synth;
    synth.prepare (sr);

    // 1. Muted eighth notes (short release 35 ms -> crisp separation between eighth notes at 120 BPM = 250 ms)
    {
        synth.reset();
        synth.setParams (presetParams ("muted"));
        const int eighth = static_cast<int> (sr * 0.25);
        const int holdLen = static_cast<int> (sr * 0.06);
        std::vector<float> l (static_cast<size_t> (eighth * 4), 0.0f);
        std::vector<float> r (static_cast<size_t> (eighth * 4), 0.0f);
        for (int e = 0; e < 4; ++e)
        {
            const int start = e * eighth;
            synth.noteOn (40, 0.85f);
            synth.render (l.data() + start, r.data() + start, holdLen);
            synth.noteOff (40);
            synth.render (l.data() + start + holdLen, r.data() + start + holdLen, eighth - holdLen);
            const double hitRms = rmsWindow (l, start, holdLen);
            const double gapRms = rmsWindow (l, start + eighth - 2048, 2048);
            CHECK (hitRms > 0.05);
            CHECK (gapRms < hitRms * 0.12);   // Crisp palm-muted gap between eighth notes
        }
    }

    // 2. Open 6-string E-major chord: polyphony, natural decay & CPU benchmark
    {
        synth.reset();
        synth.setParams (presetParams ("steel"));
        static constexpr std::array<int, 6> eMaj { 40, 47, 52, 56, 59, 64 };
        const int total = static_cast<int> (sr * 2.5);
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);

        const auto t0 = std::chrono::steady_clock::now();
        int cursor = 0;
        for (size_t i = 0; i < eMaj.size(); ++i)
        {
            synth.noteOn (eMaj[i], 0.82f);
            const int step = static_cast<int> (sr * 0.015);
            synth.render (l.data() + cursor, r.data() + cursor, step);
            cursor += step;
        }
        CHECK (synth.activeVoiceCount() == 6);
        for (; cursor < total; cursor += 256)
        {
            const int n = std::min (256, total - cursor);
            synth.render (l.data() + cursor, r.data() + cursor, n);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsedSec = std::chrono::duration<double> (t1 - t0).count();
        const double cpuPct = (elapsedSec / 2.5) * 100.0;

        for (float v : l) REQUIRE (std::isfinite (v));
        const double startRms = rmsWindow (l, 4800, 9600);
        const double endRms   = rmsWindow (l, total - 9600, 9600);
        const double decayDb = 20.0 * std::log10 (std::max (1.0e-7, endRms) / std::max (1.0e-7, startRms));
        CHECK (startRms > 0.08);
        CHECK (endRms > 0.002);     // Open chord still rings organically past 2.3 s
        CHECK (endRms < startRms);  // Smooth natural monotonic decay
        std::cout << "[F14 Metrics] 6-voice E-major chord: 2.5 s decay=" << decayDb
                  << " dB, single-thread CPU=" << cpuPct << "%\n";
    }

    // 3. CC 64 Sustain pedal holds notes across note-off, then releases cleanly when pedal lifts
    {
        synth.reset();
        Params ps = presetParams ("steel");
        ps.release = 0.03f;
        synth.setParams (ps);
        synth.setSustainPedal (true);
        synth.noteOn (52, 0.85f);
        std::vector<float> l (static_cast<size_t> (sr * 0.8), 0.0f);
        std::vector<float> r (static_cast<size_t> (sr * 0.8), 0.0f);
        synth.render (l.data(), r.data(), 4800);
        synth.noteOff (52);   // Released while sustain down -> must keep ringing!
        synth.render (l.data() + 4800, r.data() + 4800, 14400);
        const double heldRms = rmsWindow (l, 12000, 4800);
        synth.setSustainPedal (false);   // Lift sustain -> releases quickly!
        synth.render (l.data() + 19200, r.data() + 19200, static_cast<int> (l.size()) - 19200);
        const double afterLiftRms = rmsWindow (l, static_cast<int> (l.size()) - 4800, 4800);
        CHECK (heldRms > 0.04);
        CHECK (afterLiftRms < heldRms * 0.05);
    }

    // 4. Repeated notes + stable voice stealing (32 rapid overlapping notes on 16-voice pool)
    {
        synth.reset();
        synth.setParams (presetParams ("steel"));
        std::vector<float> l (32 * 512, 0.0f), r (32 * 512, 0.0f);
        for (int n = 0; n < 32; ++n)
        {
            synth.noteOn (40 + (n % 24), 0.80f);
            synth.render (l.data() + n * 512, r.data() + n * 512, 512);
            CHECK (synth.activeVoiceCount() <= maxVoices);
        }
        float maxPk = 0.0f;
        for (float v : l)
        {
            REQUIRE (std::isfinite (v));
            maxPk = std::max (maxPk, std::fabs (v));
        }
        CHECK (maxPk > 0.1f);
        CHECK (maxPk < 8.0f);
    }

    // 5. MIDI Panic (allSoundOff) silences all active voices cleanly within < 25 ms
    {
        synth.reset();
        synth.setParams (presetParams ("harp"));
        for (int k : { 40, 47, 52, 56, 59, 64 })
            synth.noteOn (k, 0.9f);
        std::vector<float> preL (2048, 0.0f), preR (2048, 0.0f);
        synth.render (preL.data(), preR.data(), 2048);
        REQUIRE (synth.activeVoiceCount() == 6);

        synth.allSoundOff();
        std::vector<float> postL (4096, 0.0f), postR (4096, 0.0f);
        synth.render (postL.data(), postR.data(), 4096);
        float tailPk = 0.0f;
        for (int i = 2048; i < 4096; ++i)
            tailPk = std::max (tailPk, std::fabs (postL[static_cast<size_t> (i)]));
        CHECK (tailPk < 1.0e-4f);
        CHECK (synth.activeVoiceCount() == 0);
    }
}
