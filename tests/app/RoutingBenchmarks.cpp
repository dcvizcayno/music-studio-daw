#include "Studio.h"
#include "ui/LookAndFeel.h"
#include "views/FloatingStrip.h"
#include "views/RoutingView.h"

namespace ms::app
{
    void FloatingStrip::show (Studio&, int) {}
}

#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Routing.h>
#include <ms/model/Roles.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

using namespace ms;

namespace
{
    double processCpuSeconds()
    {
       #if JUCE_WINDOWS
        FILETIME creation {}, exit {}, kernel {}, user {};
        if (GetProcessTimes (GetCurrentProcess(), &creation, &exit, &kernel, &user))
        {
            ULARGE_INTEGER k {}, u {};
            k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime;
            u.LowPart = user.dwLowDateTime;   u.HighPart = user.dwHighDateTime;
            return static_cast<double> (k.QuadPart + u.QuadPart) * 1.0e-7;
        }
       #endif
        return 0.0;
    }

    int logicalCores()
    {
       #if JUCE_WINDOWS
        SYSTEM_INFO si {};
        GetSystemInfo (&si);
        return std::max (1, static_cast<int> (si.dwNumberOfProcessors));
       #else
        return 1;
       #endif
    }

    double percentile (std::vector<double> v, double p)
    {
        if (v.empty()) return 0.0;
        std::sort (v.begin(), v.end());
        const size_t idx = std::min (v.size() - 1, static_cast<size_t> (std::floor (p * static_cast<double> (v.size() - 1))));
        return v[idx];
    }

    /** Builds the exact synthetic 26 / 64 / 125 (+ Master) channel project from Mr-Music-Studio-Routing-QA.md. */
    model::Project buildSyntheticProject (int numChannelsExclMaster, bool automateZeroSend)
    {
        model::Project song;
        song.bpm = 120.0;
        song.loopEnabled = true;
        song.loopStartBeat = 0.0;
        song.loopEndBeat = 16.0;

        while (static_cast<int> (song.mixer.size()) <= numChannelsExclMaster)
        {
            model::MixerChannel ch;
            ch.name = "Ch " + std::to_string (song.mixer.size());
            song.mixer.push_back (ch);
        }

        const char* names26[] {
            "Master",
            "Lead Vocal", "Backing Vox 1", "Backing Vox 2", "Vocal Double",
            "Acoustic Guitar", "Electric Guitar", "Lead Guitar", "Bass Guitar", "Sub Bass",
            "Kick", "Snare", "Hi-Hat", "Toms", "Percussion",
            "Piano", "Synth Pad", "Strings", "Mystery Synth",
            "Vocal Bus", "Guitar & Bass Bus", "Drum Bus", "Keys & Orch Bus",
            "Vocal Delay Return", "Room Return", "Shared FX Return", "Music Parent Bus"
        };
        for (int c = 1; c <= std::min (26, numChannelsExclMaster); ++c)
            song.mixer[static_cast<size_t> (c)].name = names26[c];
        // Duplicate names required by QA spec (two identically named channels)
        if (numChannelsExclMaster >= 18)
            song.mixer[3].name = song.mixer[2].name;
        // Explicit role on one channel, unknown on ch 18
        if (numChannelsExclMaster >= 18)
        {
            song.mixer[1].role = "leadVocal";
            song.mixer[18].role.clear();
        }

        // Feed 1..4 -> 19, 5..9 -> 20, 10..14 -> 21, 15..18 -> 22; 19,20 -> 26; rest -> Master (0)
        if (numChannelsExclMaster >= 26)
        {
            for (int c = 1; c <= 4; ++c)   song.mixer[static_cast<size_t> (c)].output = 19;
            for (int c = 5; c <= 9; ++c)   song.mixer[static_cast<size_t> (c)].output = 20;
            for (int c = 10; c <= 14; ++c) song.mixer[static_cast<size_t> (c)].output = 21;
            for (int c = 15; c <= 18; ++c) song.mixer[static_cast<size_t> (c)].output = 22;
            song.mixer[19].output = 26;
            song.mixer[20].output = 26;
            song.mixer[21].output = 0;
            song.mixer[22].output = 0;
            song.mixer[23].output = 0;
            song.mixer[24].output = 0;
            song.mixer[25].output = 0;
            song.mixer[26].output = 0;

            // Sends: 1 -> 23 at -16 dB (0.158489f), 2 -> 23 at 0.0f (-inf), 5 -> 24 muted -12 dB (0.251189f)
            song.mixer[1].sends.push_back ({ 23, 0.158489f, false, false, false });
            song.mixer[2].sends.push_back ({ 23, 0.0f,      false, false, false });
            song.mixer[5].sends.push_back ({ 24, 0.251189f, false, true,  false });
            // Pre-fader & inverted sends
            song.mixer[6].sends.push_back ({ 25, 0.5f, true,  false, false });
            song.mixer[10].sends.push_back ({ 25, 0.35f, false, false, true });
            song.mixer[15].sends.push_back ({ 25, 0.4f, false, false, false });

            // Sidechain from sibling source (ch 10 Kick -> compressor on ch 8 Bass Guitar)
            const auto fxId = song.addEffect (8, "compressor");
            (void) model::routing::setSidechain (song, 8, fxId, 10);
        }

        // Stress channels 27..numChannelsExclMaster
        for (int c = 27; c <= numChannelsExclMaster; ++c)
        {
            auto& ch = song.mixer[static_cast<size_t> (c)];
            ch.output = (c >= 101 && c <= 108) ? 0 : ((c % 4) + 19);
            if (c < 100 && numChannelsExclMaster >= 105 && (c % 5 == 0))
                ch.sends.push_back ({ 105, 0.25f, false, false, false });
        }
        if (numChannelsExclMaster >= 105)
            song.mixer[105].name = "High Return 105";

        // Add active synth instruments & looping pattern so playback generates steady audio & meter motion
        const auto pat = song.addPattern ("Loop");
        song.findPattern (pat)->lengthSteps = 64;   // 16 beats
        const int synthCount = std::min (8, numChannelsExclMaster);
        for (int i = 1; i <= synthCount; ++i)
        {
            const auto inst = song.addInstrument ("Synth " + std::to_string (i), model::InstrumentKind::synth);
            song.findInstrument (inst)->mixerChannel = i;
            for (int b = 0; b < 16; b += 2)
                (void) song.addNote (pat, inst, model::Note { model::invalidId, static_cast<double> (b), 1.5, 48 + i * 3, 0.7f });
        }
        const auto tr = song.addTrack ("Loop MIDI", model::TrackKind::midi);
        (void) song.addPatternClip (tr, pat, 0.0);

        if (automateZeroSend && numChannelsExclMaster >= 23)
        {
            model::AutomationLane lane;
            lane.id = song.newId();
            lane.target = model::AutomationTarget::sendLevel;
            lane.channel = 2;
            lane.sendTarget = 23;
            lane.points = { { 0.0, 0.0f }, { 4.0, 0.5f }, { 8.0, 0.5f } };
            song.automation.push_back (lane);
        }
        return song;
    }

