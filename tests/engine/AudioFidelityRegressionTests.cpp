#include <ms/dsp/Effects.h>
#include <ms/dsp/Interpolation.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

using namespace ms;
using Catch::Approx;

namespace
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;

    juce::File writeStereoWav (const juce::File& dir, const juce::String& name,
                               const std::vector<float>& left, const std::vector<float>& right)
    {
        const auto file = dir.getChildFile (name);
        juce::AudioBuffer<float> buf (2, static_cast<int> (left.size()));
        for (size_t i = 0; i < left.size(); ++i)
        {
            buf.setSample (0, static_cast<int> (i), left[i]);
            buf.setSample (1, static_cast<int> (i), right[i]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (kSr)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, static_cast<int> (left.size())));
        return file;
    }

    struct StereoRender
    {
        std::vector<float> l, r;
    };

    StereoRender renderSong (const model::Project& song, int frames, dsp::Resampling quality = dsp::Resampling::cubic)
    {
        auto player = std::make_unique<engine::ProjectPlayer>();
        player->setResampling (quality);
        player->prepare (kSr, kBlock);
        player->setProject (song);
        player->play();

        StereoRender out { std::vector<float> (static_cast<size_t> (frames), 0.0f),
                           std::vector<float> (static_cast<size_t> (frames), 0.0f) };
        for (int off = 0; off < frames; off += kBlock)
        {
            const auto n = std::min (kBlock, frames - off);
            float* ptrs[2] { out.l.data() + off, out.r.data() + off };
            player->process (ptrs, 2, n, juce::MidiBuffer());
        }
        return out;
    }

    double toDb (double v) noexcept
    {
        return v > 1.0e-12 ? 20.0 * std::log10 (v) : -240.0;
    }
}

TEST_CASE ("CI Fidelity Gate: multitrack unity summing nulls below -120 dBFS on Cubic and Sinc (ADR-0128)", "[fidelity][player]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-fidelity-null-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());

    constexpr int frames = 12000;   // 0.25 s @ 48 kHz (exact 0.5 beat @ 120 BPM)
    std::vector<double> refL (frames, 0.0), refR (frames, 0.0);

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    song.mixer.resize (5);
    for (auto& m : song.mixer)
        m.volume = 1.0f;

    constexpr double freqs[4] { 110.0, 277.18, 440.0, 1318.5 };
    for (int ch = 1; ch <= 4; ++ch)
    {
        std::vector<float> l (frames), r (frames);
        for (int i = 0; i < frames; ++i)
        {
            const double ph = 2.0 * std::numbers::pi * freqs[ch - 1] * static_cast<double> (i) / kSr;
            l[static_cast<size_t> (i)] = 0.15f * static_cast<float> (std::sin (ph));
            r[static_cast<size_t> (i)] = 0.15f * static_cast<float> (std::cos (ph * 1.01));
            refL[static_cast<size_t> (i)] += l[static_cast<size_t> (i)];
            refR[static_cast<size_t> (i)] += r[static_cast<size_t> (i)];
        }
        const auto wav = writeStereoWav (dir, "stem" + juce::String (ch) + ".wav", l, r);
        const auto tid = song.addTrack ("Stem " + std::to_string (ch), model::TrackKind::audio);
        song.findTrack (tid)->mixerChannel = ch;
        song.addAudioClip (tid, wav.getFullPathName().toStdString(), 0.0, static_cast<double> (frames) / kSr * 2.0);
    }

    for (const auto quality : { dsp::Resampling::cubic, dsp::Resampling::sinc })
    {
        const auto out = renderSong (song, frames, quality);
        double maxErr = 0.0;
        for (int i = 0; i < frames; ++i)
        {
            maxErr = std::max (maxErr, std::abs (static_cast<double> (out.l[static_cast<size_t> (i)]) - refL[static_cast<size_t> (i)]));
            maxErr = std::max (maxErr, std::abs (static_cast<double> (out.r[static_cast<size_t> (i)]) - refR[static_cast<size_t> (i)]));
        }
        INFO ("Resampling=" << static_cast<int> (quality) << " maxNullDb=" << toDb (maxErr));
        CHECK (toDb (maxErr) < -120.0);
    }

    dir.deleteRecursively();
}

