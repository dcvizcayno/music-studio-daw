#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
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

    std::vector<char> readAllBytes (const std::filesystem::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        return { std::istreambuf_iterator<char> (f), std::istreambuf_iterator<char>() };
    }

    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    void fillDrumTestSignal (std::vector<float>& l, std::vector<float>& r, double sampleRate)
    {
        const int n = static_cast<int> (l.size());
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        std::uint32_t seed = 857342u;
        auto noise = [&seed]() noexcept -> float
        {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float> (static_cast<double> (seed) / 2147483648.0 - 1.0);
        };
        auto addHit = [&] (double tSec, int kind, float gainL, float gainR)
        {
            const int start = static_cast<int> (std::llround (tSec * sampleRate));
            if (start < 0 || start >= n)
                return;
            const double dur = (kind == 0) ? 0.22 : (kind == 1 ? 0.28 : 0.08);
            const int len = std::min (n - start, static_cast<int> (std::llround (dur * sampleRate)));
            float lp = 0.0f, last = 0.0f;
            for (int k = 0; k < len; ++k)
            {
                const double u = static_cast<double> (k) / sampleRate;
                const float r0 = noise();
                const float z = r0 - last;
                last = r0;
                lp += 0.48f * (r0 - lp);
                float s = 0.0f;
                if (kind == 0)
                    s = static_cast<float> (std::sin (2.0 * std::numbers::pi * (50.0 * u + 2.8 * (1.0 - std::exp (-u * 52.0)))) * std::exp (-u * 12.0))
                        + 0.40f * z * static_cast<float> (std::exp (-u * 500.0));
                else if (kind == 1)
                    s = static_cast<float> ((0.42 * std::sin (2.0 * std::numbers::pi * 193.0 * u) + 0.22 * std::sin (2.0 * std::numbers::pi * 329.0 * u)) * std::exp (-u * 19.0))
                        + 0.72f * (lp + 0.3f * z) * static_cast<float> (std::exp (-u * 12.0));
                else
                    s = 0.70f * z * static_cast<float> (std::exp (-u * 48.0));
                const float env = std::min ({ 1.0f, static_cast<float> (k) / 24.0f, static_cast<float> (len - k) / 240.0f });
                l[static_cast<size_t> (start + k)] += gainL * s * env;
                r[static_cast<size_t> (start + k)] += gainR * s * env;
            }
        };
        addHit (0.020, 0, 0.42f, 0.40f);
        addHit (0.140, 2, 0.16f, 0.19f);
        addHit (0.260, 1, 0.45f, 0.43f);
        addHit (0.390, 0, 0.35f, 0.36f);
    }

    std::vector<float> renderTransientDeterministic (const std::array<float, 4>& p,
                                                     double sampleRate,
                                                     bool silentInput = false,
                                                     bool automate = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::transientShaper);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 4; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        const int total = static_cast<int> (std::llround (0.50 * sampleRate));
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        if (! silentInput)
            fillDrumTestSignal (l, r, sampleRate);

        for (int pos = 0, blk = 0; pos < total; pos += 256, ++blk)
        {
            if (automate)
            {
                const float frac = static_cast<float> (pos) / static_cast<float> (std::max (1, total));
                fx->setParam (0, -0.5f + 1.5f * frac);
                fx->setParam (1,  0.5f - 1.0f * frac);
            }
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        return out;
    }

    void applyTransientPreset (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::transientShaper);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        for (const auto& [k, v] : it->params)
            e->params[k] = v;
        studio.changed();
    }

    void setTransientMeasuredFromModel (EffectEditor& ed,
                                        float attack,
                                        float sustain,
                                        float outputDb,
                                        float mix,
                                        bool active,
                                        EffectEditor::TransientDisplaySource refSrc)
    {
        const auto m = EffectEditor::computeTransientModel (attack, sustain, outputDb, mix, active, refSrc);
        ed.setTransientMeasuredBins (m.bins, m.peakLinear, m.valid);
    }
}