    struct BenchStats
    {
        double cpuPct = 0.0;
        double engineLoadP95Pct = 0.0;
        double callbackP95Ms = 0.0;
        double uiFrameP95Ms = 0.0;
        double uiFrameMaxMs = 0.0;
        int graphPaints = 0;
        int matrixPaints = 0;
        int setProjectCalls = 0;
        int setProjectFromLayout = 0;
        double setProjectAvgMs = 0.0;
    };

    BenchStats measureUiAndAudio (app::Studio& studio, app::RoutingView& view,
                                  int channels, const std::string& mode, const std::string& action)
    {
        BenchStats st;
        const int W = 1675, H = 681;
        view.setSize (W, H);
        const bool isMatrix = (mode == "Matrix");
        const bool isHidden = (mode == "Hidden");
        view.setMatrixMode (isMatrix);
        view.setVisible (! isHidden);

        juce::Image fb (juce::Image::ARGB, W, H, true);
        std::vector<double> uiFrames;
        std::vector<double> cbMs;
        std::vector<double> spMs;

        // Offline audio callback benchmark on ProjectPlayer (48 kHz, 256 samples = 5.3333 ms budget)
        engine::ProjectPlayer player;
        player.prepare (48000.0, 256);
        player.setProject (studio.project());
        player.play();
        juce::AudioBuffer<float> buf (2, 256);
        juce::MidiBuffer emptyMidi;

        const int frames = (channels >= 125) ? 48 : 96;

        // Pre-create a visual group for B17 FoldUnfold benchmarking
        std::string benchGroupId;
        if (action == "FoldUnfold")
        {
            view.setSelectedNodesForTest ({ 1, 2, 3, 4 });
            (void) view.createVisualGroupFromSelection ("Bench Group");
            if (! studio.project().routingView.groups.empty())
                benchGroupId = studio.project().routingView.groups.back().id;
        }

        const auto studioBuildsStart = studio.player().snapshotBuildCount();
        const double cpu0 = processCpuSeconds();
        const auto wall0 = std::chrono::steady_clock::now();

        for (int f = 0; f < frames; ++f)
        {
            // Audio callback
            const auto a0 = std::chrono::steady_clock::now();
            buf.clear();
            player.process (buf.getArrayOfWritePointers(), 2, 256, emptyMidi);
            const auto a1 = std::chrono::steady_clock::now();
            cbMs.push_back (std::chrono::duration<double, std::milli> (a1 - a0).count());

            // UI action + paint (Candidate real production paths!)
            const auto u0 = std::chrono::steady_clock::now();
            const auto bBefore = studio.player().snapshotBuildCount();
            if (action == "MoveAndRelease" && (f % 8 == 0))
            {
                view.startAndCommitNodeMove (1, { (f % 16 == 0) ? 24.0f : -24.0f, 0.0f });
                const auto bAfter = studio.player().snapshotBuildCount();
                st.setProjectFromLayout += static_cast<int> (bAfter - bBefore);
            }
            else if (action == "DragSend" && (f % 2 == 0))
            {
                const float lvl = ((f / 2) % 2 == 0) ? 0.316228f : 0.158489f;
                view.simulateSendDrag (1, 23, lvl, false);
            }
            else if (action == "FoldUnfold" && (f % 8 == 0) && ! benchGroupId.empty())
            {
                (void) view.toggleVisualGroupCollapsed (benchGroupId);
                const auto bAfter = studio.player().snapshotBuildCount();
                st.setProjectFromLayout += static_cast<int> (bAfter - bBefore);
            }
            else if (action == "MoveRackUndo" && (f % 8 == 0))
            {
                if (f % 16 == 0)
                    view.startAndCommitRackMove ({ 48.0f, -20.0f });
                else
                    (void) studio.undo();
                const auto bAfter = studio.player().snapshotBuildCount();
                st.setProjectFromLayout += static_cast<int> (bAfter - bBefore);
            }
            else if (action == "Repatch" && (f == 16 || f == 48 || f == 80))
            {
                const int target = (f == 48) ? 23 : 24;
                if (! studio.project().mixer[1].sends.empty())
                    studio.project().mixer[1].sends[0].target = target;
                const auto s0 = std::chrono::steady_clock::now();
                studio.changed();
                const auto s1 = std::chrono::steady_clock::now();
                spMs.push_back (std::chrono::duration<double, std::milli> (s1 - s0).count());
            }

            if (! isHidden)
            {
                view.tick();
                // Full viewport paint (clipped to W x H like the real screen viewport!)
                juce::Graphics g (fb);
                view.paintEntireComponent (g, true);
                if (isMatrix) ++st.matrixPaints;
                else ++st.graphPaints;
            }
            const auto u1 = std::chrono::steady_clock::now();
            uiFrames.push_back (std::chrono::duration<double, std::milli> (u1 - u0).count());
        }
        st.setProjectCalls = static_cast<int> (studio.player().snapshotBuildCount() - studioBuildsStart);

        const auto wall1 = std::chrono::steady_clock::now();
        const double cpu1 = processCpuSeconds();
        const double wallSec = std::max (1.0e-6, std::chrono::duration<double> (wall1 - wall0).count());
        st.cpuPct = 100.0 * (cpu1 - cpu0) / (wallSec * static_cast<double> (logicalCores()));
        st.callbackP95Ms = percentile (cbMs, 0.95);
        st.engineLoadP95Pct = (st.callbackP95Ms / (256.0 * 1000.0 / 48000.0)) * 100.0;
        st.uiFrameP95Ms = percentile (uiFrames, 0.95);
        st.uiFrameMaxMs = uiFrames.empty() ? 0.0 : *std::max_element (uiFrames.begin(), uiFrames.end());
        if (! spMs.empty())
            st.setProjectAvgMs = std::accumulate (spMs.begin(), spMs.end(), 0.0) / static_cast<double> (spMs.size());
        return st;
    }

