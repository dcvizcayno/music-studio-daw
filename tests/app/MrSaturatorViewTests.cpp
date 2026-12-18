#include <GuideLibrary.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;

namespace
{
    void savePng (const juce::Image& img, const std::filesystem::path& path)
    {
        std::filesystem::create_directories (path.parent_path());
        juce::PNGImageFormat png;
        juce::FileOutputStream out (juce::File (path.string()));
        REQUIRE (out.openedOk());
        out.setPosition (0);
        out.truncate();
        REQUIRE (png.writeImageToStream (img, out));
    }

    int countNonUniformPixels (const juce::Image& img)
    {
        const auto ref = img.getPixelAt (0, 0);
        int diff = 0;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                if (img.getPixelAt (x, y) != ref)
                    ++diff;
        return diff;
    }

    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    void fillSaturatorTestSignal (std::vector<float>& l, std::vector<float>& r, double sampleRate, int mode)
    {
        const int n = static_cast<int> (l.size());
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        if (mode == 2) // silence
            return;
        if (mode == 1) // 10 kHz sine amp 0.5 for alias suppression
        {
            for (int i = 0; i < n; ++i)
            {
                const float s = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 10000.0 * static_cast<double> (i) / sampleRate));
                l[static_cast<size_t> (i)] = s;
                r[static_cast<size_t> (i)] = s;
            }
            return;
        }
        // Rich deterministic stereo chord + impulse test signal
        const double freqs[4] { 110.0, 220.0, 329.63, 440.0 };
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double env = std::min (1.0, t * 40.0) * std::exp (-t * 2.2);
            double sl = 0.0, sr = 0.0;
            for (int k = 0; k < 4; ++k)
            {
                const double w = 2.0 * std::numbers::pi * freqs[k] * t;
                sl += (0.20 - 0.03 * k) * std::sin (w + 0.1 * k);
                sr += (0.18 - 0.02 * k) * std::sin (w * 1.002 + 0.3 * k);
            }
            if (i == 64)
            {
                sl += 0.65;
                sr += 0.65;
            }
            l[static_cast<size_t> (i)] = static_cast<float> (sl * env);
            r[static_cast<size_t> (i)] = static_cast<float> (sr * env);
        }
    }

    // Musical 1-second chordal test signal (matching the SVG reference spectrum character)
    void makeMusicalTelemetryClip (std::vector<float>& inL, std::vector<float>& inR, double sampleRate)
    {
        const int n = static_cast<int> (std::llround (sampleRate * 1.0));
        inL.assign (static_cast<size_t> (n), 0.0f);
        inR.assign (static_cast<size_t> (n), 0.0f);
        const double notes[5] { 146.83, 220.0, 261.63, 349.23, 440.0 };
        constexpr double tau = 2.0 * std::numbers::pi;
        for (int j = 0; j < 5; ++j)
        {
            const int start = static_cast<int> (std::llround (sampleRate * (0.012 * j)));
            const double step = tau * notes[j] / sampleRate;
            const double panL = 1.0 - (j - 2) * 0.085;
            const double panR = 1.0 + (j - 2) * 0.085;
            for (int i = 0; start + i < n; ++i)
            {
                const double t = static_cast<double> (i) / sampleRate;
                const double env = std::min (1.0, t * 125.0) * std::exp (-t * 1.26);
                const double th = step * static_cast<double> (i);
                const double z = std::sin (th + 1.45 * std::exp (-5.0 * t) * std::sin (th * 2.0))
                               + 0.23 * std::cos (th * 2.006) * std::exp (-t * 2.0);
                inL[static_cast<size_t> (start + i)] += static_cast<float> (z * env * panL);
                inR[static_cast<size_t> (start + i)] += static_cast<float> (z * env * panR);
            }
        }
        float pk = 1.0e-6f;
        for (int i = 0; i < n; ++i)
            pk = std::max ({ pk, std::abs (inL[static_cast<size_t> (i)]), std::abs (inR[static_cast<size_t> (i)]) });
        const float scale = 0.6166f / pk; // -4.2 dBFS peak matching SVG IN meter
        for (int i = 0; i < n; ++i)
        {
            inL[static_cast<size_t> (i)] *= scale;
            inR[static_cast<size_t> (i)] *= scale;
        }
    }

    void feedRealSaturatorTelemetry (EffectEditor& ed, const model::Effect& e, bool silence = false)
    {
        constexpr double sr = 48000.0;
        std::vector<float> inL, inR;
        if (silence)
        {
            inL.assign (16384u, 0.0f);
            inR.assign (16384u, 0.0f);
        }
        else
        {
            makeMusicalTelemetryClip (inL, inR, sr);
        }

        std::vector<float> outL = inL;
        std::vector<float> outR = inR;
        int latency = 0;
        if (! e.bypassed)
        {
            auto fx = dsp::createEffect (dsp::EffectType::saturator);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::saturator);
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const auto it = e.params.find (specs[i].id);
                fx->setParam (static_cast<int> (i), it != e.params.end() ? it->second : specs[i].defaultValue);
            }
            fx->reset();
            latency = fx->latencySamples();
            const int n = static_cast<int> (outL.size());
            for (int pos = 0; pos < n; pos += 256)
                fx->process (outL.data() + pos, outR.data() + pos, std::min (256, n - pos), nullptr, nullptr, 120.0);
        }

        ed.setSaturatorInsertAudioBuffers (inL.data(), inR.data(), outL.data(), outR.data(),
                                           static_cast<int> (inL.size()), sr, latency);
    }

    void appendSaturatorCase (std::vector<float>& out,
                              const std::array<float, 5>& p,
                              double sampleRate,
                              int totalSamples,
                              int signalMode)
    {
        auto fx = dsp::createEffect (dsp::EffectType::saturator);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 5; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
        fillSaturatorTestSignal (l, r, sampleRate, signalMode);

        for (int pos = 0; pos < totalSamples; pos += 256)
        {
            const int chunk = std::min (256, totalSamples - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        out.reserve (out.size() + static_cast<size_t> (totalSamples * 2));
        for (int i = 0; i < totalSamples; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
    }

    std::vector<float> renderFullSaturatorParitySuite()
    {
        std::vector<float> out;
        constexpr double sr = 48000.0;
        constexpr int shortLen = 2048;

        // 1. Default
        appendSaturatorCase (out, { 6.0f, 12000.0f, -3.0f, 1.0f, 1.0f }, sr, shortLen, 0);

        // 2. All 30 factory presets
        const auto& presets = dsp::builtInPresets (dsp::EffectType::saturator);
        REQUIRE (presets.size() == 30u);
        for (const auto& pr : presets)
        {
            std::array<float, 5> p { 6.0f, 12000.0f, -3.0f, 1.0f, 1.0f };
            const char* ids[5] { "drive", "tone", "output", "mix", "oversample" };
            for (const auto& [k, v] : pr.params)
            {
                for (int i = 0; i < 5; ++i)
                    if (k == ids[i])
                        p[static_cast<size_t> (i)] = v;
            }
            appendSaturatorCase (out, p, sr, shortLen, 0);
        }

        // 3. 1x (0 smp) vs 4x (16 smp)
        appendSaturatorCase (out, { 17.0f, 12000.0f, -3.0f, 1.0f, 0.0f }, sr, shortLen, 0);
        appendSaturatorCase (out, { 17.0f, 12000.0f, -3.0f, 1.0f, 1.0f }, sr, shortLen, 0);

        // 4. Parallel dry alignment (mix 50%)
        appendSaturatorCase (out, { 12.0f, 12000.0f, -3.0f, 0.5f, 1.0f }, sr, shortLen, 0);
        appendSaturatorCase (out, { 12.0f, 12000.0f, -3.0f, 0.5f, 0.0f }, sr, shortLen, 0);

        // 5. Alias suppression test (10 kHz sine amp 0.5, +12 dB drive, 20 kHz tone, 0 dB out, 100% mix)
        appendSaturatorCase (out, { 12.0f, 20000.0f, 0.0f, 1.0f, 0.0f }, sr, 4096, 1);
        appendSaturatorCase (out, { 12.0f, 20000.0f, 0.0f, 1.0f, 1.0f }, sr, 4096, 1);

        // 6. Tone extremes
        appendSaturatorCase (out, { 15.0f, 1000.0f, -3.0f, 1.0f, 1.0f }, sr, shortLen, 0);
        appendSaturatorCase (out, { 15.0f, 20000.0f, -3.0f, 1.0f, 1.0f }, sr, shortLen, 0);

        // 7. Output wet-only trim
        appendSaturatorCase (out, { 15.0f, 12000.0f, -24.0f, 0.0f, 1.0f }, sr, shortLen, 0);
        appendSaturatorCase (out, { 15.0f, 12000.0f, 6.0f, 0.0f, 1.0f }, sr, shortLen, 0);
        appendSaturatorCase (out, { 15.0f, 12000.0f, -24.0f, 1.0f, 1.0f }, sr, shortLen, 0);
        appendSaturatorCase (out, { 15.0f, 12000.0f, 6.0f, 1.0f, 1.0f }, sr, shortLen, 0);

        // 8. Silence
        appendSaturatorCase (out, { 17.0f, 12000.0f, 6.0f, 1.0f, 1.0f }, sr, shortLen, 2);

        return out;
    }

    double goertzelDb (const std::vector<float>& x, int start, int count, double freqHz, double sr)
    {
        double re = 0.0, im = 0.0;
        const double w = 2.0 * std::numbers::pi * freqHz / sr;
        for (int i = 0; i < count; ++i)
        {
            const double win = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * static_cast<double> (i) / static_cast<double> (count));
            const double s = static_cast<double> (x[static_cast<size_t> (start + i)]) * win;
            re += s * std::cos (w * static_cast<double> (i));
            im -= s * std::sin (w * static_cast<double> (i));
        }
        const double mag = 2.0 * std::hypot (re, im) / (static_cast<double> (count) * 0.5);
        return 20.0 * std::log10 (std::max (1.0e-12, mag));
    }

    void applySaturatorPreset (Studio& studio, model::Id fxId, const std::string& presetName)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::saturator);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.name == presetName || p.id == presetName; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        for (const auto& [k, v] : it->params)
            e->params[k] = v;
        studio.changed();
    }
}