TEST_CASE ("Mr Transient Shaper v5.1 contract, model equations, presets, interactions, isolation and captures", "[ui][mrTransientShaper]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Exact 4-parameter contract (IDs, order, ranges, defaults, latency)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::transientShaper);
    REQUIRE (specs.size() == 4u);
    CHECK (specs[0].id == std::string ("attack"));
    CHECK (specs[0].min == Approx (-1.0f));
    CHECK (specs[0].max == Approx (1.0f));
    CHECK (specs[0].defaultValue == Approx (0.0f));
    CHECK_FALSE (specs[0].logarithmic);
    CHECK_FALSE (specs[0].toggle);

    CHECK (specs[1].id == std::string ("sustain"));
    CHECK (specs[1].min == Approx (-1.0f));
    CHECK (specs[1].max == Approx (1.0f));
    CHECK (specs[1].defaultValue == Approx (0.0f));
    CHECK_FALSE (specs[1].logarithmic);
    CHECK_FALSE (specs[1].toggle);

    CHECK (specs[2].id == std::string ("output"));
    CHECK (specs[2].min == Approx (-12.0f));
    CHECK (specs[2].max == Approx (12.0f));
    CHECK (specs[2].defaultValue == Approx (0.0f));
    CHECK_FALSE (specs[2].logarithmic);
    CHECK_FALSE (specs[2].toggle);

    CHECK (specs[3].id == std::string ("mix"));
    CHECK (specs[3].min == Approx (0.0f));
    CHECK (specs[3].max == Approx (1.0f));
    CHECK (specs[3].defaultValue == Approx (1.0f));
    CHECK_FALSE (specs[3].logarithmic);
    CHECK_FALSE (specs[3].toggle);

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::transientShaper));
    {
        auto fx = dsp::createEffect (dsp::EffectType::transientShaper);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. All 20 factory presets across 4 groups (Drums 10, Strings 6, Keys 2, Bus 2)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::transientShaper);
    REQUIRE (presets.size() == 20u);
    int drums = 0, strings = 0, keys = 0, bus = 0;
    for (const auto& p : presets)
    {
        if (p.group == "Drums") ++drums;
        else if (p.group == "Strings") ++strings;
        else if (p.group == "Keys") ++keys;
        else if (p.group == "Bus") ++bus;
        const auto vals = dsp::valuesFor (dsp::EffectType::transientShaper, p);
        REQUIRE (vals.size() == 4u);
        for (float v : vals)
            CHECK (std::isfinite (v));
    }
    CHECK (drums == 10);
    CHECK (strings == 6);
    CHECK (keys == 2);
    CHECK (bus == 2);

    // 3. Documented model equations & formatting verification
    {
        // Frame 01 / 02: Break Tightener (+26%, -32%, -1.5 dB, 80%) on drum loop -> approx -0.5 dBFS
        const auto mBreak = EffectEditor::computeTransientModel (0.26f, -0.32f, -1.5f, 0.80f, true,
                                                                 EffectEditor::TransientDisplaySource::modelDrumLoop);
        REQUIRE (mBreak.bins.size() == 800u);
        CHECK (mBreak.valid);
        CHECK (mBreak.peakDb == Approx (-0.5f).margin (0.20f));
        float maxGain = -100.0f, minGain = 100.0f;
        for (const auto& b : mBreak.bins)
        {
            maxGain = std::max (maxGain, b.wetGainDb);
            minGain = std::min (minGain, b.wetGainDb);
        }
        CHECK (maxGain > 3.0f);  // Positive attack spike
        CHECK (minGain < -2.0f); // Negative sustain tail dip

        // Frame 03: Custom overshoot (+100%, +57%, +7.2 dB, 100%) on drum loop -> approx +17.2 dBFS, overshoot > 1.0
        const auto mOver = EffectEditor::computeTransientModel (1.0f, 0.57f, 7.2f, 1.0f, true,
                                                                EffectEditor::TransientDisplaySource::modelDrumLoop);
        CHECK (mOver.peakLinear > 1.0f);
        CHECK (mOver.peakDb == Approx (17.2f).margin (0.30f));

        // Frame 04: Room Tails (-10%, +50%, -2.5 dB, 80%) on snare hit -> approx -12.6 dBFS
        const auto mRoom = EffectEditor::computeTransientModel (-0.10f, 0.50f, -2.5f, 0.80f, true,
                                                                EffectEditor::TransientDisplaySource::modelSnareHit);
        CHECK (mRoom.peakDb == Approx (-12.6f).margin (0.25f));

        // Frame 05: Default on silence -> exact 0 peak, minus infinity dBFS
        const auto mSil = EffectEditor::computeTransientModel (0.0f, 0.0f, 0.0f, 1.0f, true,
                                                               EffectEditor::TransientDisplaySource::modelSilence);
        CHECK (mSil.peakLinear == 0.0f);
        CHECK (EffectEditor::formatTransientPeakDb (mSil.peakLinear, true)
               == juce::String::fromUTF8 ("\xE2\x88\x92\xE2\x88\x9E") + " dBFS");

        // Frame 06: Parallel Punch (+68%, -20%, -4.0 dB, 40%) bypassed -> dry (-8.0 dBFS), zero applied wet gain
        const auto mByp = EffectEditor::computeTransientModel (0.68f, -0.20f, -4.0f, 0.40f, false,
                                                               EffectEditor::TransientDisplaySource::modelDrumLoop);
        CHECK (mByp.peakDb == Approx (-8.0f).margin (0.15f));
        float maxBypGain = 0.0f;
        for (const auto& b : mByp.bins)
            maxBypGain = std::max (maxBypGain, std::fabs (b.wetGainDb));
        CHECK (maxBypGain == 0.0f);

        // Mix 0% active: dry output (-8.0 dBFS) while wet shaping detector remains active (non-zero orange line)
        const auto mDry = EffectEditor::computeTransientModel (0.68f, -0.20f, -4.0f, 0.0f, true,
                                                               EffectEditor::TransientDisplaySource::modelDrumLoop);
        CHECK (mDry.peakDb == Approx (-8.0f).margin (0.15f));
        float maxDryWetGain = 0.0f;
        for (const auto& b : mDry.bins)
            maxDryWetGain = std::max (maxDryWetGain, std::fabs (b.wetGainDb));
        CHECK (maxDryWetGain > 4.0f);

        // Formatting precision (preserving fractional -0.75 dB!)
        CHECK (EffectEditor::formatTransientParamValue ("output", -0.75) == "-0.75 dB");
        CHECK (EffectEditor::formatTransientParamValue ("output", -1.5) == "-1.5 dB");
        CHECK (EffectEditor::formatTransientParamValue ("output", 7.2) == "+7.2 dB");
        CHECK (EffectEditor::formatTransientParamValue ("output", 0.0) == "0.0 dB");
        CHECK (EffectEditor::formatTransientParamValue ("attack", 0.26) == "+26%");
        CHECK (EffectEditor::formatTransientParamValue ("sustain", -0.32) == "-32%");
        CHECK (EffectEditor::formatTransientParamValue ("attack", 0.0) == "0%");
        CHECK (EffectEditor::formatTransientParamValue ("mix", 0.80) == "80%");
        CHECK (EffectEditor::formatTransientPeakDb (0.0f, false) == "--");
    }

    // 4. DSP sanity: dry Mix 0% identity after glide, silence stays silent
    {
        auto fx = dsp::createEffect (dsp::EffectType::transientShaper);
        fx->prepare (48000.0, 256);
        fx->setParam (0, 1.0f);
        fx->setParam (1, -1.0f);
        fx->setParam (2, 12.0f);
        fx->setParam (3, 0.0f);
        fx->reset();

        std::vector<float> settleL (2048, 0.0f), settleR (2048, 0.0f);
        fx->process (settleL.data(), settleR.data(), 2048, nullptr, nullptr, 120.0);

        std::vector<float> inL (4096), inR (4096);
        fillDrumTestSignal (inL, inR, 48000.0);
        auto outL = inL, outR = inR;
        for (int pos = 0; pos < 4096; pos += 256)
            fx->process (outL.data() + pos, outR.data() + pos, 256, nullptr, nullptr, 120.0);
        float maxDryDiff = 0.0f;
        for (size_t i = 0; i < inL.size(); ++i)
            maxDryDiff = std::max ({ maxDryDiff, std::fabs (outL[i] - inL[i]), std::fabs (outR[i] - inR[i]) });
        CHECK (maxDryDiff < 1.0e-5f);

        const auto silent = renderTransientDeterministic ({ 1.0f, 1.0f, 12.0f, 1.0f }, 48000.0, true, false);
        float maxSilent = 0.0f;
        for (float s : silent)
            maxSilent = std::max (maxSilent, std::fabs (s));
        CHECK (maxSilent == 0.0f);
    }

    // 5. Real EffectEditor interaction: Default startup, honest Model mode, view switching, ID-bound editing, A/B, drawer, undo
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    const auto tsId = song.addEffect (0, "transientShaper");
    const auto compId = song.addEffect (0, "compressor");
    REQUIRE (tsId != model::invalidId);
    REQUIRE (compId != model::invalidId);
    studio.changed();

    EffectEditor ed (studio, tsId);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    ed.sendLookAndFeelChange();

    // Opens on real session Default (never forces Break Tightener!) and honest Model mode
    CHECK (ed.visiblePrimaryControlCount() == 4);
    CHECK (ed.controlsDrawerParamCount() == 4);
    CHECK (ed.transientViewMode() == 0);
    CHECK (ed.transientIsModelMode());
    CHECK (ed.currentPresetLabel() == "Default");
    {
        const auto* e = studio.project().findEffect (tsId);
        REQUIRE (e != nullptr);
        CHECK (e->params.empty());
    }

    // Waveform <-> Envelope switch & hover inspection are display-only (never modify params or preset!)
    const auto paramsBeforeDisplay = studio.project().findEffect (tsId)->params;
    ed.setTransientViewMode (1);
    CHECK (ed.transientViewMode() == 1);
    ed.setTransientHoverBin (120);
    CHECK (ed.transientHoverBin() == std::optional<int> (120));
    ed.setTransientHoverBin (std::nullopt);
    CHECK_FALSE (ed.transientHoverBin().has_value());
    ed.setTransientViewMode (0);
    CHECK (ed.transientViewMode() == 0);
    CHECK (studio.project().findEffect (tsId)->params == paramsBeforeDisplay);

    // Inline typing by ID (percent conversion once, fractional dB preserved, UTF-8 minus, invalid rejected, undo)
    CHECK (ed.commitTransientValueText ("attack", "+100%"));
    CHECK (ed.commitTransientValueText ("sustain", "+57%"));
    CHECK (ed.commitTransientValueText ("output", "+7.2 dB"));
    CHECK (ed.commitTransientValueText ("mix", "100%"));
    {
        const auto* e = studio.project().findEffect (tsId);
        CHECK (e->params.at ("attack") == Approx (1.0f));
        CHECK (e->params.at ("sustain") == Approx (0.57f));
        CHECK (e->params.at ("output") == Approx (7.2f));
        CHECK (e->params.at ("mix") == Approx (1.0f));
    }
    CHECK (ed.commitTransientValueText ("output", juce::String::fromUTF8 ("\xE2\x88\x92") + "0.75 dB"));
    CHECK (studio.project().findEffect (tsId)->params.at ("output") == Approx (-0.75f));
    CHECK_FALSE (ed.commitTransientValueText ("attack", "not-a-number"));
    CHECK_FALSE (ed.commitTransientValueText ("unknown", "50"));

    // Undo restores previous value
    REQUIRE (studio.canUndo());
    studio.undo();
    CHECK (studio.project().findEffect (tsId)->params.at ("output") == Approx (7.2f));

    // A/B banks + directional copy + restore
    ed.selectBank (1);
    CHECK (ed.activeBankIndex() == 1);
    CHECK (ed.commitTransientValueText ("attack", "-40%"));
    ed.copyActiveBankToOther(); // B -> A
    ed.selectBank (0);
    CHECK (ed.activeBankIndex() == 0);
    CHECK (studio.project().findEffect (tsId)->params.at ("attack") == Approx (-0.40f));
    ed.restoreActiveBankToPreset();
    CHECK (studio.project().findEffect (tsId)->params.at ("attack") == Approx (0.0f));

    // Controls * 4 drawer opens & closes cleanly
    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    ed.setControlsDrawerOpen (false);
    CHECK_FALSE (ed.isControlsDrawerOpen());

    // 6. Static clean-room invariants on touched files (0 juce::Colours::, 0 hardcoded hex, 0 non-ASCII)
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        const std::array<const char*, 2> codeFiles { {
            "src/app/views/EffectEditor.h",
            "src/app/views/EffectEditor.cpp"
        } };
        for (const char* rel : codeFiles)
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Static colour audit: " << rel);
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        }
        const std::array<const char*, 3> asciiFiles { {
            "src/app/views/EffectEditor.h",
            "src/app/views/EffectEditor.cpp",
            "tests/app/MrTransientShaperViewTests.cpp"
        } };
        for (const char* rel : asciiFiles)
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Pure-ASCII audit: " << rel);
            int nonAscii = 0;
            for (const unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
        }
    }

    // 7. Visual captures, audio/contract/sibling parity, and CPU benchmark when MS_MRTRANSIENT_CAPTURE_DIR is set
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTRANSIENT_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Contract file
        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=transientShaper\n";
            cf << "displayName=" << dsp::displayName (dsp::EffectType::transientShaper) << "\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::transientShaper) ? 1 : 0) << "\n";
            auto fx = dsp::createEffect (dsp::EffectType::transientShaper);
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0) << "|" << (specs[i].toggle ? 1 : 0) << "\n";
            }
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::transientShaper, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals)
                    cf << "|" << v;
                cf << "\n";
            }
        }

        // Deterministic audio renders (identical order to baseline!)
        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };
        append (renderTransientDeterministic ({ 0.0f, 0.0f, 0.0f, 1.0f }, 44100.0));
        append (renderTransientDeterministic ({ 0.0f, 0.0f, 0.0f, 1.0f }, 48000.0));
        append (renderTransientDeterministic ({ 0.0f, 0.0f, 0.0f, 1.0f }, 96000.0));
        for (const auto& p : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::transientShaper, p);
            REQUIRE (vals.size() == 4u);
            append (renderTransientDeterministic ({ vals[0], vals[1], vals[2], vals[3] }, 48000.0));
        }
        append (renderTransientDeterministic ({ 1.0f, 0.57f, 7.2f, 1.0f }, 48000.0));
        append (renderTransientDeterministic ({ 1.0f, -1.0f, 12.0f, 0.0f }, 48000.0));
        append (renderTransientDeterministic ({ 1.0f, 1.0f, 12.0f, 1.0f }, 48000.0, true, false));
        append (renderTransientDeterministic ({ 0.0f, 0.0f, 0.0f, 1.0f }, 44100.0, false, true));
        append (renderTransientDeterministic ({ 0.0f, 0.0f, 0.0f, 1.0f }, 48000.0, false, true));
        append (renderTransientDeterministic ({ 0.0f, 0.0f, 0.0f, 1.0f }, 96000.0, false, true));
        {
            std::ofstream af (outDir / "audio_mrtransientshaper.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (allAudio.data()),
                      static_cast<std::streamsize> (allAudio.size() * sizeof (float)));
        }

        auto snapTo = [&] (const char* filename)
        {
            const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 5000);
            savePng (snap, outDir / filename);
        };

        auto setCustomPose = [&] (float atk, float sus, float outDb, float mix, bool byp)
        {
            if (auto* e = studio.project().findEffect (tsId))
            {
                e->params["attack"] = atk;
                e->params["sustain"] = sus;
                e->params["output"] = outDb;
                e->params["mix"] = mix;
                e->bypassed = byp;
            }
            studio.changed();
        };

        // --- All 6 SVG Target States (Measured Telemetry View) ---
        // Frame 01: Moss & Signal, Break Tightener, Waveform
        applyLook ("moss-signal");
        lnf.applyTokens();
        applyTransientPreset (studio, tsId, "mrTransientShaperBreakTightener");
        if (auto* e = studio.project().findEffect (tsId)) e->bypassed = false;
        studio.changed();
        ed.setSize (960, 508);
        ed.setTransientViewMode (0);
        setTransientMeasuredFromModel (ed, 0.26f, -0.32f, -1.5f, 0.80f, true, EffectEditor::TransientDisplaySource::modelDrumLoop);
        ed.sendLookAndFeelChange();
        snapTo ("actual-01-moss-break-tightener-waveform.png");

        // Frame 02: Moss & Signal, Break Tightener, Envelope
        ed.setTransientViewMode (1);
        snapTo ("actual-02-moss-break-tightener-envelope.png");

        // Frame 03: Porcelain, Custom (+100% Attack, +57% Sustain, +7.2 dB Output, 100% Mix), Waveform + red overshoot markers
        applyLook ("porcelain");
        lnf.applyTokens();
        if (auto* e = studio.project().findEffect (tsId))
        {
            e->params.clear();
            e->bypassed = false;
        }
        studio.changed();
        {
            EffectEditor customEd (studio, tsId);
            customEd.setLookAndFeel (&lnf);
            customEd.setSize (960, 508);
            setCustomPose (1.0f, 0.57f, 7.2f, 1.0f, false);
            customEd.setTransientViewMode (0);
            setTransientMeasuredFromModel (customEd, 1.0f, 0.57f, 7.2f, 1.0f, true, EffectEditor::TransientDisplaySource::modelDrumLoop);
            customEd.sendLookAndFeelChange();
            const auto s3 = customEd.createComponentSnapshot (customEd.getLocalBounds(), false);
            REQUIRE (s3.isValid());
            savePng (s3, outDir / "actual-03-porcelain-custom-overshoot.png");
            customEd.setLookAndFeel (nullptr);
        }

        // Frame 04: Studio Night, Room Tails, Single Snare, Envelope
        applyLook ("studio-night");
        lnf.applyTokens();
        applyTransientPreset (studio, tsId, "mrTransientShaperRoomTails");
        if (auto* e = studio.project().findEffect (tsId)) e->bypassed = false;
        studio.changed();
        ed.setTransientViewMode (1);
        setTransientMeasuredFromModel (ed, -0.10f, 0.50f, -2.5f, 0.80f, true, EffectEditor::TransientDisplaySource::modelSnareHit);
        ed.sendLookAndFeelChange();
        snapTo ("actual-04-studio-night-room-tails.png");

        // Frame 05: High Contrast, 50% (480x254), Default, Silence (-inf dBFS)
        applyLook ("high-contrast");
        lnf.applyTokens();
        if (auto* e = studio.project().findEffect (tsId))
        {
            e->params.clear();
            e->bypassed = false;
        }
        studio.changed();
        {
            EffectEditor silEd (studio, tsId);
            silEd.setLookAndFeel (&lnf);
            silEd.setTransientViewMode (0);
            setTransientMeasuredFromModel (silEd, 0.0f, 0.0f, 0.0f, 1.0f, true, EffectEditor::TransientDisplaySource::modelSilence);
            silEd.setSize (480, 254);
            silEd.sendLookAndFeelChange();
            const auto s5 = silEd.createComponentSnapshot (silEd.getLocalBounds(), false);
            REQUIRE (s5.isValid());
            savePng (s5, outDir / "actual-05-high-contrast-50pct-default-silence.png");
            silEd.setLookAndFeel (nullptr);
        }

        // Frame 06: Moss & Signal, 50% (480x254), Parallel Punch, Bypassed
        applyLook ("moss-signal");
        lnf.applyTokens();
        applyTransientPreset (studio, tsId, "mrTransientShaperParallelPunch");
        if (auto* e = studio.project().findEffect (tsId)) e->bypassed = true;
        studio.changed();
        ed.setTransientViewMode (0);
        setTransientMeasuredFromModel (ed, 0.68f, -0.20f, -4.0f, 0.40f, false, EffectEditor::TransientDisplaySource::modelDrumLoop);
        ed.setSize (480, 254);
        ed.sendLookAndFeelChange();
        snapTo ("actual-06-moss-50pct-parallel-punch-bypass.png");

        // --- Honest Production Model Fallback States (fresh open on Default session) ---
        if (auto* e = studio.project().findEffect (tsId))
        {
            e->params.clear();
            e->bypassed = false;
        }
        studio.changed();
        {
            EffectEditor defEd (studio, tsId);
            defEd.setLookAndFeel (&lnf);
            defEd.setSize (960, 508);
            CHECK (defEd.transientIsModelMode());
            CHECK (defEd.currentPresetLabel() == "Default");
            defEd.sendLookAndFeelChange();
            const auto sd = defEd.createComponentSnapshot (defEd.getLocalBounds(), false);
            REQUIRE (sd.isValid());
            savePng (sd, outDir / "actual-model-default-moss.png");
            defEd.setLookAndFeel (nullptr);
        }
        ed.setSize (960, 508);
        ed.clearTransientMeasuredBins();
        CHECK (ed.transientIsModelMode());
        ed.setTransientViewMode (0);
        ed.sendLookAndFeelChange();

        // Model mode + Break Tightener + hover probe
        applyTransientPreset (studio, tsId, "mrTransientShaperBreakTightener");
        ed.setTransientHoverBin (245);
        snapTo ("actual-model-break-tightener-hover.png");
        ed.setTransientHoverBin (std::nullopt);

        // Mix 0% active (dry waveform + orange wet shaping + "Wet gain * dry mix")
        setCustomPose (0.68f, -0.20f, -4.0f, 0.0f, false);
        snapTo ("actual-mix0-dry-wet-gain.png");

        // Unavailable telemetry state ("--")
        applyLook ("studio-night");
        lnf.applyTokens();
        ed.setTransientMeasuredBins ({}, 0.0f, false);
        ed.sendLookAndFeelChange();
        snapTo ("actual-unavailable-telemetry.png");

        // --- Scales: 50%, 69%, 70%, 75%, 125%, 150%, 200% (in Moss & Signal, Break Tightener, Model mode) ---
        applyLook ("moss-signal");
        lnf.applyTokens();
        ed.clearTransientMeasuredBins();
        applyTransientPreset (studio, tsId, "mrTransientShaperBreakTightener");
        if (auto* e = studio.project().findEffect (tsId)) e->bypassed = false;
        studio.changed();
        ed.setTransientViewMode (0);
        const std::array<std::pair<int, const char*>, 7> scales { {
            {  50, "actual-scale-50pct.png"  },
            {  69, "actual-scale-69pct.png"  },
            {  70, "actual-scale-70pct.png"  },
            {  75, "actual-scale-75pct.png"  },
            { 125, "actual-scale-125pct.png" },
            { 150, "actual-scale-150pct.png" },
            { 200, "actual-scale-200pct.png" }
        } };
        for (const auto& [pct, fname] : scales)
        {
            ed.setSize (juce::roundToInt (960.0f * static_cast<float> (pct) / 100.0f),
                        juce::roundToInt (508.0f * static_cast<float> (pct) / 100.0f));
            ed.sendLookAndFeelChange();
            snapTo (fname);
        }
        ed.setSize (960, 508);

        // --- Looks: Dusk Rose, Paper Atelier, High Contrast 100%, External JSON custom ---
        for (const auto& [lookId, fname] : std::array<std::pair<const char*, const char*>, 3> { {
            { "dusk-rose",     "actual-look-dusk-rose.png" },
            { "paper-atelier", "actual-look-paper-atelier.png" },
            { "high-contrast", "actual-look-high-contrast-100pct.png" }
        } })
        {
            applyLook (lookId);
            lnf.applyTokens();
            ed.sendLookAndFeelChange();
            snapTo (fname);
        }

        // External JSON custom theme (real shipped Midnight-Mint.mrtheme.json)
        {
            const auto jsonPath = std::filesystem::path (MS_SOURCE_DIR) / "resources" / "themes" / "examples" / "Midnight-Mint.mrtheme.json";
            const auto json = readWholeFile (jsonPath);
            const auto parsed = model::theme::parseThemeJson (json, "Midnight-Mint.mrtheme.json");
            REQUIRE (parsed.ok());
            applyThemeDocument (*parsed.theme);
            lnf.applyTokens();
            ed.sendLookAndFeelChange();
            snapTo ("actual-look-external-json.png");
        }

        // Reduced motion + Controls * 4 drawer
        applyLook ("moss-signal");
        lnf.applyTokens();
        setup::setReducedMotionEnabled (true);
        ed.sendLookAndFeelChange();
        snapTo ("actual-reduced-motion.png");
        setup::setReducedMotionEnabled (savedReducedMotion);

        ed.setControlsDrawerOpen (true);
        snapTo ("actual-controls-drawer.png");
        ed.setControlsDrawerOpen (false);

        // Neighboring dynamics editor isolation (Compressor, Dusk Rose, 960x508)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        {
            EffectEditor compEd (studio, compId);
            compEd.setLookAndFeel (&lnf);
            compEd.setSize (960, 508);
            compEd.sendLookAndFeelChange();
            const auto compSnap = compEd.createComponentSnapshot (compEd.getLocalBounds(), false);
            REQUIRE (compSnap.isValid());
            CHECK (countNonUniformPixels (compSnap) > 10000);
            savePng (compSnap, outDir / "after-compressor-init.png");
            compEd.setLookAndFeel (nullptr);
        }

        // CPU benchmark (closed DSP, open idle cached, open active)
        applyLook ("moss-signal");
        lnf.applyTokens();
        ed.clearTransientMeasuredBins();
        applyTransientPreset (studio, tsId, "mrTransientShaperBreakTightener");
        ed.setTransientViewMode (0);
        ed.sendLookAndFeelChange();
        {
            auto fx = dsp::createEffect (dsp::EffectType::transientShaper);
            fx->prepare (48000.0, 256);
            fx->setParam (0, 0.26f);
            fx->setParam (1, -0.32f);
            fx->setParam (2, -1.5f);
            fx->setParam (3, 0.80f);
            fx->reset();
            std::vector<float> l (256, 0.1f), r (256, 0.1f);
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < 375; ++b)
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            const auto t1 = std::chrono::steady_clock::now();

            juce::Image fb (juce::Image::ARGB, 960, 508, true);
            {
                juce::Graphics wg (fb);
                ed.paintEntireComponent (wg, false);
            }
            const auto t2 = std::chrono::steady_clock::now();
            for (int f = 0; f < 60; ++f)
            {
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t3 = std::chrono::steady_clock::now();

            const auto t4 = std::chrono::steady_clock::now();
            for (int f = 0; f < 60; ++f)
            {
                if (auto* e = studio.project().findEffect (tsId))
                    e->params["attack"] = -0.5f + static_cast<float> (f) / 60.0f;
                studio.changed();
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t5 = std::chrono::steady_clock::now();

            const double dspMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            const double idleMs = std::chrono::duration<double, std::milli> (t3 - t2).count();
            const double activeMs = std::chrono::duration<double, std::milli> (t5 - t4).count();
            std::ofstream cf (outDir / "cpu_after.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (3);
            cf << "dsp_closed_2s_audio_ms=" << dspMs << "\n";
            cf << "dsp_closed_cpu_pct=" << (dspMs / 2000.0 * 100.0) << "\n";
            cf << "ui_open_idle_60_paints_ms=" << idleMs << "\n";
            cf << "ui_open_idle_per_frame_ms=" << (idleMs / 60.0) << "\n";
            cf << "ui_open_active_60_paints_ms=" << activeMs << "\n";
            cf << "ui_open_active_per_frame_ms=" << (activeMs / 60.0) << "\n";
        }

        // Bit-exact before/after parity check against baseline directory if provided
        const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTRANSIENT_BASELINE_DIR", "");
        if (baseDirStr.isNotEmpty())
        {
            const std::filesystem::path baseDir (baseDirStr.toStdString());
            const auto beforeAudio = readAllBytes (baseDir / "audio_mrtransientshaper.f32");
            const auto afterAudio  = readAllBytes (outDir / "audio_mrtransientshaper.f32");
            REQUIRE (beforeAudio.size() == afterAudio.size());
            CHECK (beforeAudio == afterAudio);
            CHECK (readAllBytes (baseDir / "contract.txt") == readAllBytes (outDir / "contract.txt"));
            CHECK (readAllBytes (baseDir / "before-compressor-init.png") == readAllBytes (outDir / "after-compressor-init.png"));
        }
    }

    ed.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
}
