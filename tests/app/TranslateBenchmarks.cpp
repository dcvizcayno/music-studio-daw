#include <ms/dsp/ControlRoom.h>
#include <ms/dsp/TranslateMonitor.h>
#include <ms/dsp/TranslateProfiles.h>
#include <ms/engine/EngineProcessor.h>
#include <ms/model/Project.h>

#include "TranslationAnalysis.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    struct BenchStats
    {
        double avgUs = 0.0;
        double p95Us = 0.0;
        double p99Us = 0.0;
        double maxUs = 0.0;
        double budgetPct = 0.0;
        int overruns = 0;
    };

    BenchStats summarize (std::vector<double>& samplesUs, double budgetUs)
    {
        BenchStats s;
        if (samplesUs.empty())
            return s;
        std::sort (samplesUs.begin(), samplesUs.end());
        const double sum = std::accumulate (samplesUs.begin(), samplesUs.end(), 0.0);
        s.avgUs = sum / static_cast<double> (samplesUs.size());
        auto pct = [&] (double p) -> double
        {
            const auto idx = std::min<std::size_t> (samplesUs.size() - 1,
                                                    static_cast<std::size_t> (std::floor (p * static_cast<double> (samplesUs.size() - 1))));
            return samplesUs[idx];
        };
        s.p95Us = pct (0.95);
        s.p99Us = pct (0.99);
        s.maxUs = samplesUs.back();
        s.budgetPct = (budgetUs > 0.0) ? (s.avgUs / budgetUs * 100.0) : 0.0;
        for (double v : samplesUs)
            if (v > budgetUs)
                ++s.overruns;
        return s;
    }

    BenchStats runScenario (const std::string& scenarioId, double sr, int blockSize, int numBlocks)
    {
        juce::TimeSliceThread disk ("bench-disk");
        disk.startThread();

        ms::engine::EngineProcessor eng (disk);
        eng.prepare (sr, blockSize, 0, 4);

        ms::model::Project proj;
        proj.bpm = 124.0;
        proj.loopEnabled = true;
        proj.loopStartBeat = 0.0;
        proj.loopEndBeat = 8.0;
        eng.projectPlayer().setProject (proj);

        // Prepare a 12 s stereo 44.1 kHz reference buffer (exercises resampling at 48 & 96 kHz!)
        auto ref = std::make_unique<ms::dsp::TranslateReferenceBuffer>();
        ref->sampleRate = 44100.0;
        ref->matchGainLinear = 0.70794578f;
        ref->generation = 1;
        const int refFrames = static_cast<int> (ref->sampleRate * 12.0);
        ref->left.resize (static_cast<std::size_t> (refFrames));
        ref->right.resize (static_cast<std::size_t> (refFrames));
        for (int i = 0; i < refFrames; ++i)
        {
            const double t = static_cast<double> (i) / ref->sampleRate;
            ref->left[static_cast<std::size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * kPi * 330.0 * t));
            ref->right[static_cast<std::size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * kPi * 440.0 * t));
        }
        eng.setTranslateReference (std::move (ref));

        ms::dsp::ControlRoomState cs;
        cs.enabled = (scenarioId == "B8" || scenarioId == "B9");
        cs.roomEqEnabled = (scenarioId == "B8" || scenarioId == "B9");
        cs.lowGainDb = 2.0f;
        cs.cueEnabled = (scenarioId == "B8" || scenarioId == "B9");
        cs.cueOutputPair = 1;
        eng.setControlRoom (cs);

        ms::dsp::TranslateControlState ts;
        if (scenarioId == "B0")
        {
            ts.open = false; ts.active = false;
        }
        else if (scenarioId == "B1")
        {
            ts.open = true; ts.active = false;
        }
        else if (scenarioId == "B2")
        {
            ts.open = true; ts.active = true;
            ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::fullRange).profile;
        }
        else if (scenarioId == "B3" || scenarioId == "B4" || scenarioId == "B8" || scenarioId == "B9")
        {
            ts.open = true; ts.active = true;
            ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
            ts.profile.matchLevels = (scenarioId != "B3");
        }
        else if (scenarioId == "B5" || scenarioId == "B6")
        {
            ts.open = true; ts.active = true;
            ts.source = ms::dsp::TranslateSource::reference;
            ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
            ts.profile.matchLevels = true;
        }
        else if (scenarioId == "B7")
        {
            ts.open = true; ts.active = true;
            ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::car).profile;
            ts.profile.matchLevels = true;
        }
        eng.setTranslateState (ts);

        ms::app::TranslationAnalysis analysis;
        ms::dsp::TranslateMonitor::AnalysisTap tap;
        const bool runAnalysis = (scenarioId == "B4" || scenarioId == "B6" || scenarioId == "B7" || scenarioId == "B8" || scenarioId == "B9");
        if (runAnalysis)
            analysis.setRunning (true);

        eng.projectPlayer().play();

        std::vector<float> c0 (static_cast<std::size_t> (blockSize), 0.0f);
        std::vector<float> c1 (static_cast<std::size_t> (blockSize), 0.0f);
        std::vector<float> c2 (static_cast<std::size_t> (blockSize), 0.0f);
        std::vector<float> c3 (static_cast<std::size_t> (blockSize), 0.0f);
        float* outs[4] = { c0.data(), c1.data(), c2.data(), c3.data() };

        // Warmup 32 blocks
        for (int b = 0; b < 32; ++b)
            eng.process (nullptr, 0, outs, 4, blockSize);

        std::vector<double> timesUs;
        timesUs.reserve (static_cast<std::size_t> (numBlocks));
        const int blocksPerUiTick = std::max (1, static_cast<int> (std::lround (sr / (blockSize * 25.0))));

        for (int b = 0; b < numBlocks; ++b)
        {
            if (scenarioId == "B7" && (b % blocksPerUiTick == 0))
            {
                ts.profile.lowCutHz = 20.0f + static_cast<float> ((b * 13) % 500);
                ts.profile.bassDb = -6.0f + static_cast<float> ((b % 120)) * 0.1f;
                eng.setTranslateState (ts);
            }
            if (scenarioId == "B9" && (b % (blocksPerUiTick * 2) == 0))
            {
                ts.source = (ts.source == ms::dsp::TranslateSource::mix)
                                ? ms::dsp::TranslateSource::reference
                                : ms::dsp::TranslateSource::mix;
                eng.setTranslateState (ts);
            }

            const auto t0 = std::chrono::steady_clock::now();
            eng.process (nullptr, 0, outs, 4, blockSize);
            const auto t1 = std::chrono::steady_clock::now();
            timesUs.push_back (std::chrono::duration<double, std::micro> (t1 - t0).count());

            if (runAnalysis && (b % blocksPerUiTick == 0))
            {
                if (eng.readTranslateAnalysisTap (tap, ms::app::TranslationAnalysis::fftSize) > 0)
                    analysis.submit (std::move (tap), ts.profile, ts.active, scenarioId == "B6" || scenarioId == "B9");
            }
        }

        analysis.setRunning (false);
        disk.stopThread (2000);
        const double budgetUs = static_cast<double> (blockSize) / sr * 1.0e6;
        return summarize (timesUs, budgetUs);
    }
}

