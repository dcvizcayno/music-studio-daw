#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrAmpView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrAmp.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;

namespace
{
    constexpr double kSr = 48000.0;
    constexpr double kTwoPi = 2.0 * std::numbers::pi;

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
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    juce::File writeWavIr (const juce::File& dir,
                           const juce::String& name,
                           const std::vector<float>& left,
                           const std::vector<float>& right,
                           double sampleRate = kSr)
    {
        const auto file = dir.getChildFile (name);
        juce::AudioBuffer<float> buf (2, static_cast<int> (left.size()));
        for (size_t i = 0; i < left.size(); ++i)
        {
            buf.setSample (0, static_cast<int> (i), left[i]);
            buf.setSample (1, static_cast<int> (i), i < right.size() ? right[i] : left[i]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (sampleRate)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, static_cast<int> (left.size())));
        return file;
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrAmp);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrAmp);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);

        if (presetId.empty() || presetId == "default")
        {
            for (const auto& sp : specs)
                e->params[sp.id] = sp.defaultValue;
            e->bypassed = false;
            studio.changed();
            return;
        }

        const auto it = std::find_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        const auto vals = dsp::valuesFor (dsp::EffectType::mrAmp, *it);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        e->bypassed = false;
        studio.changed();
    }

    float paramVal (Studio& studio, model::Id fxId, const char* id)
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        if (const auto it = e->params.find (id); it != e->params.end())
            return it->second;
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrAmp))
            if (std::string_view (sp.id) == id)
                return sp.defaultValue;
        FAIL ("Unknown parameter id");
        return 0.0f;
    }

    // Feed real audio through the real MrAmp DSP processor and push stereo In/Out into MrAmpView
    void feedRealMrAmpAudio (MrAmpView& view, const model::Effect& e, int frames = 10240)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrAmp);
        REQUIRE (fx != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrAmp);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const auto it = e.params.find (specs[i].id);
            fx->setParam (static_cast<int> (i), it != e.params.end() ? it->second : specs[i].defaultValue);
        }
        fx->prepare (kSr, 512);
        fx->reset();

        // Guitar-chord harmonic test stimulus (110 Hz A2, 165 Hz E3, 220 Hz A3, 277 Hz C#4, 330 Hz E4)
        std::vector<float> inL (static_cast<size_t> (frames), 0.0f);
        std::vector<float> inR (static_cast<size_t> (frames), 0.0f);
        constexpr std::array<double, 5> notes {{ 110.0, 164.81, 220.0, 277.18, 329.63 }};
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / kSr;
            double sl = 0.0, sr = 0.0;
            for (size_t k = 0; k < notes.size(); ++k)
            {
                const double f = notes[k];
                const double w = 0.14 / (1.0 + 0.12 * static_cast<double> (k));
                const double s = std::sin (kTwoPi * f * t)
                               + 0.45 * std::sin (kTwoPi * 2.0 * f * t + 0.2)
                               + 0.22 * std::sin (kTwoPi * 3.0 * f * t + 0.5);
                const double pan = 1.0 + ((k % 2 == 0) ? 0.07 : -0.07);
                sl += w * s * pan;
                sr += w * s * (2.0 - pan);
            }
            inL[static_cast<size_t> (i)] = static_cast<float> (sl * 0.42);
            inR[static_cast<size_t> (i)] = static_cast<float> (sr * 0.42);
        }

        auto outL = inL;
        auto outR = inR;
        if (! e.bypassed)
        {
            for (int pos = 0; pos < frames; pos += 512)
            {
                const int n = std::min (512, frames - pos);
                fx->process (outL.data() + pos, outR.data() + pos, n, nullptr, nullptr, 120.0);
            }
        }

        view.notifyInsertDiscontinuity();
        view.pushInsertAudioBlock (inL.data(), inR.data(), outL.data(), outR.data(), frames, kSr);
        view.processPendingAnalyzerFramesForTest();
    }

    std::vector<float> renderMrAmpParitySuite (double sr = 48000.0)
    {
        dsp::mrAmp::RawIr cabA;
        cabA.sampleRate = sr;
        cabA.left.resize (512, 0.0f);
        for (size_t i = 0; i < cabA.left.size(); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            cabA.left[i] = static_cast<float> (0.015 * (0.8 * std::cos (kTwoPi * 420.0 * t)
                                                        + 0.35 * std::cos (kTwoPi * 1400.0 * t))
                                               * std::exp (-t * 280.0));
        }
        dsp::mrAmp::RawIr cabB = cabA;
        cabB.left.assign (cabA.left.size() + 27, 0.0f);
        for (size_t i = 0; i < cabA.left.size(); ++i)
            cabB.left[i + 27] = cabA.left[i] * 0.9f;

        const auto bankSingleA = dsp::mrAmp::prepareUserIrPair (cabA, {}, sr, true);
        const auto bankAligned = dsp::mrAmp::prepareUserIrPair (cabA, cabB, sr, true);
        const auto bankUnaligned = dsp::mrAmp::prepareUserIrPair (cabA, cabB, sr, false);

        auto renderCase = [sr] (const std::vector<std::pair<int, float>>& overrides,
                                std::shared_ptr<const dsp::mrAmp::PreparedIrBank> irBank,
                                bool silenceInput)
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrAmp);
            REQUIRE (fx != nullptr);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrAmp);
            for (size_t i = 0; i < specs.size(); ++i)
                fx->setParam (static_cast<int> (i), specs[i].defaultValue);
            for (const auto& [idx, val] : overrides)
                fx->setParam (idx, val);
            if (irBank != nullptr)
                dsp::mrAmp::setUserIrBank (*fx, std::move (irBank));
            fx->prepare (sr, 256);
            fx->reset();

            constexpr int frames = 8192;
            std::vector<float> l (frames, 0.0f), r (frames, 0.0f);
            if (! silenceInput)
            {
                for (int i = 0; i < frames; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const float env = (i < 6600) ? (0.35f + 0.15f * static_cast<float> (std::sin (kTwoPi * 3.0 * t))) : 0.0f;
                    l[static_cast<size_t> (i)] = env * (0.50f * static_cast<float> (std::sin (kTwoPi * 110.0 * t))
                                                      + 0.30f * static_cast<float> (std::sin (kTwoPi * 330.0 * t))
                                                      + 0.20f * static_cast<float> (std::sin (kTwoPi * 880.0 * t)));
                    r[static_cast<size_t> (i)] = env * (0.45f * static_cast<float> (std::sin (kTwoPi * 110.0 * t + 0.25))
                                                      + 0.28f * static_cast<float> (std::cos (kTwoPi * 440.0 * t))
                                                      + 0.18f * static_cast<float> (std::sin (kTwoPi * 1320.0 * t)));
                }
            }
            for (int pos = 0; pos < frames; pos += 256)
            {
                const int n = std::min (256, frames - pos);
                fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, 120.0);
            }
            std::vector<float> out;
            out.reserve (frames * 2);
            for (int i = 0; i < frames; ++i)
            {
                out.push_back (l[static_cast<size_t> (i)]);
                out.push_back (r[static_cast<size_t> (i)]);
            }
            return out;
        };

        std::vector<float> all;
        const auto append = [&all] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderCase ({}, nullptr, false));

        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrAmp);
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrAmp);
        REQUIRE (presets.size() == 6u);
        for (const auto& preset : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrAmp, preset);
            std::vector<std::pair<int, float>> ov;
            for (size_t i = 0; i < vals.size() && i < specs.size(); ++i)
                ov.emplace_back (static_cast<int> (i), vals[i]);
            append (renderCase (ov, nullptr, false));
        }

        append (renderCase ({ { dsp::mrAmp::oversampleIndex, 0.0f }, { dsp::mrAmp::modeIndex, 2.0f }, { dsp::mrAmp::driveIndex, 0.75f } }, nullptr, false));
        append (renderCase ({ { dsp::mrAmp::cabModeIndex, 1.0f }, { dsp::mrAmp::irBlendIndex, 0.0f } }, bankSingleA, false));
        append (renderCase ({ { dsp::mrAmp::cabModeIndex, 1.0f }, { dsp::mrAmp::irBlendIndex, 0.5f }, { dsp::mrAmp::irAlignIndex, 1.0f } }, bankAligned, false));
        append (renderCase ({ { dsp::mrAmp::cabModeIndex, 1.0f }, { dsp::mrAmp::irBlendIndex, 0.5f }, { dsp::mrAmp::irAlignIndex, 0.0f }, { dsp::mrAmp::irTrimIndex, 3.0f } }, bankUnaligned, false));
        append (renderCase ({}, nullptr, true));
        return all;
    }
}

