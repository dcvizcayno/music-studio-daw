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

    void fillPitchTestSignal (std::vector<float>& l, std::vector<float>& r, double sampleRate, int mode)
    {
        const int n = static_cast<int> (l.size());
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        if (mode == 2) // silence
            return;
        if (mode == 1) // 400 Hz pure sine
        {
            for (int i = 0; i < n; ++i)
            {
                const float s = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 400.0 * static_cast<double> (i) / sampleRate));
                l[static_cast<size_t> (i)] = s;
                r[static_cast<size_t> (i)] = s;
            }
            return;
        }
        // Rich deterministic stereo harmonic phrase
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double env = std::min (1.0, t * 40.0) * std::exp (-t * 1.4);
            const double w = 2.0 * std::numbers::pi * 261.63 * t;
            const double sl = 0.35 * std::sin (w) + 0.14 * std::sin (2.0 * w) + 0.08 * std::sin (3.0 * w);
            const double sr = 0.34 * std::sin (w + 0.08) + 0.13 * std::sin (2.0 * w + 0.2) + 0.07 * std::cos (3.0 * w);
            l[static_cast<size_t> (i)] = static_cast<float> (sl * env);
            r[static_cast<size_t> (i)] = static_cast<float> (sr * env);
        }
    }

    void appendPitchShiftCase (std::vector<float>& out,
                               const std::array<float, 4>& p,
                               double sampleRate,
                               int totalSamples,
                               int signalMode)
    {
        auto fx = dsp::createEffect (dsp::EffectType::pitchShift);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 4; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
        fillPitchTestSignal (l, r, sampleRate, signalMode);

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

    std::vector<float> renderFullPitchShiftParitySuite()
    {
        std::vector<float> out;
        constexpr double sr = 48000.0;
        constexpr int shortLen = 2048;

        // 1. Default (unison: 0 st, 0 ct, 60 ms, 100% wet)
        appendPitchShiftCase (out, { 0.0f, 0.0f, 60.0f, 1.0f }, sr, shortLen, 0);

        // 2. All 20 factory presets
        const auto& presets = dsp::builtInPresets (dsp::EffectType::pitchShift);
        REQUIRE (presets.size() == 20u);
        for (const auto& pr : presets)
        {
            std::array<float, 4> p { 0.0f, 0.0f, 60.0f, 1.0f };
            const char* ids[4] { "semitones", "fine", "window", "mix" };
            for (const auto& [k, v] : pr.params)
            {
                for (int i = 0; i < 4; ++i)
                    if (k == ids[i])
                        p[static_cast<size_t> (i)] = v;
            }
            appendPitchShiftCase (out, p, sr, shortLen, 0);
        }

        // 3. Fractional negative rounding (-0.5, -1.5, +0.5, +1.5 st)
        appendPitchShiftCase (out, { -0.5f, 0.0f, 60.0f, 1.0f }, sr, shortLen, 0);
        appendPitchShiftCase (out, { -1.5f, 0.0f, 60.0f, 1.0f }, sr, shortLen, 0);
        appendPitchShiftCase (out, {  0.5f, 0.0f, 60.0f, 1.0f }, sr, shortLen, 0);
        appendPitchShiftCase (out, {  1.5f, 0.0f, 60.0f, 1.0f }, sr, shortLen, 0);

        // 4. Combined +/-25 st limits
        appendPitchShiftCase (out, { -24.0f, -100.0f, 60.0f, 1.0f }, sr, shortLen, 0);
        appendPitchShiftCase (out, {  24.0f,  100.0f, 60.0f, 1.0f }, sr, shortLen, 0);

        // 5. Dry (0% mix) & Window extremes
        appendPitchShiftCase (out, { 7.0f, 0.0f, 60.0f, 0.0f }, sr, shortLen, 0);
        appendPitchShiftCase (out, { 7.0f, 0.0f, 20.0f, 1.0f }, sr, shortLen, 0);
        appendPitchShiftCase (out, { 7.0f, 0.0f, 120.0f, 1.0f }, sr, shortLen, 0);

        // 6. 400 Hz octave shifts (-24, -12, 0, +12, +24 st, 60 ms, 100% mix)
        for (const float st : { -24.0f, -12.0f, 0.0f, 12.0f, 24.0f })
            appendPitchShiftCase (out, { st, 0.0f, 60.0f, 1.0f }, sr, 4096, 1);

        // 7. Silence
        appendPitchShiftCase (out, { 12.0f, 50.0f, 60.0f, 1.0f }, sr, shortLen, 2);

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

    // Generate deterministic monophonic stereo musical phrase for SVG visual comparison tests (processed by real native DSP!)
    void makePhraseAudio (int phraseIndex, std::vector<float>& inL, std::vector<float>& inR, double sampleRate)
    {
        // 3 reference phrases matching the 6 SVG frames (8 seconds at 48 kHz = 16 notes, 0.5 s each)
        static constexpr std::array<std::array<int, 16>, 3> kMelodies {{
            { 50, 53, 57, 60, 57, 55, 53, 53, 55, 57, 62, 65, 62, 60, 57, 55 }, // 0: Plucked lead
            { 57, 57, 64, 60, 60, 67, 65, 64, 60, 57, 55, 59, 62, 62, 60, 57 }, // 1: Vowel synth
            { 38, 38, 45, 38, 41, 48, 41, 43, 36, 43, 36, 48, 43, 46, 45, 40 }  // 2: Bass line
        }};
        const int idx = std::clamp (phraseIndex, 0, 2);
        const int totalN = static_cast<int> (std::llround (sampleRate * 8.0));
        const int stepN = totalN / 16;
        inL.assign (static_cast<size_t> (totalN), 0.0f);
        inR.assign (static_cast<size_t> (totalN), 0.0f);
        constexpr double tau = 2.0 * std::numbers::pi;

        for (int j = 0; j < 16; ++j)
        {
            const int note = kMelodies[static_cast<size_t> (idx)][static_cast<size_t> (j)];
            const double freq = 440.0 * std::pow (2.0, (static_cast<double> (note) - 69.0) / 12.0);
            double phase = 0.0;
            for (int k = 0; k < stepN; ++k)
            {
                const double t = static_cast<double> (k) / sampleRate;
                const double vib = (idx == 1) ? (1.0 + 0.0028 * std::sin (34.0 * t)) : 1.0;
                phase += tau * freq / sampleRate * vib;
                const double atk = std::min (1.0, static_cast<double> (k) / (idx == 1 ? 1650.0 : 240.0));
                const double rel = std::min (1.0, static_cast<double> (stepN - k) / (idx == 1 ? 2500.0 : 740.0));
                const double dec = std::exp (-(idx == 0 ? 3.4 : (idx == 1 ? 0.45 : 2.5)) * t);
                const double env = std::min (atk, rel) * dec;
                const double b = std::sin (phase);
                const double o = 0.12 * std::sin (3.0 * phase) + 0.22 * std::sin (2.0 * phase);
                const double y = (idx == 0) ? (b + o + 0.14 * std::exp (-7.0 * t) * std::sin (5.0 * phase))
                               : (idx == 1) ? (b + 0.17 * std::sin (4.0 * phase) + 0.24 * std::sin (5.0 * phase) + 0.07 * std::sin (9.0 * phase))
                                            : (b + o + 0.13 * std::sin (3.0 * phase));
                const size_t pos = static_cast<size_t> (j * stepN + k);
                inL[pos] = static_cast<float> (0.38 * env * y);
                inR[pos] = static_cast<float> (0.37 * env * (y + 0.035 * std::cos (2.0 * phase)));
            }
        }
    }

    void feedRealPitchShiftTelemetry (EffectEditor& ed, const model::Effect& e, int phraseIndex, double cursorSec)
    {
        constexpr double sr = 48000.0;
        std::vector<float> inL, inR;
        makePhraseAudio (phraseIndex, inL, inR, sr);
        std::vector<float> outL = inL;
        std::vector<float> outR = inR;

        if (! e.bypassed)
        {
            auto fx = dsp::createEffect (dsp::EffectType::pitchShift);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::pitchShift);
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const auto it = e.params.find (specs[i].id);
                fx->setParam (static_cast<int> (i), it != e.params.end() ? it->second : specs[i].defaultValue);
            }
            fx->reset();
            const int n = static_cast<int> (outL.size());
            for (int pos = 0; pos < n; pos += 256)
                fx->process (outL.data() + pos, outR.data() + pos, std::min (256, n - pos), nullptr, nullptr, 120.0);
        }

        ed.setPitchShiftInsertAudioBuffers (inL.data(), inR.data(), outL.data(), outR.data(),
                                            static_cast<int> (inL.size()), sr, cursorSec);
    }

    void applyPitchShiftPreset (Studio& studio, model::Id fxId, const std::string& presetName)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::pitchShift);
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