    /** Image 5 investigation: verify static zero send vs muted send vs automated zero-to-audible send. */
    void investigateMinusInfSend()
    {
        auto renderReturnPeak = [] (const model::Project& song, double startBeat, int blocks) -> float
        {
            engine::ProjectPlayer player;
            player.prepare (48000.0, 256);
            player.setProject (song);
            player.setPlayheadBeat (startBeat);
            player.play();
            juce::AudioBuffer<float> buf (2, 256);
            juce::MidiBuffer emptyMidi;
            float peak = 0.0f;
            for (int i = 0; i < blocks; ++i)
            {
                buf.clear();
                player.process (buf.getArrayOfWritePointers(), 2, 256, emptyMidi);
                const auto rd = player.takeChannelPeak (23);
                peak = std::max ({ peak, rd.left, rd.right });
            }
            return peak;
        };

        // Isolate ch 2 -> 23 by removing ch 1 -> 23
        auto sStatic = buildSyntheticProject (26, false);
        sStatic.mixer[1].sends.clear();
        const float peakStaticZero = renderReturnPeak (sStatic, 0.0, 64);

        auto sAuto = buildSyntheticProject (26, true);
        sAuto.mixer[1].sends.clear();
        const float peakAutoAtBeat0 = renderReturnPeak (sAuto, 0.0, 16);
        const float peakAutoAtBeat4 = renderReturnPeak (sAuto, 4.0, 64);

        auto sMuted = sStatic;
        sMuted.mixer[2].sends[0].level = 0.251189f;
        sMuted.mixer[2].sends[0].muted = true;
        const float peakMuted = renderReturnPeak (sMuted, 0.0, 64);

        std::cout << "IMAGE5_INVESTIGATION:"
                  << " static_zero_return_peak=" << peakStaticZero
                  << " muted_12db_return_peak=" << peakMuted
                  << " automated_zero_at_beat0=" << peakAutoAtBeat0
                  << " automated_zero_at_beat4=" << peakAutoAtBeat4 << "\n";
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    ms::ui::StudioLookAndFeel laf;
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);