TEST_CASE ("Mr Amp parameter contract, presets, coordinate math, and linear response accuracy", "[ui][mrAmp]")
{
    // 1. Exact 15-parameter contract (indices, IDs, ranges, defaults, toggles)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrAmp);
    REQUIRE (specs.size() == 15u);

    const std::array<const char*, 15> expectedIds {{
        "mode", "inputDb", "drive", "bass", "mid", "treble", "presence",
        "cabModel", "cabBypass", "oversample", "outputDb",
        "cabMode", "irBlend", "irAlign", "irTrimDb"
    }};
    const std::array<float, 15> expectedMin {{
        0.0f, -18.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, -24.0f,
        0.0f, 0.0f, 0.0f, -18.0f
    }};
    const std::array<float, 15> expectedMax {{
        2.0f, 18.0f, 1.0f, 10.0f, 10.0f, 10.0f, 10.0f,
        3.0f, 1.0f, 1.0f, 12.0f,
        1.0f, 1.0f, 1.0f, 18.0f
    }};
    const std::array<float, 15> expectedDef {{
        1.0f, 0.0f, 0.45f, 5.0f, 5.0f, 5.0f, 5.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.5f, 1.0f, 0.0f
    }};

    for (size_t i = 0; i < 15u; ++i)
    {
        CHECK (std::string (specs[i].id) == expectedIds[i]);
        CHECK (specs[i].min == Approx (expectedMin[i]));
        CHECK (specs[i].max == Approx (expectedMax[i]));
        CHECK (specs[i].defaultValue == Approx (expectedDef[i]));
    }
    CHECK (specs[dsp::mrAmp::outputIndex].defaultValue == Approx (0.0f)); // Keep native 0 dB default on fresh init
    CHECK (specs[dsp::mrAmp::cabBypassIndex].toggle);
    CHECK (specs[dsp::mrAmp::oversampleIndex].toggle);
    CHECK (specs[dsp::mrAmp::irAlignIndex].toggle);

    // 2. All 6 factory presets & sparse parameter defaults
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrAmp);
    REQUIRE (presets.size() == 6u);
    for (const auto& p : presets)
    {
        const auto vals = dsp::valuesFor (dsp::EffectType::mrAmp, p);
        REQUIRE (vals.size() == 15u);
        CHECK (vals[dsp::mrAmp::cabModeIndex] == Approx (0.0f));
        CHECK (vals[dsp::mrAmp::irBlendIndex] == Approx (0.5f));
        CHECK (vals[dsp::mrAmp::irAlignIndex] == Approx (1.0f));
        CHECK (vals[dsp::mrAmp::irTrimIndex] == Approx (0.0f));
    }

    // 3. Exact graph coordinate formulas from spec
    CHECK (MrAmpView::freqToGraphLogicalX (20.0) == Approx (60.0f).margin (0.01f));
    CHECK (MrAmpView::freqToGraphLogicalX (200.0) == Approx (60.0f + 496.0f / 3.0f).margin (0.05f));
    CHECK (MrAmpView::freqToGraphLogicalX (20000.0) == Approx (556.0f).margin (0.01f));
    CHECK (MrAmpView::gainDbToGraphLogicalY (0.0) == Approx (217.0f).margin (0.01f));
    CHECK (MrAmpView::gainDbToGraphLogicalY (18.0) == Approx (136.0f).margin (0.01f));
    CHECK (MrAmpView::gainDbToGraphLogicalY (-18.0) == Approx (298.0f).margin (0.01f));
    CHECK (MrAmpView::spectrumDbToGraphLogicalY (0.0) == Approx (136.0f).margin (0.01f));
    CHECK (MrAmpView::spectrumDbToGraphLogicalY (-90.0) == Approx (298.0f).margin (0.01f));
    CHECK (MrAmpView::fftSizeForSampleRate (48000.0) == 8192);
    CHECK (MrAmpView::fftSizeForSampleRate (96000.0) == 16384);

    // 4. Neutral tone stack is flat 0.0 dB; boosts/cuts match exact formulas
    CHECK (MrAmpView::computeToneStackMagnitudeDb (115.0, 5.0f, 5.0f, 5.0f, 5.0f, kSr) == Approx (0.0).margin (1e-4));
    CHECK (MrAmpView::computeToneStackMagnitudeDb (580.0, 5.0f, 10.0f, 5.0f, 5.0f, kSr) == Approx (9.0).margin (0.05));
    CHECK (MrAmpView::computeToneStackMagnitudeDb (580.0, 5.0f, 0.0f, 5.0f, 5.0f, kSr) == Approx (-9.0).margin (0.05));
    CHECK (MrAmpView::computeToneStackMagnitudeDb (4200.0, 5.0f, 5.0f, 5.0f, 10.0f, kSr) == Approx (6.0).margin (0.05));
    CHECK (MrAmpView::computeToneStackMagnitudeDb (30.0, 10.0f, 5.0f, 5.0f, 5.0f, kSr) > 7.5);
    CHECK (MrAmpView::computeToneStackMagnitudeDb (12000.0, 5.0f, 5.0f, 10.0f, 5.0f, kSr) > 9.0);

    // 5. All 4 built-in cabinets roll off sharply at 10 kHz and differ in midrange voicing
    std::array<double, 4> cab1k {};
    for (int cm = 0; cm < 4; ++cm)
    {
        const double hf = MrAmpView::computeBuiltInCabMagnitudeDb (10000.0, cm, kSr);
        CHECK (hf < -15.0);
        cab1k[static_cast<size_t> (cm)] = MrAmpView::computeBuiltInCabMagnitudeDb (950.0, cm, kSr);
    }
    CHECK (std::abs (cab1k[0] - cab1k[1]) > 1.5);
}

