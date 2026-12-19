// Gate P real-time callback & CPU benchmark harness for Mr Instruments (ADR-0207).
// Runs actual supplied 60-second MIDI fixtures at 48 kHz / 128 frames (2.667 ms deadline)
// across dry & matched FX, idle 1/8/16/32 instances, and 16-track stress, printing real measured
// callback histograms (p50, p95, p99, max ms, deadline misses, active voices, steals, peak dBFS).

#include <ms/dsp/MrInstrumentEngine.h>
#include <ms/model/MrInstruments.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

using namespace ms::dsp::mrinstruments;
namespace mi = ms::model::instruments;

namespace
{
    struct TimedEvent
    {
        int sample = 0;
        juce::MidiMessage msg;
    };

    std::vector<TimedEvent> loadMidiEvents (const juce::File& file, double sr, double bpm = 120.0)
    {
        std::vector<TimedEvent> out;
        juce::FileInputStream in (file);
        juce::MidiFile mf;
        if (! in.openedOk() || ! mf.readFrom (in))
            return out;
        const short ppq = mf.getTimeFormat();
        const double secPerTick = (ppq > 0) ? (60.0 / (bpm * static_cast<double> (ppq))) : 0.001;
        for (int t = 0; t < mf.getNumTracks(); ++t)
        {
            const auto* seq = mf.getTrack (t);
            if (seq == nullptr) continue;
            for (int i = 0; i < seq->getNumEvents(); ++i)
            {
                const auto& ev = seq->getEventPointer (i)->message;
                if (ev.isNoteOnOrOff() || ev.isController() || ev.isPitchWheel())
                    out.push_back ({ static_cast<int> (std::llround (ev.getTimeStamp() * secPerTick * sr)), ev });
            }
        }
        std::sort (out.begin(), out.end(), [] (const TimedEvent& a, const TimedEvent& b) { return a.sample < b.sample; });
        return out;
    }

    EngineParams paramsForLead (const std::string& familyId, bool fxOn)
    {
        const auto st = mi::defaultStateForFamily (familyId);
        const auto* def = mi::findLeadByFamily (familyId);
        EngineParams p;
        if (def != nullptr)
        {
            p.engine = static_cast<EngineType> (std::clamp (static_cast<int> (def->renderer), 0, 5));
            p.family = static_cast<FamilyArchetype> (static_cast<int> (def->editor));
            p.voiceCap = def->ecoVoices;
        }
        p.macros = st.macros;
        p.ampAttack = st.ampAttack; p.ampDecay = st.ampDecay; p.ampSustain = st.ampSustain; p.ampRelease = st.ampRelease;
        p.voiceCutoffHz = st.voiceCutoffHz; p.voiceResonance = st.voiceResonance;
        p.postFilterOn = fxOn && st.postFilterOn;
        p.postFilterMode = static_cast<int> (st.postFilter);
        p.postFilterCutoffHz = st.postFilterCutoffHz;
        p.echoOn = fxOn && (st.echoOn || familyId == "mr.neon-mile");
        p.echoMix = fxOn ? std::max (st.echoMix, 0.22f) : 0.0f;
        p.spaceOn = fxOn;
        p.spaceMix = fxOn ? std::max (st.spaceMix, 0.20f) : 0.0f;
        p.dynamicsOn = fxOn;
        p.dynamicsMode = 1;
        p.dynamicsDrive = fxOn ? std::max (st.dynamicsDrive, 0.18f) : 0.0f;
        return p;
    }

    struct RunStats
    {
        double p50Ms = 0.0, p95Ms = 0.0, p99Ms = 0.0, maxMs = 0.0, meanCpuPct = 0.0;
        int misses = 0, peakVoices = 0;
        std::uint64_t steals = 0;
        float peakDbfs = -120.0f;
        bool wakeOk = true;
    };