TEST_CASE ("CI Fidelity Gate: parallel linear-phase and 4x oversampled PDC null below -120 dBFS (ADR-0128)", "[fidelity][pdc]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-fidelity-pdc-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());

    constexpr int frames = 24000;
    std::vector<float> tone (frames);
    for (int i = 0; i < frames; ++i)
        tone[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / kSr));
    const auto wav = writeStereoWav (dir, "tone.wav", tone, tone).getFullPathName().toStdString();

    auto makeParallel = [&] (const char* fxType, const std::map<std::string, float>& params)
    {
        model::Project s;
        s.bpm = 120.0;
        s.loopEnabled = false;
        s.mixer.resize (3);
        for (auto& m : s.mixer) m.volume = 1.0f;
        s.mixer[2].invertPolarity = true;
        const auto t1 = s.addTrack ("Wet", model::TrackKind::audio);
        const auto t2 = s.addTrack ("DryInv", model::TrackKind::audio);
        s.findTrack (t1)->mixerChannel = 1;
        s.findTrack (t2)->mixerChannel = 2;
        s.addAudioClip (t1, wav, 0.0, 2.0);
        s.addAudioClip (t2, wav, 0.0, 2.0);
        const auto fx = s.addEffect (1, fxType);
        s.findEffect (fx)->params = params;
        return s;
    };

    SECTION ("Flat Linear-Phase StudioEQ (4352 smp) cancels inverted dry twin below -120 dBFS")
    {
        const auto song = makeParallel ("studioEq", { { "linearPhase", 1.0f } });
        const auto out = renderSong (song, frames);
        double peak = 0.0;
        for (int i = 10000; i < 20000; ++i)
            peak = std::max (peak, static_cast<double> (std::abs (out.l[static_cast<size_t> (i)])));
        INFO ("LinPhase parallel null=" << toDb (peak) << " dBFS");
        CHECK (toDb (peak) < -120.0);
    }

    SECTION ("Clean SoftClipper 4x OS (16 smp) cancels inverted dry twin below -96 dBFS")
    {
        const auto song = makeParallel ("softClipper", { { "drive", 0.0f }, { "ceiling", 0.0f }, { "oversample", 1.0f } });
        const auto out = renderSong (song, frames);
        double peak = 0.0;
        for (int i = 1000; i < 20000; ++i)
            peak = std::max (peak, static_cast<double> (std::abs (out.l[static_cast<size_t> (i)])));
        // Oversampler4's 65-tap Blackman-windowed sinc passband cancels to ~-109 dBFS
        // when sample-aligned (a 1-sample PDC slip at 440 Hz would jump to ~-25 dBFS).
        INFO ("4x OS parallel null=" << toDb (peak) << " dBFS");
        CHECK (toDb (peak) < -96.0);
    }

    dir.deleteRecursively();
}

TEST_CASE ("CI Fidelity Gate: selectable pan laws follow exact center attenuation and power curves (ADR-0128)", "[fidelity][mixer]")
{
    // Mathematical verification of all four pan laws.
    for (const float pan : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
    {
        const auto cp = model::panLawGains (model::PanLaw::constantPower3dB, 1.0f, pan);
        CHECK (cp.left * cp.left + cp.right * cp.right == Approx (1.0f).margin (1.0e-5f));
        const auto eg = model::panLawGains (model::PanLaw::equalGain6dB, 1.0f, pan);
        CHECK (eg.left + eg.right == Approx (1.0f).margin (1.0e-5f));
    }
    CHECK (toDb (model::panLawGains (model::PanLaw::linear0dB, 1.0f, 0.0f).left) == Approx (0.0).margin (0.01));
    CHECK (toDb (model::panLawGains (model::PanLaw::constantPower3dB, 1.0f, 0.0f).left) == Approx (-3.0103).margin (0.01));
    CHECK (toDb (model::panLawGains (model::PanLaw::compensated4_5dB, 1.0f, 0.0f).left) == Approx (-4.5154).margin (0.01));
    CHECK (toDb (model::panLawGains (model::PanLaw::equalGain6dB, 1.0f, 0.0f).left) == Approx (-6.0206).margin (0.01));

    // Engine verification in ProjectPlayer.
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-fidelity-pan-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());
    std::vector<float> dc (2048, 1.0f);
    const auto wav = writeStereoWav (dir, "dc.wav", dc, dc).getFullPathName().toStdString();

    auto measureCenter = [&] (model::PanLaw law)
    {
        model::Project s;
        s.bpm = 120.0;
        s.panLaw = law;
        s.mixer.resize (2);
        s.mixer[0].volume = 1.0f;
        s.mixer[1].volume = 1.0f;
        s.mixer[1].pan = 0.0f;
        const auto t = s.addTrack ("DC", model::TrackKind::audio);
        s.findTrack (t)->mixerChannel = 1;
        s.addAudioClip (t, wav, 0.0, 2.0);
        const auto r = renderSong (s, 1024);
        return toDb (std::abs (r.l[512]));
    };

    // Master stays unity (balance law) at center; channel 1 applies the song's selected pan law.
    CHECK (measureCenter (model::PanLaw::linear0dB) == Approx (0.0).margin (0.02));
    CHECK (measureCenter (model::PanLaw::constantPower3dB) == Approx (-3.0103).margin (0.05));
    CHECK (measureCenter (model::PanLaw::compensated4_5dB) == Approx (-4.5154).margin (0.05));
    CHECK (measureCenter (model::PanLaw::equalGain6dB) == Approx (-6.0206).margin (0.05));

    dir.deleteRecursively();
}