TEST_CASE ("Mr Amp UI gestures, A/B isolation, User IR response, session round-trip, and Help overlay", "[ui][mrAmp]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("moss-signal");
    lnf.applyTokens();

    {
        Studio studio;
        studio.project().mixer[0].name = "Master";
        const auto fxId = studio.project().addEffect (0, "mrAmp");
        REQUIRE (fxId != model::invalidId);

        MrAmpView view (studio, fxId);
        view.setSize (960, 508);
        view.resized();

        CHECK (view.controlsDrawerParamCount() == 15);
        CHECK_FALSE (view.hasLiveInsertTap()); // Honest unavailable state until real stereo tap pushes audio

        // 1. Linked pink vertical node drag: single undo checkpoint per gesture + mirrors knob
        const float bassBefore = paramVal (studio, fxId, "bass");
        CHECK (bassBefore == Approx (5.0f));
        view.beginNodeDrag (0); // Bass at 115 Hz
        CHECK (view.isNodeGestureActive());
        view.updateNodeDragDeltaDb (3.6f, false); // +2.0 bass units
        view.updateNodeDragDeltaDb (5.4f, false); // +3.0 bass units -> 8.0
        view.endNodeDrag();
        CHECK_FALSE (view.isNodeGestureActive());
        CHECK (paramVal (studio, fxId, "bass") == Approx (8.0f).margin (0.05f));

        // Single undo restores directly to 5.0
        REQUIRE (studio.undo());
        CHECK (paramVal (studio, fxId, "bass") == Approx (5.0f).margin (0.01f));

        // Fine precision drag (Shift) moves 6x slower
        view.beginNodeDrag (1); // Mid at 580 Hz
        view.updateNodeDragDeltaDb (5.4f, true); // +0.5 units
        view.endNodeDrag();
        CHECK (paramVal (studio, fxId, "mid") == Approx (5.5f).margin (0.05f));

        // 2. Exact numeric text entry via commitValueText
        CHECK (view.commitValueText (dsp::mrAmp::outputIndex, "-5.1 dB"));
        CHECK (paramVal (studio, fxId, "outputDb") == Approx (-5.1f).margin (0.01f));
        CHECK (view.commitValueText (dsp::mrAmp::driveIndex, "72%"));
        CHECK (paramVal (studio, fxId, "drive") == Approx (0.72f).margin (0.01f));

        // 3. A/B bank switching, directional copy, and Restore isolation
        applyPresetToEffect (studio, fxId, "mrAmpClean1x12");
        view.copyActiveBankToOther();
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        CHECK (view.commitValueText (dsp::mrAmp::trebleIndex, "8.4"));
        view.selectBank (0);
        CHECK (paramVal (studio, fxId, "treble") == Approx (6.2f).margin (0.01f));
        // Host bypass preserved across Restore
        if (auto* e = studio.project().findEffect (fxId))
            e->bypassed = true;
        studio.changed();
        CHECK (view.commitValueText (dsp::mrAmp::bassIndex, "9.0"));
        view.restoreActiveBankToPreset();
        CHECK (paramVal (studio, fxId, "bass") == Approx (5.4f).margin (0.01f));
        CHECK (studio.project().findEffect (fxId)->bypassed);
        view.selectBank (1);
        CHECK (paramVal (studio, fxId, "treble") == Approx (8.4f).margin (0.01f));

        // 4. User IR response curve: single IR, dual aligned vs unaligned, blend, trim, empty fallback, Cab bypass
        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("ms_mramp_view_test_" + juce::String (juce::Time::currentTimeMillis()));
        REQUIRE (tmpDir.createDirectory());

        std::vector<float> irUnit (512, 0.0f);
        irUnit[0] = 1.0f;
        std::vector<float> irDelayed (512, 0.0f);
        irDelayed[27] = 1.0f; // +27 samples delay -> comb notch at 48000 / 54 = 888.89 Hz when unaligned!

        const auto fileA = writeWavIr (tmpDir, "unit_a.wav", irUnit, irUnit, kSr);
        const auto fileB = writeWavIr (tmpDir, "delayed_b.wav", irDelayed, irDelayed, kSr);

        if (auto* e = studio.project().findEffect (fxId))
        {
            e->bypassed = false;
            for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrAmp))
                e->params[sp.id] = sp.defaultValue;
            e->params["cabMode"] = 1.0f;
            e->params["cabBypass"] = 0.0f;
            e->irPathA.clear();
            e->irPathB.clear();
        }
        studio.changed();

        // Empty User IR -> falls back cleanly to Tone stack only (0.0 dB flat, never cascades built-in cab!)
        CHECK_FALSE (view.hasLoadedUserIrForDisplay());
        CHECK (view.currentResponseDbAtHz (10000.0) == Approx (0.0).margin (0.05));

        // Load only Slot A (unit impulse) + +3.0 dB IR Trim -> flat +3.0 dB (zero built-in cab cascade!)
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->irPathA = fileA.getFullPathName().toStdString();
            e->params["irTrimDb"] = 3.0f;
        }
        studio.changed();
        CHECK (view.hasLoadedUserIrForDisplay());
        CHECK (view.currentResponseDbAtHz (1000.0) == Approx (3.0).margin (0.1));
        CHECK (view.currentResponseDbAtHz (10000.0) == Approx (3.0).margin (0.1));

        // Load Slot B (+27 smp shifted): Auto Align eliminates comb notch at 888.89 Hz; Align Off reveals deep notch!
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->irPathB = fileB.getFullPathName().toStdString();
            e->params["irBlend"] = 0.5f;
            e->params["irAlign"] = 1.0f;
            e->params["irTrimDb"] = 0.0f;
        }
        studio.changed();
        CHECK (view.displayedIrAlignmentShift() == 27);
        CHECK (view.currentResponseDbAtHz (888.89) == Approx (0.0).margin (0.15));

        if (auto* e = studio.project().findEffect (fxId))
            e->params["irAlign"] = 0.0f;
        studio.changed();
        CHECK (view.currentResponseDbAtHz (888.89) < -18.0); // Comb cancellation visible on linear response curve!

        // Cab Bypass excludes both built-in and User IR completely
        if (auto* e = studio.project().findEffect (fxId))
            e->params["cabBypass"] = 1.0f;
        studio.changed();
        CHECK (view.currentResponseDbAtHz (888.89) == Approx (0.0).margin (0.05));

        // 5. Session JSON round-trip preserves all 15 params & IR paths
        const auto json = app::projectToJson (studio.project());
        model::Project reloaded;
        REQUIRE (app::projectFromJson (json, reloaded).ok());
        const auto fxIt = std::find_if (reloaded.mixer[0].effects.begin(),
                                        reloaded.mixer[0].effects.end(),
                                        [] (const model::Effect& fx) { return fx.type == "mrAmp"; });
        REQUIRE (fxIt != reloaded.mixer[0].effects.end());
        CHECK (fxIt->type == "mrAmp");
        CHECK (fxIt->irPathA == fileA.getFullPathName().toStdString());
        CHECK (fxIt->irPathB == fileB.getFullPathName().toStdString());
        CHECK (fxIt->params.at ("cabMode") == Approx (1.0f));
        CHECK (fxIt->params.at ("cabBypass") == Approx (1.0f));

        // 6. Non-modal Help overlay & Controls drawer mutual exclusion (zero DialogWindow!)
        view.setHelpOverlayOpen (true);
        CHECK (view.isHelpOverlayOpen());
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        CHECK_FALSE (view.isHelpOverlayOpen());
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());

        auto helpComp = MrAmpView::createHelpContent (600, 440);
        REQUIRE (helpComp != nullptr);
        const auto helpSnap = helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false);
        CHECK (countNonUniformPixels (helpSnap) > 2000);

        tmpDir.deleteRecursively();
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr Amp off-audio-thread stereo FFT calibration, polarity, Hold, taps, silence, and reduced motion", "[ui][mrAmp][fft]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("moss-signal");
    lnf.applyTokens();

    {
        Studio studio;
        studio.project().mixer[0].name = "Master";
        const auto fxId = studio.project().addEffect (0, "mrAmp");
        REQUIRE (fxId != model::invalidId);

        MrAmpView view (studio, fxId);
        view.setSize (960, 508);
        view.resized();

        constexpr int N = 8192;
        const float ampMinus6 = 0.5f; // 20*log10(0.5) = -6.0206 dBFS

        // 1. Bin-centered stereo tones at -6.02 dBFS across 146, 1002, 2402, 6000, 12000 Hz
        constexpr std::array<double, 5> targetHz {{ 146.0, 1002.0, 2402.0, 6000.0, 12000.0 }};
        for (double hz : targetHz)
        {
            const int bin = static_cast<int> (std::lround (hz * static_cast<double> (N) / kSr));
            const double binHz = static_cast<double> (bin) * kSr / static_cast<double> (N);
            std::vector<float> tone (N);
            for (int i = 0; i < N; ++i)
                tone[static_cast<size_t> (i)] = ampMinus6 * static_cast<float> (std::sin (kTwoPi * binHz * static_cast<double> (i) / kSr));

            view.notifyInsertDiscontinuity();
            view.pushInsertAudioBlock (tone.data(), tone.data(), tone.data(), tone.data(), N, kSr);
            view.processPendingAnalyzerFramesForTest();

            const float measured = view.displayedSpectrumDbAtHz (binHz);
            INFO ("Bin-centered tone " << binHz << " Hz measured " << measured << " dBFS");
            CHECK (measured == Approx (-6.0206f).margin (0.35f));
        }

        // 2. Opposite-polarity stereo (L = +sine, R = -sine) must NOT cancel!
        {
            const int bin = static_cast<int> (std::lround (1002.0 * static_cast<double> (N) / kSr));
            const double binHz = static_cast<double> (bin) * kSr / static_cast<double> (N);
            std::vector<float> pos (N), neg (N);
            for (int i = 0; i < N; ++i)
            {
                const float v = ampMinus6 * static_cast<float> (std::sin (kTwoPi * binHz * static_cast<double> (i) / kSr));
                pos[static_cast<size_t> (i)] = v;
                neg[static_cast<size_t> (i)] = -v;
            }
            view.notifyInsertDiscontinuity();
            view.pushInsertAudioBlock (pos.data(), neg.data(), pos.data(), neg.data(), N, kSr);
            view.processPendingAnalyzerFramesForTest();
            CHECK (view.displayedSpectrumDbAtHz (binHz) == Approx (-6.0206f).margin (0.35f));
        }

        // 3. One-sided stereo (L = -6.02 dBFS, R = 0) -> half power = -9.03 dBFS
        {
            const int bin = static_cast<int> (std::lround (1002.0 * static_cast<double> (N) / kSr));
            const double binHz = static_cast<double> (bin) * kSr / static_cast<double> (N);
            std::vector<float> left (N), zeros (N, 0.0f);
            for (int i = 0; i < N; ++i)
                left[static_cast<size_t> (i)] = ampMinus6 * static_cast<float> (std::sin (kTwoPi * binHz * static_cast<double> (i) / kSr));

            view.notifyInsertDiscontinuity();
            view.pushInsertAudioBlock (left.data(), zeros.data(), left.data(), zeros.data(), N, kSr);
            view.processPendingAnalyzerFramesForTest();
            CHECK (view.displayedSpectrumDbAtHz (binHz) == Approx (-9.0309f).margin (0.35f));
        }

        // 4. Hold freezes spectrum while turning Drive or feeding silence; switching In/Out releases Hold
        {
            const float heldBefore = view.displayedSpectrumDbAtHz (1002.0);
            REQUIRE (heldBefore > -15.0f);
            view.setAnalyzerHold (true);
            CHECK (view.isAnalyzerHeld());

            // Change Drive and push silence while held -> held trace remains frozen!
            CHECK (view.commitValueText (dsp::mrAmp::driveIndex, "90%"));
            std::vector<float> zeros (N, 0.0f);
            view.pushInsertAudioBlock (zeros.data(), zeros.data(), zeros.data(), zeros.data(), N, kSr);
            view.processPendingAnalyzerFramesForTest();
            view.triggerAnalyzerTickForTest (1.5);
            CHECK (view.displayedSpectrumDbAtHz (1002.0) == Approx (heldBefore).margin (0.01f));

            // Switching tap from Out -> In automatically releases Hold!
            view.setAnalyzerTap (MrAmpView::AnalyzerTap::input);
            CHECK_FALSE (view.isAnalyzerHeld());
            CHECK (view.analyzerTap() == MrAmpView::AnalyzerTap::input);
        }

        // 5. Silence falls smoothly to -90 dBFS floor; clearInsertAudioTap resets cleanly
        {
            std::vector<float> zeros (N, 0.0f);
            view.notifyInsertDiscontinuity();
            view.pushInsertAudioBlock (zeros.data(), zeros.data(), zeros.data(), zeros.data(), N, kSr);
            view.processPendingAnalyzerFramesForTest();
            for (int t = 0; t < 20; ++t)
                view.triggerAnalyzerTickForTest (0.1);
            CHECK (view.displayedSpectrumDbAtHz (1002.0) <= -89.5f);

            view.clearInsertAudioTap();
            CHECK_FALSE (view.hasLiveInsertTap());
        }

        // 6. Reduced motion & hidden timer stop
        view.setReducedMotionOverride (true);
        CHECK (view.isReducedMotionActive());
        view.setVisible (false);
        CHECK_FALSE (view.isTimerRunningForTest());
        view.setVisible (true);
        CHECK (view.isTimerRunningForTest());
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr Amp hygiene, all 14 Looks + custom Look, scaling 50-200%, parity, and gated QA captures", "[ui][mrAmp][qa]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    // 1. Strict source hygiene on MrAmpView.h & MrAmpView.cpp: pure ASCII, LF-only, zero Colours::, zero hex literals
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const auto& rel : { "src/app/views/MrAmpView.h", "src/app/views/MrAmpView.cpp", "resources/guides/mr-amp.json" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Hygiene check: " << rel);
        CHECK (text.find ('\r') == std::string::npos);
        for (const unsigned char c : text)
            CHECK (c <= 127u);
        if (std::string_view (rel).ends_with (".h") || std::string_view (rel).ends_with (".cpp"))
        {
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("Colours::") == std::string::npos);
            CHECK (text.find ("0xff") == std::string::npos);
            CHECK (text.find ("0xFF") == std::string::npos);
        }
    }

    // 2. Scaling (50%-200%) & all 14 factory Looks + custom JSON ThemeDocument
    {
        applyLook ("moss-signal");
        lnf.applyTokens();

        Studio studio;
        studio.project().mixer[0].name = "Master";
        const auto fxId = studio.project().addEffect (0, "mrAmp");
        REQUIRE (fxId != model::invalidId);

        MrAmpView view (studio, fxId);
        view.setReducedMotionOverride (true);

        for (float sc : { 0.50f, 0.75f, 1.00f, 1.25f, 1.50f, 2.00f })
        {
            const int w = juce::roundToInt (960.0f * sc);
            const int h = juce::roundToInt (508.0f * sc);
            view.setSize (w, h);
            view.resized();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            CHECK (countNonUniformPixels (snap) > (w * h) / 6);
        }

        view.setSize (960, 508);
        view.resized();
        REQUIRE (factoryLooks().size() >= 14u);
        for (const auto& lk : factoryLooks())
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            CHECK (countNonUniformPixels (snap) > 40000);
        }

        auto customDoc = factoryThemeDocuments().front();
        customDoc.id = "custom-qa-mr-amp";
        customDoc.name = "Custom QA Amp";
        customDoc.colours["accent"]  = 0xff45d1c8u;
        customDoc.colours["warning"] = 0xfff0a038u;
        customDoc.colours["band7"]   = 0xfff06098u;
        applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto customSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (customSnap) > 40000);
    }

    // 3. Gated QA captures, bit-exact audio parity against baseline, and AFTER CPU benchmark
    if (const char* capEnv = std::getenv ("MS_MRAMP_CAPTURE_DIR"); capEnv != nullptr && *capEnv != '\0')
    {
        const std::filesystem::path qaRoot (capEnv);
        const auto baseDir = qaRoot / "baseline";
        const auto actDir = qaRoot / "actual";
        std::filesystem::create_directories (actDir);

        // Audio parity against baseline/audio_before.f32
        float measuredParityMaxDiff = -1.0f;
        const auto refPath = baseDir / "audio_before.f32";
        if (std::filesystem::exists (refPath))
        {
            std::ifstream in (refPath, std::ios::binary);
            REQUIRE (in.good());
            in.seekg (0, std::ios::end);
            const auto bytes = static_cast<size_t> (in.tellg());
            in.seekg (0, std::ios::beg);
            std::vector<float> baseline (bytes / sizeof (float));
            in.read (reinterpret_cast<char*> (baseline.data()), static_cast<std::streamsize> (bytes));

            const auto current = renderMrAmpParitySuite (kSr);
            REQUIRE (current.size() == baseline.size());
            measuredParityMaxDiff = 0.0f;
            for (size_t i = 0; i < current.size(); ++i)
                measuredParityMaxDiff = std::max (measuredParityMaxDiff, std::abs (current[i] - baseline[i]));
            CHECK (measuredParityMaxDiff == 0.0f);
        }

        // Capture all 6 SVG comparison states + extra QA views
        Studio capStudio;
        capStudio.project().mixer[0].name = "Master";
        const auto fxId = capStudio.project().addEffect (0, "mrAmp");
        REQUIRE (fxId != model::invalidId);

        MrAmpView view (capStudio, fxId);
        view.setSize (960, 508);
        view.resized();

        auto snapTo = [&] (const std::string& filename)
        {
            const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
            savePng (img, actDir / filename);
        };

        auto setLook = [&] (const char* lookId)
        {
            applyLook (lookId);
            lnf.applyTokens();
            view.lookAndFeelChanged();
        };

        // Honest runtime state without live insert tap (NO LIVE TAP, floor spectrum)
        setLook ("moss-signal");
        applyPresetToEffect (capStudio, fxId, "default");
        view.clearInsertAudioTap();
        snapTo ("runtime_no_tap_moss.png");

        // Frame 01: Moss & Signal, Custom (Edge, 1x12 Open, Drive 45%, Output -5.1 dB, Out tap)
        setLook ("moss-signal");
        applyPresetToEffect (capStudio, fxId, "default");
        if (auto* e = capStudio.project().findEffect (fxId))
            e->params["outputDb"] = -5.1f;
        capStudio.changed();
        view.setAnalyzerTap (MrAmpView::AnalyzerTap::output);
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));
        snapTo ("frame_01_edge_1x12_moss.png");

        // Frame 02: Studio Night, Sparkling Clean 1x12, In tap
        setLook ("studio-night");
        applyPresetToEffect (capStudio, fxId, "mrAmpClean1x12");
        view.setAnalyzerTap (MrAmpView::AnalyzerTap::input);
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));
        snapTo ("frame_02_clean_in_studio_night.png");

        // Frame 03: Porcelain, Tweed Edge of Breakup, Out tap
        setLook ("porcelain");
        applyPresetToEffect (capStudio, fxId, "mrAmpTweedEdge");
        view.setAnalyzerTap (MrAmpView::AnalyzerTap::output);
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));
        snapTo ("frame_03_tweed_porcelain.png");

        // Frame 04: Moss & Signal, British Crunch 4x12, Out tap
        setLook ("moss-signal");
        applyPresetToEffect (capStudio, fxId, "mrAmpBritCrunch");
        view.setAnalyzerTap (MrAmpView::AnalyzerTap::output);
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));
        snapTo ("frame_04_crunch_moss.png");

        // Frame 05: Afterglow, Tight Modern Rhythm, Out tap
        setLook ("afterglow");
        applyPresetToEffect (capStudio, fxId, "mrAmpTightRhythm");
        view.setAnalyzerTap (MrAmpView::AnalyzerTap::output);
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));
        snapTo ("frame_05_tight_rhythm_afterglow.png");

        // Frame 06: High Contrast, Direct Preamp (Cab Off) with User IR controls exposed
        setLook ("high-contrast");
        applyPresetToEffect (capStudio, fxId, "mrAmpDirectPreamp");
        if (auto* e = capStudio.project().findEffect (fxId))
            e->params["cabMode"] = 1.0f;
        capStudio.changed();
        view.setAnalyzerTap (MrAmpView::AnalyzerTap::output);
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));
        snapTo ("frame_06_direct_preamp_user_ir_hc.png");

        // Extra QA captures: Help overlay, Controls drawer, 50% scale, 150% scale
        setLook ("moss-signal");
        applyPresetToEffect (capStudio, fxId, "default");
        feedRealMrAmpAudio (view, *capStudio.project().findEffect (fxId));

        view.setHelpOverlayOpen (true);
        snapTo ("help_overlay_moss.png");
        view.setHelpOverlayOpen (false);

        view.setControlsDrawerOpen (true);
        snapTo ("controls_drawer_moss.png");
        view.setControlsDrawerOpen (false);

        view.setSize (480, 254);
        view.resized();
        snapTo ("scale_50_moss.png");

        view.setSize (1440, 762);
        view.resized();
        snapTo ("scale_150_moss.png");

        // AFTER 100-paint CPU benchmark at 960x508
        view.setSize (960, 508);
        view.resized();
        juce::Image scratch (juce::Image::ARGB, 960, 508, true);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (scratch);
            view.paintEntireComponent (g, false);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalMs = std::chrono::duration<double, std::milli> (t1 - t0).count();

        // FFT calibration summary metrics
        constexpr int N = 8192;
        std::array<double, 5> calFreqs {{ 146.0, 1002.0, 2402.0, 6000.0, 12000.0 }};
        std::array<float, 5> calMeasured {};
        for (size_t idx = 0; idx < calFreqs.size(); ++idx)
        {
            const int bin = static_cast<int> (std::lround (calFreqs[idx] * static_cast<double> (N) / kSr));
            const double binHz = static_cast<double> (bin) * kSr / static_cast<double> (N);
            std::vector<float> tone (N);
            for (int i = 0; i < N; ++i)
                tone[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (kTwoPi * binHz * static_cast<double> (i) / kSr));
            view.notifyInsertDiscontinuity();
            view.pushInsertAudioBlock (tone.data(), tone.data(), tone.data(), tone.data(), N, kSr);
            view.processPendingAnalyzerFramesForTest();
            calMeasured[idx] = view.displayedSpectrumDbAtHz (binHz);
        }

        {
            std::ofstream cf (actDir / "cpu_after.txt", std::ios::trunc);
            cf << std::fixed << std::setprecision (3)
               << "after_paint_100_total_ms=" << totalMs << "\n"
               << "after_paint_avg_ms=" << (totalMs / 100.0) << "\n";
        }
        {
            std::ofstream mf (actDir / "metrics.txt", std::ios::trunc);
            mf << std::fixed << std::setprecision (3)
               << "after_paint_100_total_ms=" << totalMs << "\n"
               << "after_paint_avg_ms=" << (totalMs / 100.0) << "\n"
               << "audio_parity_max_diff=" << std::setprecision (9) << measuredParityMaxDiff << "\n"
               << std::setprecision (3);
            for (size_t idx = 0; idx < calFreqs.size(); ++idx)
                mf << "fft_cal_" << static_cast<int> (calFreqs[idx]) << "hz_dbfs=" << calMeasured[idx] << "\n";
        }
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