    RunStats runScenario (const std::string& familyId, const std::vector<TimedEvent>& events, bool fxOn, int instances, double sr = 48000.0, int frames = 128)
    {
        const int totalFrames = static_cast<int> (sr * 60.0);
        const int blocks = totalFrames / frames;
        const double deadlineMs = (static_cast<double> (frames) / sr) * 1000.0;

        std::vector<std::unique_ptr<MrInstrumentEngine>> engs;
        for (int i = 0; i < instances; ++i)
        {
            auto e = std::make_unique<MrInstrumentEngine>();
            e->prepare (sr, frames);
            e->setParams (paramsForLead (familyId, fxOn));
            engs.push_back (std::move (e));
        }

        std::vector<float> L (static_cast<size_t> (frames), 0.0f);
        std::vector<float> R (static_cast<size_t> (frames), 0.0f);
        std::vector<double> timesMs;
        timesMs.reserve (static_cast<size_t> (blocks));

        size_t evIdx = 0;
        RunStats st;
        float peakLin = 0.0f;
        double totalMs = 0.0;

        for (int b = 0; b < blocks; ++b)
        {
            const int bStart = b * frames;
            const int bEnd = bStart + frames;
            std::fill (L.begin(), L.end(), 0.0f);
            std::fill (R.begin(), R.end(), 0.0f);

            const auto t0 = std::chrono::steady_clock::now();
            while (evIdx < events.size() && events[evIdx].sample < bEnd)
            {
                const auto& m = events[evIdx++].msg;
                for (auto& e : engs)
                {
                    if (m.isNoteOn())
                    {
                        if (m.getVelocity() == 0) e->noteOff (m.getNoteNumber());
                        else                      e->noteOn (m.getNoteNumber(), m.getFloatVelocity());
                    }
                    else if (m.isNoteOff()) e->noteOff (m.getNoteNumber());
                    else if (m.isSustainPedalOn()) e->setSustainPedal (true);
                    else if (m.isSustainPedalOff()) e->setSustainPedal (false);
                    else if (m.isPitchWheel()) e->setPitchBendSemitones (((m.getPitchWheelValue() - 8192.0f) / 8192.0f) * 2.0f);
                }
            }
            for (auto& e : engs)
                e->render (L.data(), R.data(), frames);
            const auto t1 = std::chrono::steady_clock::now();

            const double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
            timesMs.push_back (ms);
            totalMs += ms;
            if (ms > deadlineMs) ++st.misses;

            int vSum = 0;
            for (const auto& e : engs) vSum += e->activeVoiceCount();
            st.peakVoices = std::max (st.peakVoices, vSum);
            for (int i = 0; i < frames; ++i)
                peakLin = std::max ({ peakLin, std::abs (L[static_cast<size_t> (i)]), std::abs (R[static_cast<size_t> (i)]) });
        }

        for (const auto& e : engs) st.steals += e->stealCount();
        std::sort (timesMs.begin(), timesMs.end());
        auto pct = [&] (double q) { return timesMs[std::min (timesMs.size() - 1, static_cast<size_t> (q * static_cast<double> (timesMs.size())))]; };
        st.p50Ms = pct (0.50);
        st.p95Ms = pct (0.95);
        st.p99Ms = pct (0.99);
        st.maxMs = timesMs.back();
        st.meanCpuPct = (totalMs / 60000.0) * 100.0;
        st.peakDbfs = peakLin > 1.0e-6f ? 20.0f * std::log10 (peakLin) : -120.0f;
        return st;
    }
}

int main (int argc, char** argv)
{
    const juce::File midiDir = argc > 1 ? juce::File (argv[1]) : juce::File::getCurrentWorkingDirectory();
    struct Pilot { const char* id; const char* family; const char* midi; };
    const Pilot pilots[] {
        { "P03", "mr.pocket",    "Pocket.mid" },
        { "P01", "mr.ivory",     "Ivory.mid" },
        { "P20", "mr.neon-mile", "Neon-Mile.mid" },
        { "P02", "mr.cedar",     "Cedar.mid" },
        { "P09", "mr.live-room", "Live-Room.mid" },
        { "WAKE","mr.neon-mile", "Wake.mid" }
    };

    std::cout << "Scenario,ID,FX,Run,Instances,MeanCpuPct,p50_ms,p95_ms,p99_ms,max_ms,DeadlineFracP99,Misses,PeakVoices,Steals,Peak_dBFS\n";
    for (const auto& pl : pilots)
    {
        const auto evs = loadMidiEvents (midiDir.getChildFile (pl.midi), 48000.0);
        if (evs.empty())
        {
            std::cerr << "Warning: empty/missing MIDI " << pl.midi << "\n";
            continue;
        }
        const int runs = (std::string (pl.id) == "P03" || std::string (pl.id) == "P01" || std::string (pl.id) == "P20") ? 3 : 1;
        for (const bool fx : { false, true })
        {
            for (int r = 1; r <= runs; ++r)
            {
                const auto st = runScenario (pl.family, evs, fx, 1);
                std::cout << "B," << pl.id << "," << (fx ? "matched" : "dry") << "," << r << ",1,"
                          << std::fixed << std::setprecision (3) << st.meanCpuPct << ","
                          << st.p50Ms << "," << st.p95Ms << "," << st.p99Ms << "," << st.maxMs << ","
                          << (st.p99Ms / 2.6667 * 100.0) << "%," << st.misses << "," << st.peakVoices << ","
                          << st.steals << "," << std::setprecision (1) << st.peakDbfs << "\n";
            }
        }
    }

    // Idle 1, 8, 16, 32 instances (Scenario A)
    const std::vector<TimedEvent> noEvs;
    for (const int n : { 1, 8, 16, 32 })
    {
        const auto st = runScenario ("mr.neon-mile", noEvs, true, n);
        std::cout << "A,IDLE,matched,1," << n << ","
                  << std::fixed << std::setprecision (4) << st.meanCpuPct << ","
                  << st.p50Ms << "," << st.p95Ms << "," << st.p99Ms << "," << st.maxMs << ","
                  << (st.p99Ms / 2.6667 * 100.0) << "%," << st.misses << "," << st.peakVoices << ","
                  << st.steals << "," << std::setprecision (1) << st.peakDbfs << "\n";
    }

    // 16-instance dense Neon-Mile stress (Scenario D)
    if (const auto neonEvs = loadMidiEvents (midiDir.getChildFile ("Neon-Mile.mid"), 48000.0); ! neonEvs.empty())
    {
        const auto st = runScenario ("mr.neon-mile", neonEvs, true, 16);
        std::cout << "D,P20_16x,matched,1,16,"
                  << std::fixed << std::setprecision (3) << st.meanCpuPct << ","
                  << st.p50Ms << "," << st.p95Ms << "," << st.p99Ms << "," << st.maxMs << ","
                  << (st.p99Ms / 2.6667 * 100.0) << "%," << st.misses << "," << st.peakVoices << ","
                  << st.steals << "," << std::setprecision (1) << st.peakDbfs << "\n";
    }
    return 0;
}