TEST_CASE ("Mr Pitch Shifter v5.1 contract, DSP octave verification, XY/shortcuts, parity, Looks, scale and captures", "[ui][mrPitchShifter]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    StudioLookAndFeel lnf;
    applyLook ("studio-night");
    lnf.applyTokens();

    // 1. Authoritative 4-parameter contract (IDs, order, ranges, defaults)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::pitchShift);
    REQUIRE (specs.size() == 4u);
    CHECK (std::string (specs[0].id) == "semitones");
    CHECK (specs[0].min == Approx (-24.0f));
    CHECK (specs[0].max == Approx (24.0f));
    CHECK (specs[0].defaultValue == Approx (0.0f));

    CHECK (std::string (specs[1].id) == "fine");
    CHECK (specs[1].min == Approx (-100.0f));
    CHECK (specs[1].max == Approx (100.0f));
    CHECK (specs[1].defaultValue == Approx (0.0f));

    CHECK (std::string (specs[2].id) == "window");
    CHECK (specs[2].min == Approx (20.0f));
    CHECK (specs[2].max == Approx (120.0f));
    CHECK (specs[2].defaultValue == Approx (60.0f));

    CHECK (std::string (specs[3].id) == "mix");
    CHECK (specs[3].min == Approx (0.0f));
    CHECK (specs[3].max == Approx (1.0f));
    CHECK (specs[3].defaultValue == Approx (1.0f));

    // 2. All 20 factory presets across 4 groups (Doubles 5, Intervals 6, Octaves 4, Shift 5)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::pitchShift);
    REQUIRE (presets.size() == 20u);
    int doubles = 0, intervals = 0, octaves = 0, shift = 0;
    for (const auto& pr : presets)
    {
        if (pr.group == "Doubles") ++doubles;
        else if (pr.group == "Intervals") ++intervals;
        else if (pr.group == "Octaves") ++octaves;
        else if (pr.group == "Shift") ++shift;
    }
    CHECK (doubles == 5);
    CHECK (intervals == 6);
    CHECK (octaves == 4);
    CHECK (shift == 5);

    // 3. Fractional negative rounding, +/-25 st combined limits, ratio & interval names
    CHECK (EffectEditor::pitchShiftCombinedSemitones (-0.5f, 0.0f) == Approx (-1.0));
    CHECK (EffectEditor::pitchShiftCombinedSemitones (-1.5f, 0.0f) == Approx (-2.0));
    CHECK (EffectEditor::pitchShiftCombinedSemitones ( 0.5f, 0.0f) == Approx ( 1.0));
    CHECK (EffectEditor::pitchShiftCombinedSemitones (-24.0f, -100.0f) == Approx (-25.0));
    CHECK (EffectEditor::pitchShiftCombinedSemitones ( 24.0f,  100.0f) == Approx ( 25.0));
    CHECK (EffectEditor::pitchShiftFrequencyRatio (0.0f, 0.0f) == Approx (1.0).margin (1.0e-6));
    CHECK (EffectEditor::pitchShiftFrequencyRatio (7.0f, 0.0f) == Approx (1.498307).margin (1.0e-4));
    CHECK (EffectEditor::pitchShiftFrequencyRatio (12.0f, 0.0f) == Approx (2.0).margin (1.0e-6));
    CHECK (EffectEditor::pitchShiftFrequencyRatio (-12.0f, 0.0f) == Approx (0.5).margin (1.0e-6));
    CHECK (EffectEditor::pitchShiftFrequencyRatio (24.0f, 100.0f) == Approx (std::pow (2.0, 25.0 / 12.0)).margin (1.0e-6));
    CHECK (EffectEditor::pitchShiftFrequencyRatio (-24.0f, -100.0f) == Approx (std::pow (2.0, -25.0 / 12.0)).margin (1.0e-6));

    CHECK (EffectEditor::pitchShiftIntervalName (0.0f, 0.0f) == "Unison");
    CHECK (EffectEditor::pitchShiftIntervalName (7.0f, 0.0f) == "Perfect fifth up");
    CHECK (EffectEditor::pitchShiftIntervalName (-12.0f, 0.0f) == "Octave down");
    CHECK (EffectEditor::pitchShiftIntervalName (0.0f, -11.0f) == "Fine down");
    CHECK (EffectEditor::pitchShiftIntervalName (12.0f, 5.0f) == "Detuned up");
    CHECK (EffectEditor::pitchShiftIntervalName (3.0f, 0.0f) == "Minor third up");
    CHECK (EffectEditor::pitchShiftIntervalName (4.0f, 0.0f) == "Major third up");
    CHECK (EffectEditor::pitchShiftIntervalName (24.0f, 100.0f) == "25 semitones up");
    CHECK (EffectEditor::pitchShiftIntervalName (-24.0f, -100.0f) == "25 semitones down");
    CHECK (EffectEditor::pitchShiftIntervalName (24.0f, 0.0f) == "Two octaves up");
    CHECK (EffectEditor::formatPitchShiftRatio (0.0f, 0.0f).startsWith ("1.000"));
    CHECK (EffectEditor::formatPitchShiftRatio (7.0f, 0.0f).startsWith ("1.498"));
    CHECK (EffectEditor::formatPitchShiftRatio (12.0f, 0.0f).startsWith ("2.000"));
    CHECK (EffectEditor::formatPitchShiftRatio (-12.0f, 0.0f).startsWith ("0.500"));

    // 4. 400 Hz octave DSP tests (-24, -12, 0, +12, +24 st -> peaks at 100, 200, 400, 800, 1600 Hz), dry & silence
    {
        constexpr double sr = 48000.0;
        constexpr int totalN = 24000;
        const std::array<std::pair<float, double>, 5> cases {{
            { -24.0f,  100.0 },
            { -12.0f,  200.0 },
            {   0.0f,  400.0 },
            {  12.0f,  800.0 },
            {  24.0f, 1600.0 }
        }};
        for (const auto& [st, expectedHz] : cases)
        {
            auto fx = dsp::createEffect (dsp::EffectType::pitchShift);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);
            fx->setParam (0, st);
            fx->setParam (1, 0.0f);
            fx->setParam (2, 60.0f);
            fx->setParam (3, 1.0f);
            fx->reset();

            std::vector<float> l (static_cast<size_t> (totalN), 0.0f);
            std::vector<float> r (static_cast<size_t> (totalN), 0.0f);
            fillPitchTestSignal (l, r, sr, 1); // 400 Hz sine
            for (int pos = 0; pos < totalN; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, totalN - pos), nullptr, nullptr, 120.0);

            const double targetDb = goertzelDb (l, 8192, 8192, expectedHz, sr);
            CHECK (targetDb > -18.0);
            for (const auto& [otherSt, otherHz] : cases)
            {
                juce::ignoreUnused (otherSt);
                if (std::abs (otherHz - expectedHz) > 1.0)
                    CHECK (targetDb > goertzelDb (l, 8192, 8192, otherHz, sr) + 12.0);
            }
        }

        // Dry (0% mix) leaves input untouched; silence remains zero
        {
            auto fx = dsp::createEffect (dsp::EffectType::pitchShift);
            fx->prepare (sr, 256);
            fx->setParam (0, 12.0f);
            fx->setParam (1, 50.0f);
            fx->setParam (2, 60.0f);
            fx->setParam (3, 0.0f);
            fx->reset();
            std::vector<float> l (2048u, 0.0f), r (2048u, 0.0f);
            fillPitchTestSignal (l, r, sr, 0);
            const auto origL = l;
            for (int pos = 0; pos < 2048; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);
            // Allow initial mix glide to settle at 0, then verify exact dry match
            float tailDiff = 0.0f;
            for (size_t i = 1024; i < 2048; ++i)
                tailDiff = std::max (tailDiff, std::abs (l[i] - origL[i]));
            CHECK (tailDiff < 1.0e-5f);
        }
        {
            auto fx = dsp::createEffect (dsp::EffectType::pitchShift);
            fx->prepare (sr, 256);
            fx->setParam (0, 24.0f);
            fx->setParam (1, 100.0f);
            fx->setParam (2, 60.0f);
            fx->setParam (3, 1.0f);
            fx->reset();
            std::vector<float> l (1024u, 0.0f), r (1024u, 0.0f);
            fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
            float maxAbs = 0.0f;
            for (float v : l) maxAbs = std::max (maxAbs, std::abs (v));
            CHECK (maxAbs == 0.0f);
        }
    }

    // 5. Bit-exact audio determinism & optional BEFORE baseline capture comparison
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRPITCHSHIFTER_CAPTURE_DIR", "");
    const bool writeCaptures = capDirStr.isNotEmpty();
    const std::filesystem::path qaDir       = writeCaptures ? std::filesystem::path (capDirStr.toStdString()) : std::filesystem::path {};
    const std::filesystem::path actualDir   = writeCaptures ? (qaDir / "actual") : std::filesystem::path {};
    const std::filesystem::path baselineDir = writeCaptures ? (qaDir / "baseline") : std::filesystem::path {};
    if (writeCaptures)
        std::filesystem::create_directories (actualDir);
    auto maybeSavePng = [&] (const juce::Image& img, const char* fileName)
    {
        REQUIRE (img.isValid());
        CHECK (countNonUniformPixels (img) > 10000);
        if (writeCaptures)
            savePng (img, actualDir / fileName);
    };
    {
        const auto after = renderFullPitchShiftParitySuite();
        const auto afterRepeat = renderFullPitchShiftParitySuite();
        REQUIRE (after.size() == afterRepeat.size());
        CHECK (after == afterRepeat);
        if (writeCaptures)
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

    // 6. Real FFT coherent-gain calibration & monophonic pitch estimator (440 Hz = A4 = 69, silence = nullopt)
    {
        constexpr int N = 8192;
        constexpr double sr = 48000.0;
        const double binFreq = 170.0 * sr / static_cast<double> (N); // ~996.09 Hz bin-centered
        std::vector<float> s (static_cast<size_t> (N), 0.0f);
        for (int i = 0; i < N; ++i)
            s[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * binFreq * static_cast<double> (i) / sr));
        const auto tel = EffectEditor::analyzePitchShiftStereoTelemetry (s.data(), s.data(), s.data(), s.data(), N, sr, 0.08);
        REQUIRE (tel.valid);
        CHECK_FALSE (tel.silence);
        const double u = std::log (binFreq / 20.0) / std::log (20000.0 / 20.0);
        const int idx = std::clamp (static_cast<int> (std::llround (u * 280.0)), 0, 280);
        float peakDb = -90.0f;
        for (int k = std::max (0, idx - 2); k <= std::min (280, idx + 2); ++k)
            peakDb = std::max (peakDb, tel.inputSpectrumDb[static_cast<size_t> (k)]);
        CHECK (peakDb == Approx (-6.02f).margin (1.5f));

        // 440 Hz pitch detection -> MIDI 69 (A4); silence -> nullopt
        std::vector<float> a4 (8192u, 0.0f);
        for (int i = 0; i < 8192; ++i)
            a4[static_cast<size_t> (i)] = 0.4f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / sr));
        const auto est = EffectEditor::pitchShiftEstimateMidiNote (a4.data(), 8192, 4096, sr);
        REQUIRE (est.has_value());
        CHECK (*est == Approx (69.0f).margin (0.01f));

        std::vector<float> zeros (8192u, 0.0f);
        CHECK_FALSE (EffectEditor::pitchShiftEstimateMidiNote (zeros.data(), 8192, 4096, sr).has_value());
    }

    // 7. Editor construction, unison defaults, honest unavailable state, XY pad, shortcuts, Hold, A/B, Help, Controls
    Studio studio;
    model::Effect fx;
    fx.id = studio.project().newId();
    fx.type = dsp::toString (dsp::EffectType::pitchShift);
    studio.project().mixer[0].effects.push_back (fx);
    studio.changed();

    EffectEditor ed (studio, fx.id);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    ed.resized();

    // Preserves native unison defaults (NOT Fifth Up!) and honest no-telemetry state
    CHECK (ed.pitchShiftViewMode() == 0);
    CHECK_FALSE (ed.pitchShiftHasTelemetry());
    CHECK_FALSE (ed.isPitchShiftHeld());
    CHECK (ed.controlsDrawerParamCount() == 4);
    CHECK_FALSE (ed.pitchShiftTimerRunning()); // stopped while hidden

    ed.setVisible (true);
    CHECK (ed.pitchShiftTimerRunning());
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds()), "state_07_default_no_telemetry.png");
    ed.setVisible (false);
    CHECK_FALSE (ed.pitchShiftTimerRunning());
    ed.setVisible (true);
    CHECK (ed.pitchShiftTimerRunning());

    // Set Fine = -11 ct and Window = 48 ms, then verify XY pad drag + clamp + cancel + single-undo + Reset preserve them!
    CHECK (ed.commitPitchShiftValueText (1, "-11 ct"));
    CHECK (ed.commitPitchShiftValueText (2, "48 ms"));
    CHECK (studio.project().findEffect (fx.id)->params["fine"] == Approx (-11.0f));
    CHECK (studio.project().findEffect (fx.id)->params["window"] == Approx (48.0f));

    // XY pad drag + cancel
    ed.beginPitchShiftPadDrag (0.5f, 1.0f);
    CHECK (ed.isPitchShiftPadDragging());
    ed.updatePitchShiftPadDrag (1.5f, -0.5f); // out-of-bounds must clamp to +24 st, 0%
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (24.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["fine"] == Approx (-11.0f));
    CHECK (studio.project().findEffect (fx.id)->params["window"] == Approx (48.0f));
    ed.endPitchShiftPadDrag (true); // cancel restores both semitones & mix
    CHECK_FALSE (ed.isPitchShiftPadDragging());
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (1.0f));

    // XY pad drag + commit -> ONE undo checkpoint for both axes!
    ed.beginPitchShiftPadDrag (0.5f, 1.0f);
    ed.updatePitchShiftPadDrag (0.0f, 0.25f); // -24 st, 25%
    ed.endPitchShiftPadDrag (false);
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (-24.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.25f));
    REQUIRE (studio.canUndo());
    studio.undo();
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (1.0f));
    REQUIRE (studio.canRedo());
    studio.redo();
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (-24.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.25f));

    // Pad Reset returns ONLY Semitones -> 0 and Mix -> 100%, preserving Fine & Window!
    ed.resetPitchShiftPad();
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (1.0f));
    CHECK (studio.project().findEffect (fx.id)->params["fine"] == Approx (-11.0f));
    CHECK (studio.project().findEffect (fx.id)->params["window"] == Approx (48.0f));

    // XY pad dual numeric entry
    CHECK (ed.commitPitchShiftPadText ("+7 st, 27%"));
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (7.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.27f));
    CHECK_FALSE (ed.commitPitchShiftPadText ("bad"));

    // Interval shortcuts set integer semitones & clear Fine=0 while preserving Window & Mix!
    ed.applyPitchShiftIntervalShortcut (-12);
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (-12.0f));
    CHECK (studio.project().findEffect (fx.id)->params["fine"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["window"] == Approx (48.0f));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.27f));
    ed.applyPitchShiftIntervalShortcut (0);
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["fine"] == Approx (0.0f));

    // Hold invariance & view switch releases Hold
    {
        const auto beforeParams = studio.project().findEffect (fx.id)->params;
        ed.setPitchShiftHeld (true);
        CHECK (ed.isPitchShiftHeld());
        CHECK (studio.project().findEffect (fx.id)->params == beforeParams);
        ed.setPitchShiftViewMode (1); // switching to Spectrum releases Hold
        CHECK (ed.pitchShiftViewMode() == 1);
        CHECK_FALSE (ed.isPitchShiftHeld());
        ed.setPitchShiftViewMode (0);
        CHECK (ed.pitchShiftViewMode() == 0);
    }

    // Inline text validation + A/B compare & directional copy
    CHECK (ed.commitPitchShiftValueText (0, "+12 st"));
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (12.0f));
    CHECK (ed.commitPitchShiftValueText (1, "+5 ct"));
    CHECK (studio.project().findEffect (fx.id)->params["fine"] == Approx (5.0f));
    CHECK (ed.commitPitchShiftValueText (2, "42 ms"));
    CHECK (studio.project().findEffect (fx.id)->params["window"] == Approx (42.0f));
    CHECK (ed.commitPitchShiftValueText (3, "29%"));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.29f));
    CHECK_FALSE (ed.commitPitchShiftValueText (0, "not-a-number"));

    ed.selectBank (0);
    ed.copyActiveBankToOther(); // A -> B
    ed.selectBank (1);
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (12.0f));
    CHECK (ed.commitPitchShiftValueText (0, "-7"));
    ed.copyActiveBankToOther(); // B -> A
    ed.selectBank (0);
    CHECK (studio.project().findEffect (fx.id)->params["semitones"] == Approx (-7.0f));

    // Help guide & non-modal Help overlay + Controls drawer mutual exclusion
    REQUIRE (guides::find ("mr-pitch-shifter") != nullptr);
    ed.setPitchShiftHelpOpen (true);
    CHECK (ed.isPitchShiftHelpOpen());
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds()), "state_08_help_overlay.png");
    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    CHECK_FALSE (ed.isPitchShiftHelpOpen());
    ed.setControlsDrawerOpen (false);
    CHECK_FALSE (ed.isControlsDrawerOpen());

    // 8. Capture all 6 SVG acceptance comparison states with real DSP-processed stereo telemetry
    auto captureState = [&] (const char* lookId, const std::string& presetName,
                             int phraseIndex, int viewMode, double cursorSec, const char* fileName)
    {
        applyLook (lookId);
        lnf.applyTokens();
        ed.lookAndFeelChanged();

        auto* e = studio.project().findEffect (fx.id);
        REQUIRE (e != nullptr);
        e->bypassed = false;
        applyPitchShiftPreset (studio, fx.id, presetName);
        e = studio.project().findEffect (fx.id);
        feedRealPitchShiftTelemetry (ed, *e, phraseIndex, cursorSec);
        CHECK (ed.pitchShiftHasTelemetry());
        ed.setPitchShiftViewMode (viewMode);
        ed.setSize (960, 508);
        ed.resized();

        auto img = ed.createComponentSnapshot (ed.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 50000);
        maybeSavePng (img, fileName);
    };

    // Frame 01: Fifth Up / Pitch / Studio Night
    captureState ("studio-night",  "Fifth Up",       0, 0, 0.0,  "state_01_fifth_up_pitch_studio_night.png");
    // Frame 02: Low Octave / Spectrum / Moss & Signal
    captureState ("moss-signal",   "Low Octave",     2, 1, 1.25, "state_02_low_octave_spectrum_moss.png");
    // Frame 03: Thick Lead / Pitch / Porcelain
    captureState ("porcelain",     "Thick Lead",     1, 0, 0.0,  "state_03_thick_lead_pitch_porcelain.png");
    // Frame 04: High Spark / Spectrum / Afterglow
    captureState ("afterglow",     "High Spark",     1, 1, 0.75, "state_04_high_spark_spectrum_afterglow.png");
    // Frame 05: Minor Third Up / Pitch / High Contrast
    captureState ("high-contrast", "Minor Third Up", 1, 0, 0.0,  "state_05_minor_third_up_pitch_high_contrast.png");
    // Frame 06: Major Third Up / Spectrum / Ember
    captureState ("ember",         "Major Third Up", 0, 1, 1.75, "state_06_major_third_up_spectrum_ember.png");

    // 9. All 14 factory Looks + custom JSON Look + scale matrix (50, 75, 100, 125, 150, 200%)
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
        doc.id = "custom-json-pitchshift-qa";
        doc.name = "Custom JSON PitchShifter QA";
        applyThemeDocument (doc);
        lnf.applyTokens();
        ed.lookAndFeelChanged();
        auto img = ed.createComponentSnapshot (ed.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 50000);
    }
    applyLook ("studio-night");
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

    // 10. AFTER UI paint timing (100 full paints at 960x508) & multi-instance open/teardown safety
    {
        applyPitchShiftPreset (studio, fx.id, "Fifth Up");
        auto* e = studio.project().findEffect (fx.id);
        feedRealPitchShiftTelemetry (ed, *e, 0, 0.0);
        ed.setPitchShiftViewMode (0);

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

        if (writeCaptures)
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

    // 11. Source invariants: pure ASCII (<= 127), LF-only, zero juce::Colours::, zero hardcoded hex juce::Colour(0x...)
    {
        const std::filesystem::path root (MS_SOURCE_DIR);
        for (const auto& rel : { "src/app/views/EffectEditor.h",
                                 "src/app/views/EffectEditor.cpp",
                                 "resources/guides/mr-pitch-shifter.json",
                                 "tests/app/MrPitchShifterViewTests.cpp" })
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
        const auto pos = cpp.find ("Isolated Mr Pitch Shifter v5.1 Presenter");
        REQUIRE (pos != std::string::npos);
        const auto endPos = cpp.find ("EffectEditor::EffectEditor (Studio& s", pos);
        REQUIRE (endPos != std::string::npos);
        const std::string psSlice = cpp.substr (pos, endPos - pos);
        CHECK (psSlice.find ("juce::Colours::") == std::string::npos);
        CHECK (psSlice.find ("juce::Colour (0x") == std::string::npos);
        CHECK (psSlice.find ("juce::Colour(0x") == std::string::npos);
    }

    ed.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
    lnf.applyTokens();
}