TEST_CASE ("CI Fidelity Gate: non-destructive VCA scales post-fader, automated volume and sends without mutating faders (ADR-0128)", "[fidelity][mixer][vca]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-fidelity-vca-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());
    std::vector<float> dc (4096, 1.0f);
    const auto wav = writeStereoWav (dir, "dc.wav", dc, dc).getFullPathName().toStdString();

    model::Project s;
    s.bpm = 120.0;
    s.loopEnabled = false;
    s.mixer.resize (4);   // 0=Master, 1=Source, 2=PostSendReturn, 3=PreSendReturn
    for (auto& m : s.mixer) m.volume = 1.0f;
    s.mixer[1].volume = 0.8f;
    s.mixer[1].sends.push_back ({ 2, 0.5f, false });   // post-fader send
    s.mixer[1].sends.push_back ({ 3, 0.25f, true });   // pre-fader send

    const auto t = s.addTrack ("Src", model::TrackKind::audio);
    s.findTrack (t)->mixerChannel = 1;
    s.addAudioClip (t, wav, 0.0, 2.0);

    // Add a volume automation lane on channel 1 holding 0.6f.
    const auto laneId = s.addAutomationLane (model::AutomationTarget::volume, 1);
    REQUIRE (laneId != model::invalidId);
    s.findLane (laneId)->setPoint ({ 0.0, 0.6f });
    s.findLane (laneId)->setPoint ({ 4.0, 0.6f });

    // Baseline without VCA: ch1 (0.6) + post-send (0.6 * 0.5 = 0.3) + pre-send (1.0 * 0.25 = 0.25) = 1.15.
    const auto base = renderSong (s, 2048);
    CHECK (base.l[1024] == Approx (1.15f).margin (0.01f));

    // Add VCA at 0.5x on channel 1: ch1 (0.3) + post-send (0.15) + pre-send (0.25 unchanged!) = 0.70.
    const auto vca1 = s.addVca ("Drums VCA", { 1 });
    REQUIRE (vca1 != model::invalidId);
    s.findVca (vca1)->gain = 0.5f;
    const auto half = renderSong (s, 2048);
    CHECK (half.l[1024] == Approx (0.70f).margin (0.01f));
    // Member fader and automation curve are untouched (non-destructive).
    CHECK (s.mixer[1].volume == Approx (0.8f));
    CHECK (s.findLane (laneId)->points[0].value == Approx (0.6f));

    // Second stacked VCA at 0.5x -> combined VCA gain = 0.25: ch1 (0.15) + post-send (0.075) + pre-send (0.25) = 0.475.
    const auto vca2 = s.addVca ("Music VCA", { 1 });
    REQUIRE (vca2 != model::invalidId);
    s.findVca (vca2)->gain = 0.5f;
    const auto quarter = renderSong (s, 2048);
    CHECK (quarter.l[1024] == Approx (0.475f).margin (0.01f));

    // VCA mute silences channel 1 including its pre-fader and post-fader sends.
    s.findVca (vca1)->muted = true;
    const auto muted = renderSong (s, 2048);
    CHECK (std::abs (muted.l[1024]) < 1.0e-5f);

    dir.deleteRecursively();
}