int main (int argc, char** argv)
{
    std::string outPath;
    if (argc >= 2)
        outPath = argv[1];

    const std::vector<std::string> scenarios = { "B0", "B1", "B2", "B3", "B4", "B5", "B6", "B7", "B8", "B9" };
    const std::vector<std::pair<double, int>> configs = {
        { 48000.0, 128 },
        { 44100.0, 128 },
        { 96000.0, 256 },
        { 48000.0, 32 },
        { 48000.0, 512 },
        { 48000.0, 2048 }
    };

    std::ofstream csv;
    if (! outPath.empty())
    {
        csv.open (outPath, std::ios::out | std::ios::trunc);
        csv << "scenario,sample_rate_hz,buffer_frames,budget_us,avg_us,p95_us,p99_us,max_us,audio_load_pct,overruns,mode\n";
    }

    std::cout << "Mr Translate Release Offline Callback Benchmark Harness (ADR-0200)\n";
    for (const auto& [sr, buf] : configs)
    {
        const double budgetUs = static_cast<double> (buf) / sr * 1.0e6;
        const int blocks = (buf <= 128) ? 800 : 300;
        for (const auto& sc : scenarios)
        {
            const auto st = runScenario (sc, sr, buf, blocks);
            std::printf ("%-3s @ %5.0f Hz / %4d f (budget %7.1f us): avg=%6.2f us  p95=%6.2f us  p99=%6.2f us  max=%6.2f us  load=%5.2f%%  overruns=%d\n",
                         sc.c_str(), sr, buf, budgetUs, st.avgUs, st.p95Us, st.p99Us, st.maxUs, st.budgetPct, st.overruns);
            if (csv.is_open())
            {
                csv << sc << "," << static_cast<int> (sr) << "," << buf << ","
                    << std::fixed << std::setprecision (2) << budgetUs << ","
                    << st.avgUs << "," << st.p95Us << "," << st.p99Us << "," << st.maxUs << ","
                    << st.budgetPct << "," << st.overruns << ",offline_release_harness\n";
            }
        }
    }
    return 0;
}
