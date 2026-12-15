#include "PlayableInstrument.h"

#include <ms/engine/ProjectPlayer.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <cmath>
#include <vector>

using namespace ms;
using Catch::Approx;

namespace
{
    struct TempDir
    {
        juce::File dir;
        TempDir()
            : dir (juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("ms-f09-inst-" + juce::Uuid().toString()))
        {
            (void) dir.createDirectory();
        }
        ~TempDir() { (void) dir.deleteRecursively(); }
    };

    juce::File writeSineWav (const juce::File& file, double freqHz, double seconds = 0.4, double sr = 48000.0)
    {
        (void) file.getParentDirectory().createDirectory();
        (void) file.deleteFile();
        const int frames = static_cast<int> (std::lround (seconds * sr));
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float s = static_cast<float> (0.6 * std::sin (6.283185307179586 * freqHz * i / sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = file.createOutputStream();
        REQUIRE (out != nullptr);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file;
    }

    double goertzelMag (const std::vector<float>& x, int start, int count, double targetHz, double sr = 48000.0)
    {
        if (count <= 0 || start + count > static_cast<int> (x.size()))
            return 0.0;
        const double omega = 6.283185307179586 * targetHz / sr;
        const double coeff = 2.0 * std::cos (omega);
        double s0 = 0.0, s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < count; ++i)
        {
            s0 = x[static_cast<size_t> (start + i)] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return std::sqrt (std::max (0.0, power)) * 2.0 / static_cast<double> (count);
    }

    std::vector<float> renderLiveMidi (engine::ProjectPlayer& player, model::Id instId,
                                       const std::vector<std::pair<int, juce::MidiMessage>>& events,
                                       int totalSamples)
    {
        player.setLiveInstrument (instId);
        std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
        constexpr int block = 256;
        for (int pos = 0; pos < totalSamples; pos += block)
        {
            const int n = std::min (block, totalSamples - pos);
            juce::MidiBuffer midi;
            for (const auto& [at, msg] : events)
                if (at >= pos && at < pos + n)
                    midi.addEvent (msg, at - pos);
            float* chans[2] { l.data() + pos, r.data() + pos };
            player.process (chans, 2, n, midi);
        }
        return l;
    }
}

TEST_CASE ("F09 Playable Instrument: soft/hard layers, two round robins, sustain, note-off release and portable package", "[sampler][f09]")
{
    TempDir tmp;
    // Distinct frequencies so every layer, round-robin take, and release sample is unambiguously measurable!
    const auto softRr1 = writeSineWav (tmp.dir.getChildFile ("soft_rr1.wav"), 300.0, 0.35);
    const auto softRr2 = writeSineWav (tmp.dir.getChildFile ("soft_rr2.wav"), 500.0, 0.35);
    const auto hardLayer = writeSineWav (tmp.dir.getChildFile ("hard.wav"), 900.0, 0.35);
    const auto releaseSample = writeSineWav (tmp.dir.getChildFile ("release.wav"), 1500.0, 0.10);

    model::SamplerSettings settings;
    settings.oneShot = false;
    settings.attack = 0.0f;
    settings.decay = 0.0f;
    settings.sustain = 1.0f;
    settings.release = 0.02f;
    settings.zones = {
        { softRr1.getFullPathName().toStdString(),       60, 48, 72,  1,  64, 1, false, 0.0f, 0.0f },
        { softRr2.getFullPathName().toStdString(),       60, 48, 72,  1,  64, 1, false, 0.0f, 0.0f },
        { hardLayer.getFullPathName().toStdString(),     60, 48, 72, 65, 127, 0, false, 0.0f, 0.0f },
        { releaseSample.getFullPathName().toStdString(), 60, 48, 72,  1, 127, 0, true,  0.0f, 0.0f }
    };

    auto verifyInstrument = [] (const model::SamplerSettings& s)
    {
        model::Project song;
        const auto instId = song.addInstrument ("Original Multi-Zone", model::InstrumentKind::sampler);
        auto* inst = song.findInstrument (instId);
        REQUIRE (inst != nullptr);
        inst->sampler = s;
        inst->mixerChannel = 0;

        engine::ProjectPlayer player;
        player.prepare (48000.0, 256);
        player.setProject (song);

        // 1. Key boundary: key 36 is outside [48..72] -> silence.
        {
            const auto out = renderLiveMidi (player, instId, { { 0, juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100) } }, 4096);
            float peak = 0.0f;
            for (float v : out) peak = std::max (peak, std::abs (v));
            CHECK (peak < 1.0e-5f);
        }

        // 2. Soft layer velocity (vel 45 <= 64) + 2 Round Robins strictly alternate: RR1 (300 Hz) -> RR2 (500 Hz) -> RR1 (300 Hz).
        {
            const auto hit1 = renderLiveMidi (player, instId, {
                { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 45) },
                { 4096, juce::MidiMessage::noteOff (1, 60) }
            }, 6144);
            CHECK (goertzelMag (hit1, 256, 2048, 300.0) > goertzelMag (hit1, 256, 2048, 500.0) * 5.0);
            CHECK (goertzelMag (hit1, 256, 2048, 300.0) > goertzelMag (hit1, 256, 2048, 900.0) * 5.0);

            const auto hit2 = renderLiveMidi (player, instId, {
                { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 45) },
                { 4096, juce::MidiMessage::noteOff (1, 60) }
            }, 6144);
            CHECK (goertzelMag (hit2, 256, 2048, 500.0) > goertzelMag (hit2, 256, 2048, 300.0) * 5.0);

            const auto hit3 = renderLiveMidi (player, instId, {
                { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 45) },
                { 4096, juce::MidiMessage::noteOff (1, 60) }
            }, 10240);
            CHECK (goertzelMag (hit3, 256, 2048, 300.0) > goertzelMag (hit3, 256, 2048, 500.0) * 5.0);
        }

        // 3. Hard layer velocity (vel 110 >= 65) plays 900 Hz, AND note-off triggers 1500 Hz release sample!
        {
            const auto out = renderLiveMidi (player, instId, {
                { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) },
                { 4096, juce::MidiMessage::noteOff (1, 60) }
            }, 12288);
            // Before note-off: 900 Hz hard layer dominates, no 1500 Hz release yet.
            CHECK (goertzelMag (out, 256, 2048, 900.0) > 0.1);
            CHECK (goertzelMag (out, 256, 2048, 1500.0) < 0.01);
            // After note-off (sample 4096+): 1500 Hz release sample sounds cleanly!
            CHECK (goertzelMag (out, 5120, 2048, 1500.0) > 0.05);
        }

        // 4. Sustain pedal (CC 64 down) holds note across note-off; release sample triggers only when CC 64 lifts!
        {
            const auto out = renderLiveMidi (player, instId, {
                { 0, juce::MidiMessage::controllerEvent (1, 64, 127) },
                { 256, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) },
                { 2048, juce::MidiMessage::noteOff (1, 60) },
                { 6144, juce::MidiMessage::controllerEvent (1, 64, 0) }
            }, 12288);
            // While sustain pedal held (samples 3000..5048): 900 Hz continues, NO 1500 Hz release yet.
            CHECK (goertzelMag (out, 3000, 2048, 900.0) > 0.1);
            CHECK (goertzelMag (out, 3000, 2048, 1500.0) < 0.01);
            // After sustain pedal lifts (samples 7168..9216): 1500 Hz release sample plays!
            CHECK (goertzelMag (out, 7168, 2048, 1500.0) > 0.05);
        }
    };

    // Verify original mapped instrument directly.
    verifyInstrument (settings);

    // Save portable .msinstrument package, delete ALL original source WAVs, reload into clean folder & verify!
    const auto pkg = tmp.dir.getChildFile ("OriginalInstrument.msinstrument");
    REQUIRE (app::playableInstrument::savePackage ("Original Multi-Zone", settings, pkg).ok());
    REQUIRE (softRr1.deleteFile());
    REQUIRE (softRr2.deleteFile());
    REQUIRE (hardLayer.deleteFile());
    REQUIRE (releaseSample.deleteFile());

    std::string loadedName;
    model::SamplerSettings loadedSettings;
    const auto extractDir = tmp.dir.getChildFile ("reopened_pkg");
    REQUIRE (app::playableInstrument::loadPackage (pkg, extractDir, loadedName, loadedSettings).ok());
    CHECK (loadedName == "Original Multi-Zone");
    CHECK (loadedSettings.zones.size() == 4);
    verifyInstrument (loadedSettings);
}