    const std::string stage = (argc > 1) ? argv[1] : "Baseline";
    const std::string outPath = (argc > 2) ? argv[2] : "";
    std::ofstream csv;
    if (! outPath.empty())
    {
        csv.open (outPath);
        csv << "case_id,channels,stage,mode,action,cpu_pct,engine_load_p95_pct,callback_p95_ms,ui_frame_p95_ms,ui_frame_max_ms,graph_paints,matrix_paints,setProject_total,setProject_from_layout,setProject_avg_ms\n";
    }

    investigateMinusInfSend();

    struct Case { const char* id; int ch; const char* mode; const char* action; };
    const std::vector<Case> cases {
        { "B04",  26, "Hidden", "Loop" },
        { "B05",  26, "Graph",  "Loop" },
        { "B06",  26, "Matrix", "Loop" },
        { "B09",  26, "Graph",  "MoveAndRelease" },
        { "B10",  26, "Graph",  "DragSend" },
        { "B14",  26, "Graph",  "Repatch" },
        { "B17",  26, "Graph",  "FoldUnfold" },
        { "B18",  26, "Graph",  "MoveRackUndo" },
        { "B04",  64, "Hidden", "Loop" },
        { "B05",  64, "Graph",  "Loop" },
        { "B06",  64, "Matrix", "Loop" },
        { "B09",  64, "Graph",  "MoveAndRelease" },
        { "B10",  64, "Graph",  "DragSend" },
        { "B17",  64, "Graph",  "FoldUnfold" },
        { "B18",  64, "Graph",  "MoveRackUndo" },
        { "B04", 125, "Hidden", "Loop" },
        { "B05", 125, "Graph",  "Loop" },
        { "B06", 125, "Matrix", "Loop" },
        { "B09", 125, "Graph",  "MoveAndRelease" },
        { "B10", 125, "Graph",  "DragSend" },
        { "B17", 125, "Graph",  "FoldUnfold" },
        { "B18", 125, "Graph",  "MoveRackUndo" },
    };

    for (const auto& c : cases)
    {
        app::Studio studio;
        studio.newSongFrom (buildSyntheticProject (c.ch, false));
        app::RoutingView view (studio);
        const auto r = measureUiAndAudio (studio, view, c.ch, c.mode, c.action);
        std::cout << std::fixed << std::setprecision (3)
                  << c.id << " [" << c.ch << "ch " << stage << " " << c.mode << " " << c.action << "] "
                  << "ui_p95=" << r.uiFrameP95Ms << "ms ui_max=" << r.uiFrameMaxMs << "ms "
                  << "cb_p95=" << r.callbackP95Ms << "ms eng_p95=" << r.engineLoadP95Pct << "% "
                  << "cpu=" << r.cpuPct << "% setProj=" << r.setProjectCalls
                  << " (layout=" << r.setProjectFromLayout << ", avg=" << r.setProjectAvgMs << "ms)\n";
        if (csv.is_open())
        {
            csv << c.id << "," << c.ch << "," << stage << "," << c.mode << "," << c.action << ","
                << r.cpuPct << "," << r.engineLoadP95Pct << "," << r.callbackP95Ms << ","
                << r.uiFrameP95Ms << "," << r.uiFrameMaxMs << ","
                << r.graphPaints << "," << r.matrixPaints << ","
                << r.setProjectCalls << "," << r.setProjectFromLayout << "," << r.setProjectAvgMs << "\n";
        }
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    return 0;
}
