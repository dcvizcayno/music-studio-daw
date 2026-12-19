#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "Export.h"
#include "MasterAnalysis.h"

#include <ms/dsp/ControlRoom.h>
#include <ms/dsp/TranslateMonitor.h>
#include <ms/model/Mastering.h>
#include <ms/model/Project.h>

#include <cmath>
#include <vector>

namespace
{
    juce::File makeDeterministicFixtureWav (const juce::File& file)
    {
        constexpr double sr = 48000.0;
        constexpr int frames = 48000 * 2;
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            buf.setSample (0, i, 0.25f * static_cast<float> (std::sin (2.0 * 3.14159265358979323846 * 220.0 * t)));
            buf.setSample (1, i, 0.20f * static_cast<float> (std::sin (2.0 * 3.14159265358979323846 * 330.0 * t)));
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out (file.createOutputStream());
        REQUIRE (out != nullptr);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions{}
                                                    .withSampleRate (sr)
                                                    .withNumChannels (2)
                                                    .withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (buf, 0, frames);
        return file;
    }

    juce::AudioBuffer<float> readWholeWav (const juce::File& file)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (file));
        REQUIRE (r != nullptr);
        juce::AudioBuffer<float> buf (static_cast<int> (r->numChannels), static_cast<int> (r->lengthInSamples));
        r->read (&buf, 0, static_cast<int> (r->lengthInSamples), 0, true, true);
        return buf;
    }
}

TEST_CASE ("Offline WAV export and MasterAnalysis stay bit-exact untouched by Mr Translate", "[export][translate][iso10][iso13]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("ms_translate_export_iso_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
    REQUIRE (dir.createDirectory());
    const juce::ScopeGuard cleanup { [&] { dir.deleteRecursively(); } };

    const auto srcWav = makeDeterministicFixtureWav (dir.getChildFile ("mix.wav"));

    ms::model::Project song;
    song.bpm = 120.0;
    auto& track = song.tracks.emplace_back();
    track.id = song.newId();
    track.name = "Mix";
    track.mixerChannel = 1;
    ms::model::Clip clip;
    clip.id = song.newId();
    clip.kind = ms::model::ClipKind::audio;
    clip.startBeat = 0.0;
    clip.lengthBeats = 4.0;
    clip.audioFile = srcWav.getFullPathName().toStdString();
    track.clips.push_back (clip);

    ms::app::ExportOptions opts;
    opts.format = ms::app::ExportFormat::wav;
    opts.bitDepth = 24;
    opts.sampleRate = 48000.0;
    opts.dither = false;
    opts.tailSeconds = 0.0;
    opts.fromBeat = 0.0;
    opts.toBeat = 4.0;

    const auto outBase = dir.getChildFile ("export-baseline.wav");
    const auto resBase = ms::app::exportSong (song, outBase, opts);
    REQUIRE (resBase.result.ok());

    ms::model::mastering::Measure mBase;
    REQUIRE (ms::app::mastering::measureSong (song, mBase).isEmpty());
    REQUIRE (mBase.valid);

    // Engage an active TranslateMonitor + ControlRoom concurrently to verify export/analysis isolation.
    ms::dsp::ControlRoom cr;
    cr.prepare (48000.0);
    ms::dsp::TranslateMonitor tr;
    tr.prepare (48000.0, 256);
    ms::dsp::TranslateControlState ts;
    ts.open = true;
    ts.active = true;
    ts.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
    ts.profile.levelDb = -9.0f;
    tr.setControlState (ts);

    const auto outActive = dir.getChildFile ("export-translate-active.wav");
    const auto resActive = ms::app::exportSong (song, outActive, opts);
    REQUIRE (resActive.result.ok());

    ms::model::mastering::Measure mActive;
    REQUIRE (ms::app::mastering::measureSong (song, mActive).isEmpty());

    // Bit-exact decoded WAV comparison (0 changed samples, 0 maxAbsDelta)
    const auto a = readWholeWav (outBase);
    const auto b = readWholeWav (outActive);
    REQUIRE (a.getNumChannels() == b.getNumChannels());
    REQUIRE (a.getNumSamples() == b.getNumSamples());
    int changed = 0;
    float maxDelta = 0.0f;
    for (int ch = 0; ch < a.getNumChannels(); ++ch)
    {
        const auto* pa = a.getReadPointer (ch);
        const auto* pb = b.getReadPointer (ch);
        for (int i = 0; i < a.getNumSamples(); ++i)
        {
            const float d = std::abs (pa[i] - pb[i]);
            if (d > 0.0f) ++changed;
            if (d > maxDelta) maxDelta = d;
        }
    }
    CHECK (changed == 0);
    CHECK (maxDelta == 0.0f);

    // MasterAnalysis loudness & true peak exact match
    CHECK (mActive.integratedLufs == Catch::Approx (mBase.integratedLufs).margin (1.0e-5f));
    CHECK (mActive.truePeakDbtp == Catch::Approx (mBase.truePeakDbtp).margin (1.0e-5f));
}