TEST_CASE ("F09 Auto-sampler estimates size, captures permitted synth, refuses blocked plugins and cancels cleanly", "[sampler][f09]")
{
    TempDir tmp;
    model::Project song;
    const auto synthId = song.addInstrument ("Warm Keys", model::InstrumentKind::synth);
    const auto blockedId = song.addInstrument ("Blocked Synth", model::InstrumentKind::plugin, "/fake/blocked.vst3");
    const auto instrumentsBefore = song.instruments;

    app::playableInstrument::AutoSampleConfig cfg;
    cfg.lowKey = 48;
    cfg.highKey = 60;
    cfg.keyStep = 12;                 // 2 keys: C3, C4
    cfg.velocities = { 55, 115 };     // 2 velocity layers
    cfg.roundRobins = 2;              // 2 round robins
    cfg.captureRelease = true;        // + 2 release samples
    cfg.noteHoldSeconds = 0.12;
    cfg.releaseTailSeconds = 0.08;

    const auto est = app::playableInstrument::estimateCapture (cfg);
    CHECK (est.rootKeys == 2);
    CHECK (est.velocityLayers == 2);
    CHECK (est.roundRobins == 2);
    CHECK (est.totalFiles == 10);   // 2*2*2 main + 2 release
    CHECK (est.estimatedBytes > 100000);

    // Blocked/quarantined plugin is explicitly refused.
    const auto blockErr = app::playableInstrument::checkCapturePermitted (
        song, blockedId, [] (const std::string& p) { return p == "/fake/blocked.vst3"; });
    CHECK (! blockErr.empty());

    // Cooperative cancel cleans up partial outputs and leaves existing instruments 100% untouched.
    {
        std::atomic<bool> cancelFlag { true };
        bool wasCancelled = false;
        model::SamplerSettings out;
        const auto cancelDir = tmp.dir.getChildFile ("cancelled_capture");
        const auto r = app::playableInstrument::captureInstrument (
            song, synthId, cfg, cancelDir, out, &wasCancelled, {}, &cancelFlag);
        CHECK (r.failed());
        CHECK (wasCancelled);
        CHECK_FALSE (cancelDir.exists());
        CHECK (song.instruments == instrumentsBefore);
    }

    // Full capture of permitted built-in synth produces a standalone multi-zone instrument with finite audio.
    {
        model::SamplerSettings captured;
        int progressCalls = 0;
        const auto capDir = tmp.dir.getChildFile ("captured_keys");
        const auto r = app::playableInstrument::captureInstrument (
            song, synthId, cfg, capDir, captured, nullptr,
            [&] (int, int, const juce::String&) { ++progressCalls; });
        REQUIRE (r.ok());
        CHECK (progressCalls >= 8);
        CHECK (captured.zones.size() == 10);
        CHECK (song.instruments == instrumentsBefore);   // source song was never mutated

        // Save and reopen portable package independent of original synth!
        const auto pkg = tmp.dir.getChildFile ("WarmKeysSampled.msinstrument");
        REQUIRE (app::playableInstrument::savePackage ("Warm Keys (Sampled)", captured, pkg).ok());
        REQUIRE (capDir.deleteRecursively());

        std::string reopenedName;
        model::SamplerSettings reopened;
        REQUIRE (app::playableInstrument::loadPackage (pkg, tmp.dir.getChildFile ("unpacked_keys"), reopenedName, reopened).ok());
        CHECK (reopened.zones.size() == 10);

        model::Project freshSong;
        const auto freshId = freshSong.addInstrument (reopenedName, model::InstrumentKind::sampler);
        freshSong.findInstrument (freshId)->sampler = reopened;
        freshSong.findInstrument (freshId)->mixerChannel = 0;
        engine::ProjectPlayer player;
        player.prepare (48000.0, 256);
        player.setProject (freshSong);
        const auto audio = renderLiveMidi (player, freshId, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) } }, 4096);
        float peak = 0.0f;
        for (float v : audio)
        {
            CHECK (std::isfinite (v));
            peak = std::max (peak, std::abs (v));
        }
        CHECK (peak > 0.01f);
    }
}