TEST_CASE ("Mr Saturator v5.1 contract, DSP invariants, interactions, parity, Looks, scale and captures", "[ui][mrSaturator]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Authoritative 5-parameter contract (IDs, order, ranges, Init defaults, latency)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::saturator);
    REQUIRE (specs.size() == 5u);
    CHECK (std::string (specs[0].id) == "drive");
    CHECK (specs[0].min == Approx (0.0f));
    CHECK (specs[0].max == Approx (36.0f));
    CHECK (specs[0].defaultValue == Approx (6.0f));

    CHECK (std::string (specs[1].id) == "tone");
    CHECK (specs[1].min == Approx (1000.0f));
    CHECK (specs[1].max == Approx (20000.0f));
    CHECK (specs[1].defaultValue == Approx (12000.0f));
    CHECK (specs[1].logarithmic);

    CHECK (std::string (specs[2].id) == "output");
    CHECK (specs[2].min == Approx (-24.0f));
    CHECK (specs[2].max == Approx (6.0f));
    CHECK (specs[2].defaultValue == Approx (-3.0f));

    CHECK (std::string (specs[3].id) == "mix");
    CHECK (specs[3].min == Approx (0.0f));
    CHECK (specs[3].max == Approx (1.0f));
    CHECK (specs[3].defaultValue == Approx (1.0f));

    CHECK (std::string (specs[4].id) == "oversample");
    CHECK (specs[4].min == Approx (0.0f));
    CHECK (specs[4].max == Approx (1.0f));
    CHECK (specs[4].defaultValue == Approx (1.0f));
    CHECK (specs[4].toggle);

    // 2. All 30 named factory presets (Vocals 7, Rhythm 9, Music 9, Bus 5)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::saturator);
    REQUIRE (presets.size() == 30u);
    int vocals = 0, rhythm = 0, music = 0, bus = 0;
    for (const auto& pr : presets)
    {
        if (pr.group == "Vocals") ++vocals;
        else if (pr.group == "Rhythm") ++rhythm;
        else if (pr.group == "Music") ++music;
        else if (pr.group == "Bus") ++bus;
    }
    CHECK (vocals == 7);
    CHECK (rhythm == 9);
    CHECK (music == 9);
    CHECK (bus == 5);

    // 3. DSP audio behavior: latency (0 vs 16 smp), alias suppression (> 35 dB), wet-only Output trim, Tone LPF, parallel dry alignment, silence
    {
        auto runAlias = [] (bool os4x, int& outLatency)
        {
            auto fx = dsp::createEffect (dsp::EffectType::saturator);
            fx->prepare (48000.0, 256);
            fx->setParam (0, 12.0f);
            fx->setParam (1, 20000.0f);
            fx->setParam (2, 0.0f);
            fx->setParam (3, 1.0f);
            fx->setParam (4, os4x ? 1.0f : 0.0f);
            fx->reset();
            outLatency = fx->latencySamples();
            std::vector<float> l (12000u, 0.0f), r (12000u, 0.0f);
            fillSaturatorTestSignal (l, r, 48000.0, 1);
            for (int pos = 0; pos < 12000; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, 12000 - pos), nullptr, nullptr, 120.0);
            const double fund = goertzelDb (l, 2048, 8192, 10000.0, 48000.0);
            const double fold = goertzelDb (l, 2048, 8192, 18000.0, 48000.0);
            return fold - fund;
        };
        int lat1x = -1, lat4x = -1;
        const double alias1x = runAlias (false, lat1x);
        const double alias4x = runAlias (true, lat4x);
        CHECK (lat1x == 0);
        CHECK (lat4x == 16);
        CHECK (alias4x < alias1x - 35.0);

        // Impulse dry-path alignment (mix = 0%): 1x peaks at index 64, 4x peaks at index 64 + 16 = 80
        auto findDryImpulseIdx = [] (bool os4x, float outputDb)
        {
            auto fx = dsp::createEffect (dsp::EffectType::saturator);
            fx->prepare (48000.0, 256);
            fx->setParam (0, 18.0f);
            fx->setParam (1, 1000.0f);
            fx->setParam (2, outputDb);
            fx->setParam (3, 0.0f); // 0% mix -> pure dry
            fx->setParam (4, os4x ? 1.0f : 0.0f);
            fx->reset();
            std::vector<float> l (256u, 0.0f), r (256u, 0.0f);
            l[64] = 0.8f;
            r[64] = 0.8f;
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            int peakIdx = -1;
            float peakVal = 0.0f;
            for (int i = 0; i < 256; ++i)
            {
                if (std::abs (l[static_cast<size_t> (i)]) > peakVal)
                {
                    peakVal = std::abs (l[static_cast<size_t> (i)]);
                    peakIdx = i;
                }
            }
            return std::pair<int, float> { peakIdx, peakVal };
        };
        const auto [idx1x, val1x] = findDryImpulseIdx (false, -24.0f);
        const auto [idx4xA, val4xA] = findDryImpulseIdx (true, -24.0f);
        const auto [idx4xB, val4xB] = findDryImpulseIdx (true, +6.0f);
        CHECK (idx1x == 64);
        CHECK (val1x == Approx (0.8f).margin (1.0e-5f));
        CHECK (idx4xA == 80);
        CHECK (idx4xB == 80);
        CHECK (val4xA == Approx (0.8f).margin (1.0e-5f));
        CHECK (val4xB == Approx (val4xA).margin (1.0e-6f)); // wet-only Output leaves dry untouched!

        // Tone low-pass roll-off at 1 kHz vs 20 kHz on a 10 kHz tone
        auto runToneGain = [] (float toneHz)
        {
            auto fx = dsp::createEffect (dsp::EffectType::saturator);
            fx->prepare (48000.0, 256);
            fx->setParam (0, 0.0f);
            fx->setParam (1, toneHz);
            fx->setParam (2, 0.0f);
            fx->setParam (3, 1.0f);
            fx->setParam (4, 1.0f);
            fx->reset();
            std::vector<float> l (4096u, 0.0f), r (4096u, 0.0f);
            fillSaturatorTestSignal (l, r, 48000.0, 1);
            for (int pos = 0; pos < 4096; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);
            float pk = 0.0f;
            for (int i = 2048; i < 4096; ++i)
                pk = std::max (pk, std::abs (l[static_cast<size_t> (i)]));
            return pk;
        };
        CHECK (runToneGain (1000.0f) < runToneGain (20000.0f) * 0.15f);

        // Silence stays zero
        {
            auto fx = dsp::createEffect (dsp::EffectType::saturator);
            fx->prepare (48000.0, 256);
            fx->setParam (0, 36.0f);
            fx->setParam (2, 6.0f);
            fx->reset();
            std::vector<float> l (1024u, 0.0f), r (1024u, 0.0f);
            fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
            float maxAbs = 0.0f;
            for (float v : l) maxAbs = std::max (maxAbs, std::abs (v));
            CHECK (maxAbs == 0.0f);
        }
    }

    // 4. Bit-exact audio determinism & optional BEFORE baseline capture comparison
    const auto satCapDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRSATURATOR_CAPTURE_DIR", "");
    const bool writeSatCaptures = satCapDirStr.isNotEmpty();
    const std::filesystem::path satQaDir    = writeSatCaptures ? std::filesystem::path (satCapDirStr.toStdString()) : std::filesystem::path {};
    const std::filesystem::path actualDir   = writeSatCaptures ? (satQaDir / "actual") : std::filesystem::path {};
    const std::filesystem::path baselineDir = writeSatCaptures ? (satQaDir / "baseline") : std::filesystem::path {};
    if (writeSatCaptures)
        std::filesystem::create_directories (actualDir);
    auto maybeSaveSatPng = [&] (const juce::Image& img, const char* fileName)
    {
        REQUIRE (img.isValid());
        CHECK (countNonUniformPixels (img) > 10000);
        if (writeSatCaptures)
            savePng (img, actualDir / fileName);
    };
    {
        const auto after = renderFullSaturatorParitySuite();
        const auto afterRepeat = renderFullSaturatorParitySuite();
        REQUIRE (after.size() == afterRepeat.size());
        CHECK (after == afterRepeat);
        if (writeSatCaptures)
        {
            const auto beforePath = baselineDir / "audio_before.f32";
            if (std::filesystem::exists (beforePath))
            {
                std::ifstream bf (beforePath, std::ios::binary | std::ios::ate);
                REQUIRE (bf.good());
                const auto bytes = static_cast<size_t> (bf.tellg());
                bf.seekg (0);
                std::vector<float> before (bytes / sizeof (float), 0.0f);
                bf.read (reinterpret_cast<char*> (before.data()), static_cast<std::streamsize> (bytes));
                REQUIRE (after.size() == before.size());
                float maxDiff = 0.0f;
                for (size_t i = 0; i < after.size(); ++i)
                    maxDiff = std::max (maxDiff, std::abs (after[i] - before[i]));
                CHECK (maxDiff == 0.0f);
            }
        }
    }

    // 5. Pure math & FFT calibration equations
    CHECK (EffectEditor::saturatorTransferOutput (1.0f, 0.0f) == Approx (std::tanh (1.0f)).margin (1.0e-5f));
    CHECK (EffectEditor::saturatorTransferOutput (-1.0f, 0.0f) == Approx (-std::tanh (1.0f)).margin (1.0e-5f));
    CHECK (EffectEditor::saturatorDriveHandleXNorm (0.0f) == Approx (1.0f).margin (1.0e-5f));
    CHECK (EffectEditor::saturatorDriveHandleXNorm (20.0f) == Approx (0.1f).margin (1.0e-5f));
    CHECK (EffectEditor::saturatorXNormToDriveDb (EffectEditor::saturatorDriveHandleXNorm (17.0f)) == Approx (17.0f).margin (1.0e-3f));
    CHECK (EffectEditor::saturatorNormXToFreqHz (EffectEditor::saturatorFreqHzToNormX (12000.0, 48000.0), 48000.0) == Approx (12000.0).margin (1.0));
    {
        // Bin-centred stereo sine of amplitude 0.5 at 48 kHz -> bin 170 = 996.09375 Hz -> ~ -6.02 dBFS
        constexpr int N = 8192;
        constexpr double sr = 48000.0;
        const double binFreq = 170.0 * sr / static_cast<double> (N);
        std::vector<float> s (static_cast<size_t> (N), 0.0f);
        for (int i = 0; i < N; ++i)
            s[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * binFreq * static_cast<double> (i) / sr));
        const auto tel = EffectEditor::analyzeSaturatorStereoTelemetry (s.data(), s.data(), s.data(), s.data(), N, sr, 0);
        REQUIRE (tel.valid);
        CHECK (tel.inPeakLinear[0] == Approx (0.5f).margin (1.0e-3f));
        const int idx = std::clamp (static_cast<int> (std::llround (EffectEditor::saturatorFreqHzToNormX (binFreq, sr) * 280.0)), 0, 280);
        float peakBandDb = -90.0f;
        for (int k = std::max (0, idx - 2); k <= std::min (280, idx + 2); ++k)
            peakBandDb = std::max (peakBandDb, tel.preSpectrumDb[static_cast<size_t> (k)]);
        CHECK (peakBandDb == Approx (-6.02f).margin (1.5f));
    }

    // 6. Editor construction, default-to-Transfer without telemetry, interactions, A/B, undo/redo, Help, Controls drawer
    Studio studio;
    model::Effect fx;
    fx.id = studio.project().newId();
    fx.type = dsp::toString (dsp::EffectType::saturator);
    studio.project().mixer[0].effects.push_back (fx);
    studio.changed();

    EffectEditor ed (studio, fx.id);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    ed.resized();

    // Default runtime state without telemetry: Transfer view selected, meters omitted cleanly
    CHECK (ed.saturatorViewMode() == 1);
    CHECK_FALSE (ed.saturatorHasTelemetry());
    CHECK_FALSE (ed.saturatorMetersVisible());
    CHECK (ed.controlsDrawerParamCount() == 5);
    CHECK_FALSE (ed.saturatorTimerRunning()); // hidden until shown

    // Visibility starts 25 Hz timer when shown and stops hidden timer when hidden
    ed.setVisible (true);
    CHECK (ed.saturatorTimerRunning());

    // Render default runtime (no-telemetry Transfer view with expanded plot)
    maybeSaveSatPng (ed.createComponentSnapshot (ed.getLocalBounds()), "state_07_default_no_telemetry_transfer.png");

    ed.setVisible (false);
    CHECK_FALSE (ed.saturatorTimerRunning());
    ed.setVisible (true);
    CHECK (ed.saturatorTimerRunning());

    // Transfer Drive handle drag + cancel + commit + undo/redo
    {
        auto* e = studio.project().findEffect (fx.id);
        REQUIRE (e != nullptr);
        const float origDrive = e->params.count ("drive") ? e->params["drive"] : 6.0f;
        CHECK (origDrive == Approx (6.0f));

        ed.beginSaturatorGraphDrag (0.57f, false);
        CHECK (ed.isSaturatorGraphDragging());
        ed.updateSaturatorGraphDrag (0.57f);
        CHECK (studio.project().findEffect (fx.id)->params["drive"] > 10.0f);
        ed.endSaturatorGraphDrag (true); // cancel restores original
        CHECK_FALSE (ed.isSaturatorGraphDragging());
        CHECK (studio.project().findEffect (fx.id)->params["drive"] == Approx (origDrive).margin (0.05f));

        // Commit drag + undo/redo
        ed.beginSaturatorGraphDrag (0.57f, false);
        ed.updateSaturatorGraphDrag (0.57f);
        ed.endSaturatorGraphDrag (false);
        const float draggedDrive = studio.project().findEffect (fx.id)->params["drive"];
        CHECK (draggedDrive > 10.0f);
        REQUIRE (studio.canUndo());
        studio.undo();
        const float afterUndo = studio.project().findEffect (fx.id)->params.count ("drive")
            ? studio.project().findEffect (fx.id)->params["drive"] : 6.0f;
        CHECK (afterUndo == Approx (origDrive).margin (0.05f));
        REQUIRE (studio.canRedo());
        studio.redo();
        CHECK (studio.project().findEffect (fx.id)->params["drive"] == Approx (draggedDrive).margin (0.05f));
    }

    // Spectrum tab, Tone handle drag, Freeze invariance (never touches params or undo stack)
    {
        const auto paramsBefore = studio.project().findEffect (fx.id)->params;
        ed.setSaturatorViewMode (0);
        CHECK (ed.saturatorViewMode() == 0);
        ed.setSaturatorFrozen (true);
        CHECK (ed.isSaturatorFrozen());
        CHECK (studio.project().findEffect (fx.id)->params == paramsBefore);
        ed.setSaturatorFrozen (false);
        CHECK_FALSE (ed.isSaturatorFrozen());
        CHECK (studio.project().findEffect (fx.id)->params == paramsBefore);

        // Drag Tone handle in Spectrum view
        const float u4k = static_cast<float> (EffectEditor::saturatorFreqHzToNormX (4000.0, 48000.0));
        ed.beginSaturatorGraphDrag (u4k, false);
        ed.updateSaturatorGraphDrag (u4k);
        ed.endSaturatorGraphDrag (false);
        CHECK (studio.project().findEffect (fx.id)->params["tone"] == Approx (4000.0f).margin (40.0f));
    }

    // Inline text commit + 1x/4x toggle + A/B banks + copy both ways
    CHECK (ed.commitSaturatorValueText (0, "+15.5 dB"));
    CHECK (studio.project().findEffect (fx.id)->params["drive"] == Approx (15.5f));
    CHECK (ed.commitSaturatorValueText (1, "8.5 kHz"));
    CHECK (studio.project().findEffect (fx.id)->params["tone"] == Approx (8500.0f));
    CHECK (ed.commitSaturatorValueText (2, "-4.5 dB"));
    CHECK (studio.project().findEffect (fx.id)->params["output"] == Approx (-4.5f));
    CHECK (ed.commitSaturatorValueText (3, "65%"));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.65f));
    CHECK_FALSE (ed.commitSaturatorValueText (0, "not-a-number"));

    ed.setSaturatorOversample (false);
    CHECK (studio.project().findEffect (fx.id)->params["oversample"] == Approx (0.0f));
    ed.setSaturatorOversample (true);
    CHECK (studio.project().findEffect (fx.id)->params["oversample"] == Approx (1.0f));

    // A/B banks & directional copy A->B and B->A
    ed.selectBank (0);
    CHECK (ed.commitSaturatorValueText (0, "20"));
    ed.copyActiveBankToOther(); // A -> B
    ed.selectBank (1);
    CHECK (studio.project().findEffect (fx.id)->params["drive"] == Approx (20.0f));
    CHECK (ed.commitSaturatorValueText (0, "8"));
    ed.copyActiveBankToOther(); // B -> A
    ed.selectBank (0);
    CHECK (studio.project().findEffect (fx.id)->params["drive"] == Approx (8.0f));

    // Help guide & non-modal Help overlay + Controls drawer mutual exclusion
    REQUIRE (guides::find ("mr-saturator") != nullptr);
    ed.setSaturatorHelpOpen (true);
    CHECK (ed.isSaturatorHelpOpen());
    maybeSaveSatPng (ed.createComponentSnapshot (ed.getLocalBounds()), "state_08_help_overlay.png");
    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    CHECK_FALSE (ed.isSaturatorHelpOpen());
    ed.setControlsDrawerOpen (false);
    CHECK_FALSE (ed.isControlsDrawerOpen());

    // 7. Capture all 6 SVG acceptance states (with authoritative DSP-rendered stereo telemetry!)
    auto captureState = [&] (const char* lookId, const std::string& presetOrCustom,
                             std::optional<std::array<float, 5>> overrideParams,
                             bool bypassed, int viewMode, bool silence, const char* fileName)
    {
        applyLook (lookId);
        lnf.applyTokens();
        ed.lookAndFeelChanged();

        auto* e = studio.project().findEffect (fx.id);
        REQUIRE (e != nullptr);
        e->bypassed = bypassed;
        if (presetOrCustom != "Custom")
            applySaturatorPreset (studio, fx.id, presetOrCustom);
        if (overrideParams.has_value())
        {
            const auto& p = *overrideParams;
            e = studio.project().findEffect (fx.id);
            e->params["drive"]      = p[0];
            e->params["tone"]       = p[1];
            e->params["output"]     = p[2];
            e->params["mix"]        = p[3];
            e->params["oversample"] = p[4];
            studio.changed();
        }
        e = studio.project().findEffect (fx.id);
        e->bypassed = bypassed;
        studio.changed();

        feedRealSaturatorTelemetry (ed, *e, silence);
        CHECK (ed.saturatorHasTelemetry());
        CHECK (ed.saturatorMetersVisible());
        ed.setSaturatorViewMode (viewMode);
        ed.setSize (960, 508);
        ed.resized();

        auto img = ed.createComponentSnapshot (ed.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 50000);
        maybeSaveSatPng (img, fileName);
    };

    // State 01: Custom (+17 dB, 12 kHz, -3 dB, 100%, 4x), Spectrum, Moss & Signal
    captureState ("moss-signal", "Custom", std::array<float, 5> { 17.0f, 12000.0f, -3.0f, 1.0f, 1.0f }, false, 0, false, "state_01_custom_spectrum_moss.png");
    // State 02: Same settings, Transfer, Moss & Signal
    captureState ("moss-signal", "Custom", std::array<float, 5> { 17.0f, 12000.0f, -3.0f, 1.0f, 1.0f }, false, 1, false, "state_02_custom_transfer_moss.png");
    // State 03: Acoustic Grain (+3 dB, 9.6 kHz, -2.5 dB, 28%, 4x), Spectrum, Moss & Signal
    captureState ("moss-signal", "Acoustic Grain", std::nullopt, false, 0, false, "state_03_acoustic_grain_moss.png");
    // State 04: Lead Density (+4 dB, 12.2 kHz, -3.5 dB, 40%, 4x), Spectrum, Porcelain
    captureState ("porcelain", "Lead Density", std::nullopt, false, 0, false, "state_04_lead_density_porcelain.png");
    // State 05: Driven Solo edited to 1x direct, Spectrum, Ember
    captureState ("ember", "Driven Solo", std::array<float, 5> { 17.0f, 6900.0f, -14.0f, 0.81f, 0.0f }, false, 0, false, "state_05_driven_solo_1x_ember.png");
    // State 06: Warm Mix, bypassed, silence, Spectrum, Moss & Signal
    captureState ("moss-signal", "Warm Mix", std::nullopt, true, 0, true, "state_06_warm_mix_bypass_silence.png");

    // 8. All 14 factory Looks + custom JSON Look + scale matrix (50, 75, 100, 125, 150, 200%)
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        ed.lookAndFeelChanged();
        auto img = ed.createComponentSnapshot (ed.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 50000);
    }
    {
        auto doc = factoryThemeDocuments().front();
        doc.id = "custom-json-saturator-qa";
        doc.name = "Custom JSON Saturator QA";
        applyThemeDocument (doc);
        lnf.applyTokens();
        ed.lookAndFeelChanged();
        auto img = ed.createComponentSnapshot (ed.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 50000);
    }
    applyLook ("moss-signal");
    lnf.applyTokens();
    ed.lookAndFeelChanged();

    for (const float scale : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        const int w = juce::roundToInt (960.0f * scale);
        const int h = juce::roundToInt (508.0f * scale);
        ed.setSize (w, h);
        ed.resized();
        CHECK (ed.currentScale() == Approx (scale).margin (0.02f));
        auto img = ed.createComponentSnapshot (ed.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 10000);
    }
    ed.setSize (960, 508);
    ed.resized();

    // 9. AFTER UI paint timing (100 full paints at 960x508) & multi-instance open/teardown safety
    {
        auto* e = studio.project().findEffect (fx.id);
        e->bypassed = false;
        e->params["drive"] = 17.0f;
        e->params["tone"] = 12000.0f;
        e->params["output"] = -3.0f;
        e->params["mix"] = 1.0f;
        e->params["oversample"] = 1.0f;
        studio.changed();
        feedRealSaturatorTelemetry (ed, *e, false);
        ed.setSaturatorViewMode (0);

        juce::Image buf (juce::Image::ARGB, 960, 508, true);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (buf);
            ed.paintEntireComponent (g, false);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
        const double avgMs = totalMs / 100.0;
        CHECK (avgMs < 20.0);

        if (writeSatCaptures)
        {
            std::ofstream mf (actualDir / "after_metrics.txt", std::ios::binary);
            REQUIRE (mf.good());
            mf << "after_paint_100_total_ms=" << std::fixed << std::setprecision (3) << totalMs << "\n";
            mf << "after_paint_avg_ms=" << std::fixed << std::setprecision (3) << avgMs << "\n";
        }
    }

    // 4 simultaneous open instances + clean teardown
    {
        std::vector<std::unique_ptr<EffectEditor>> multi;
        for (int i = 0; i < 4; ++i)
        {
            auto inst = std::make_unique<EffectEditor> (studio, fx.id);
            inst->setLookAndFeel (&lnf);
            inst->setSize (960, 508);
            inst->resized();
            multi.push_back (std::move (inst));
        }
        for (auto& inst : multi)
            inst->setLookAndFeel (nullptr);
        multi.clear();
    }

    // 10. Source invariants: pure ASCII (<= 127), LF-only, zero juce::Colours::, zero hardcoded hex juce::Colour(0x...)
    {
        const std::filesystem::path root (MS_SOURCE_DIR);
        for (const auto& rel : { "src/app/views/EffectEditor.h",
                                 "src/app/views/EffectEditor.cpp",
                                 "resources/guides/mr-saturator.json",
                                 "tests/app/MrSaturatorViewTests.cpp" })
        {
            const std::string content = readWholeFile (root / rel);
            INFO (rel);
            bool allAscii = true;
            bool hasCr = false;
            for (const unsigned char c : content)
            {
                if (c > 127) allAscii = false;
                if (c == '\r') hasCr = true;
            }
            CHECK (allAscii);
            CHECK_FALSE (hasCr);
        }

        const std::string cpp = readWholeFile (root / "src/app/views/EffectEditor.cpp");
        const auto pos = cpp.find ("Isolated Mr Saturator v5.1 Presenter");
        REQUIRE (pos != std::string::npos);
        const auto endPos = cpp.find ("EffectEditor::EffectEditor (Studio& s", pos);
        REQUIRE (endPos != std::string::npos);
        const std::string satSlice = cpp.substr (pos, endPos - pos);
        CHECK (satSlice.find ("juce::Colours::") == std::string::npos);
        CHECK (satSlice.find ("juce::Colour (0x") == std::string::npos);
        CHECK (satSlice.find ("juce::Colour(0x") == std::string::npos);
    }

    ed.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
    lnf.applyTokens();
}
