#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrFlangerView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrFlanger.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace mf = ms::dsp::mrFlanger;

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
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    std::vector<float> renderFlangerCase (const std::array<float, 8>& p,
                                          double sr = 48000.0,
                                          double bpm = 120.0,
                                          bool silence = false,
                                          int total = 4800)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrFlanger);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        if (! silence)
        {
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                l[static_cast<size_t> (i)] = static_cast<float> (
                    0.22 * std::sin (2.0 * std::numbers::pi * 220.0 * t)
                  + 0.16 * std::sin (2.0 * std::numbers::pi * 550.0 * t)
                  + 0.10 * std::sin (2.0 * std::numbers::pi * 1760.0 * t));
                r[static_cast<size_t> (i)] = static_cast<float> (
                    0.20 * std::cos (2.0 * std::numbers::pi * 261.63 * t)
                  + 0.14 * std::sin (2.0 * std::numbers::pi * 660.0 * t)
                  + 0.10 * std::cos (2.0 * std::numbers::pi * 2093.0 * t));
            }
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, bpm);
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

    std::vector<float> buildCanonicalFlangerAudioSuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        const std::array<float, 8> def { 0.35f, 0.0f, 6.0f, 0.65f, 2.4f, 0.45f, 90.0f, 0.50f };
        append (renderFlangerCase (def, 48000.0, 120.0, false));

        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrFlanger);
        REQUIRE (presets.size() == 5u);
        for (const auto& pr : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrFlanger, pr);
            REQUIRE (vals.size() == 8u);
            std::array<float, 8> arr {};
            for (size_t i = 0; i < 8u; ++i) arr[i] = vals[i];
            append (renderFlangerCase (arr, 48000.0, 120.0, false));
        }

        for (int d = 0; d < 10; ++d)
        {
            auto p = def;
            p[1] = 1.0f;
            p[2] = static_cast<float> (d);
            append (renderFlangerCase (p, 48000.0, 120.0, false, 2048));
        }

        {
            auto p = def;
            p[1] = 1.0f;
            p[2] = 8.0f;
            append (renderFlangerCase (p, 48000.0, 90.0, false, 2048));
            append (renderFlangerCase (p, 48000.0, 140.0, false, 2048));
        }

        for (const float fb : { 0.95f, -0.95f, 0.0f })
        {
            auto p = def;
            p[5] = fb;
            append (renderFlangerCase (p, 48000.0, 120.0, false, 2048));
        }

        for (const float ph : { 0.0f, 90.0f, 180.0f })
        {
            auto p = def;
            p[6] = ph;
            append (renderFlangerCase (p, 48000.0, 120.0, false, 2048));
        }

        {
            auto p = def;
            p[3] = 0.0f;
            append (renderFlangerCase (p, 48000.0, 120.0, false, 2048));
        }

        for (const float mx : { 0.0f, 0.50f, 0.9998f, 1.0f })
        {
            auto p = def;
            p[7] = mx;
            append (renderFlangerCase (p, 48000.0, 120.0, false, 2048));
        }

        append (renderFlangerCase (def, 48000.0, 120.0, true, 2048));
        append (renderFlangerCase (def, 44100.0, 120.0, false, 2048));
        return all;
    }

    void resetToDefault (Studio& studio, model::Id fxId)
    {
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrFlanger))
            e->params[sp.id] = sp.defaultValue;
        e->bypassed = false;
        studio.changed();
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrFlanger);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrFlanger);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrFlanger, *it);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }

    float dbToLin (float db) noexcept
    {
        return std::pow (10.0f, db / 20.0f);
    }
}

TEST_CASE ("Mr Flanger v5.1 contract, DSP parity, stereo LFO geometry, UI interactions, Looks, Help and captures", "[ui][mrFlanger]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrFlangerView::loadDefaultScale();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Clean-room source invariants: zero juce::Colours::, zero hardcoded hex, LF-only, pure ASCII <= 127
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/MrFlangerView.h",
                                 "src/app/views/MrFlangerView.cpp",
                                 "resources/guides/mr-flanger.json" })
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Auditing file: " << rel);
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            CHECK (text.find ('\r') == std::string::npos);
            int nonAscii = 0;
            for (const unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
        }
    }

    // 2. Parameter contract (exact 8 IDs, order, ranges, defaults, zero latency, 5 factory presets)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrFlanger);
        REQUIRE (specs.size() == 8u);
        const std::array<std::string, 8> expectedIds {
            "rate", "sync", "syncRate", "depth", "delayMs", "feedback", "phaseDeg", "mix"
        };
        const std::array<float, 8> expectedDefs { 0.35f, 0.0f, 6.0f, 0.65f, 2.4f, 0.45f, 90.0f, 0.50f };
        for (size_t i = 0; i < 8u; ++i)
        {
            CHECK (specs[i].id == expectedIds[i]);
            CHECK (specs[i].defaultValue == Approx (expectedDefs[i]).margin (1.0e-5f));
        }
        CHECK (specs[0].min == Approx (0.02f));
        CHECK (specs[0].max == Approx (8.0f));
        CHECK (specs[0].logarithmic);
        CHECK (specs[1].toggle);
        CHECK (specs[2].min == Approx (0.0f));
        CHECK (specs[2].max == Approx (9.0f));
        CHECK (specs[4].min == Approx (0.3f));
        CHECK (specs[4].max == Approx (12.0f));
        CHECK (specs[4].logarithmic);
        CHECK (specs[5].min == Approx (-0.95f));
        CHECK (specs[5].max == Approx (0.95f));
        CHECK (specs[6].min == Approx (0.0f));
        CHECK (specs[6].max == Approx (180.0f));
        CHECK (specs[7].min == Approx (0.0f));
        CHECK (specs[7].max == Approx (1.0f));

        auto fx = dsp::createEffect (dsp::EffectType::mrFlanger);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        CHECK (fx->latencySamples() == 0);

        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrFlanger);
        REQUIRE (presets.size() == 5u);
        // Verify free presets omit syncRate and synced preset omits rate
        for (const auto& pr : presets)
        {
            auto hasKey = [&pr] (const char* key)
            {
                return std::any_of (pr.params.begin(), pr.params.end(),
                                    [key] (const auto& kv) { return kv.first == key; });
            };
            bool isSynced = false;
            for (const auto& [k, v] : pr.params)
                if (k == "sync")
                    isSynced = (v >= 0.5f);
            if (isSynced)
                CHECK_FALSE (hasKey ("rate"));
            else
                CHECK_FALSE (hasKey ("syncRate"));
        }
    }

    // 3. All 10 sync divisions, 4-bar @ 120 BPM = 0.125 Hz, tempo changes & invalid BPM fallback
    {
        const std::array<double, 10> expectedBeats {
            0.25, 1.0 / 3.0, 0.5, 0.75, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0
        };
        const std::array<const char*, 10> expectedNames {
            "1/16", "1/8T", "1/8", "1/8.", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"
        };
        for (int i = 0; i < 10; ++i)
        {
            CHECK (mf::syncChoiceBeats (i) == Approx (expectedBeats[static_cast<size_t> (i)]).margin (1.0e-9));
            CHECK (MrFlangerView::formatParamValue (mf::syncRateIndex, static_cast<double> (i)) == expectedNames[static_cast<size_t> (i)]);
            const double expectedPeriod = (60.0 / 120.0) * expectedBeats[static_cast<size_t> (i)];
            const double expectedHz = std::clamp (1.0 / expectedPeriod, 0.01, 20.0);
            CHECK (MrFlangerView::computeEffectiveRateHz (true, 0.35f, i, 120.0) == Approx (expectedHz).margin (1.0e-9));
        }

        // 4-bar preset at 120 BPM = 8.0 s cycle = 0.125 Hz (UI + live DSP telemetry)
        CHECK (MrFlangerView::computeEffectiveRateHz (true, 0.35f, 8, 120.0) == Approx (0.125).margin (1.0e-9));
        CHECK (MrFlangerView::computeCycleSeconds (true, 0.35f, 8, 120.0) == Approx (8.0).margin (1.0e-9));
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrFlanger);
            fx->prepare (48000.0, 256);
            fx->setParam (mf::syncIndex, 1.0f);
            fx->setParam (mf::syncRateIndex, 8.0f);
            std::vector<float> l (256, 0.0f), r (256, 0.0f);
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            CHECK (mf::readTelemetry (*fx).rateHz == Approx (0.125f).margin (1.0e-4f));

            // Tempo change to 60 BPM -> 4 bars = 16 s = 0.0625 Hz
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 60.0);
            CHECK (mf::readTelemetry (*fx).rateHz == Approx (0.0625f).margin (1.0e-4f));

            // Tempo change to 240 BPM -> 4 bars = 4 s = 0.25 Hz
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 240.0);
            CHECK (mf::readTelemetry (*fx).rateHz == Approx (0.25f).margin (1.0e-4f));
        }

        // BPM clamping and non-finite fallback to 120
        CHECK (MrFlangerView::clampHostBpm (0.0) == Approx (120.0));
        CHECK (MrFlangerView::clampHostBpm (-80.0) == Approx (120.0));
        CHECK (MrFlangerView::clampHostBpm (std::numeric_limits<double>::quiet_NaN()) == Approx (120.0));
        CHECK (MrFlangerView::clampHostBpm (10.0) == Approx (20.0));
        CHECK (MrFlangerView::clampHostBpm (500.0) == Approx (300.0));
    }

    // 4. Sweep & X/Y geometry math (Default excursion, Depth 0% flat, Phase 0/90/180 deg)
    {
        // Default: base 2.4, depth 0.65 -> span 2.25 -> excursion 1.4625 -> [0.9375, 3.8625] ms
        CHECK (MrFlangerView::computeMaxSpanMs (2.4) == Approx (2.25).margin (1.0e-9));
        CHECK (MrFlangerView::computeChannelDelayMs (2.4, 0.65, 90.0, 0, 0.25) == Approx (3.8625).margin (1.0e-6));
        CHECK (MrFlangerView::computeChannelDelayMs (2.4, 0.65, 90.0, 0, 0.75) == Approx (0.9375).margin (1.0e-6));
        CHECK (MrFlangerView::computeCycleSeconds (false, 0.35f, 6, 120.0) == Approx (1.0 / 0.35).margin (1.0e-6));

        // Depth 0% -> completely flat sweeps (no artificial 8% amplitude!) & X/Y collapses to center point
        for (const double u : { 0.0, 0.125, 0.25, 0.5, 0.75 })
        {
            CHECK (MrFlangerView::computeChannelDelayMs (2.4, 0.0, 90.0, 0, u) == Approx (2.4).margin (1.0e-9));
            CHECK (MrFlangerView::computeChannelDelayMs (2.4, 0.0, 90.0, 1, u) == Approx (2.4).margin (1.0e-9));
            const auto pt = MrFlangerView::computeXyNormalized (0.0, 90.0, u);
            CHECK (pt.x == Approx (0.0).margin (1.0e-12));
            CHECK (pt.y == Approx (0.0).margin (1.0e-12));
        }

        // X/Y: 0 deg rising diagonal (y == x), 90 deg circle (x^2 + y^2 == d^2), 180 deg descending diagonal (y == -x)
        for (int k = 0; k < 16; ++k)
        {
            const double u = static_cast<double> (k) / 16.0;
            const auto p0 = MrFlangerView::computeXyNormalized (0.65, 0.0, u);
            CHECK (p0.y == Approx (p0.x).margin (1.0e-9));

            const auto p90 = MrFlangerView::computeXyNormalized (0.65, 90.0, u);
            CHECK (p90.x * p90.x + p90.y * p90.y == Approx (0.65 * 0.65).margin (1.0e-9));

            const auto p180 = MrFlangerView::computeXyNormalized (0.65, 180.0, u);
            CHECK (p180.y == Approx (-p180.x).margin (1.0e-9));
        }
    }

    // 5. Executed Mix law audit (preserving untouched DSP, verifying 50% = 75/25 & 100% = delayed-only jump)
    {
        auto measureMixStep = [] (float mixVal) -> float
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrFlanger);
            fx->prepare (48000.0, 256);
            fx->setParam (mf::depthIndex, 0.0f);
            fx->setParam (mf::delayIndex, 10.0f); // 480 samples delay so impulse is cleanly separated
            fx->setParam (mf::feedbackIndex, 0.0f);
            fx->setParam (mf::mixIndex, mixVal);
            fx->reset();
            // Settle 5 ms mix glide with 1024 zeros first
            std::vector<float> zL (1024, 0.0f), zR (1024, 0.0f);
            fx->process (zL.data(), zR.data(), 1024, nullptr, nullptr, 120.0);
            // Send single impulse at sample 0; direct dry amplitude appears immediately at sample 0
            std::vector<float> l (64, 0.0f), r (64, 0.0f);
            l[0] = 1.0f;
            r[0] = 1.0f;
            fx->process (l.data(), r.data(), 64, nullptr, nullptr, 120.0);
            return l[0]; // immediate dry gain contribution before 480-sample delay arrives
        };

        CHECK (measureMixStep (0.0f) == Approx (1.0f).margin (1.0e-6f));       // Exact dry
        CHECK (measureMixStep (0.50f) == Approx (0.75f).margin (1.0e-3f));      // Executed: 1 - 0.5*m = 0.75 (not 0.50)
        CHECK (measureMixStep (0.9998f) == Approx (0.5001f).margin (1.0e-3f));  // Just below endpoint: ~50% dry
        CHECK (measureMixStep (1.0f) == Approx (0.0f).margin (1.0e-5f));        // At >= 0.9999: jumps to 0% dry (100% delayed)
    }

    // 6. Native MrFlangerView UI interactions, geometry, Free/Sync independence, Feedback signs, A/B, Controls, Help, Timer
    Studio studio;
    auto& song = studio.project();
    song.bpm = 120.0;
    const auto fxId = song.addEffect (0, "mrFlanger");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrFlangerView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);
    view.sendLookAndFeelChange();

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    // Layout geometry matches 960x508 artboard centers
    CHECK (view.rateKnobBounds().getCentreX() == Approx (116).margin (2));
    CHECK (view.rateKnobBounds().getCentreY() == Approx (207).margin (2));
    CHECK (view.depthKnobBounds().getCentreX() == Approx (68).margin (2));
    CHECK (view.depthKnobBounds().getCentreY() == Approx (366).margin (2));
    CHECK (view.delayKnobBounds().getCentreX() == Approx (164).margin (2));
    CHECK (view.delayKnobBounds().getCentreY() == Approx (366).margin (2));
    CHECK (view.feedbackKnobBounds().getCentreX() == Approx (844).margin (2));
    CHECK (view.feedbackKnobBounds().getCentreY() == Approx (207).margin (2));
    CHECK (view.phaseKnobBounds().getCentreX() == Approx (796).margin (2));
    CHECK (view.phaseKnobBounds().getCentreY() == Approx (366).margin (2));
    CHECK (view.mixKnobBounds().getCentreX() == Approx (892).margin (2));
    CHECK (view.mixKnobBounds().getCentreY() == Approx (366).margin (2));
    CHECK (view.plotBounds().getX() > view.delayKnobBounds().getRight());
    CHECK (view.plotBounds().getRight() < view.phaseKnobBounds().getX());

    // Default runtime has NO synthetic insert meters (expanded plot)
    CHECK_FALSE (view.hasInsertMetersVisible());

    // Controls - 8 drawer + z-order (drawer/chrome added after body controls)
    CHECK (view.controlsDrawerParamCount() == 8);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // Hidden timer stops cleanly when hidden
    view.setVisible (false);
    CHECK_FALSE (view.isTimerRunningForTest());
    view.setVisible (true);
    CHECK (view.isTimerRunningForTest());

    // Free vs Sync independence
    REQUIRE (view.commitValueText (mf::rateIndex, "1.75"));
    CHECK (paramOrDef ("rate", 0.35f) == Approx (1.75f).margin (1.0e-3f));
    view.setSyncMode (true);
    CHECK (view.isSyncMode());
    CHECK (paramOrDef ("sync", 0.0f) == Approx (1.0f));
    CHECK (paramOrDef ("rate", 0.35f) == Approx (1.75f).margin (1.0e-3f)); // Free rate preserved!
    REQUIRE (view.commitValueText (mf::syncRateIndex, "4 bars"));
    CHECK (paramOrDef ("syncRate", 6.0f) == Approx (8.0f));
    // Updating inactive Free rate while in Sync leaves Sync active and syncRate intact
    REQUIRE (view.commitValueText (mf::rateIndex, "2.50"));
    CHECK (view.isSyncMode());
    CHECK (paramOrDef ("syncRate", 6.0f) == Approx (8.0f));
    CHECK (paramOrDef ("rate", 0.35f) == Approx (2.50f).margin (1.0e-3f));
    view.setSyncMode (false);
    CHECK_FALSE (view.isSyncMode());
    CHECK (paramOrDef ("rate", 0.35f) == Approx (2.50f).margin (1.0e-3f));
    CHECK (paramOrDef ("syncRate", 6.0f) == Approx (8.0f)); // Sync division preserved!

    // Bipolar Feedback sign buttons preserve magnitude & undo cleanly; zero stays unselected/unchanged
    resetToDefault (studio, fxId);
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (0.45f).margin (1.0e-4f));
    view.applyFeedbackSign (false);
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (-0.45f).margin (1.0e-4f));
    CHECK (studio.undo());
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (0.45f).margin (1.0e-4f));
    REQUIRE (view.commitValueText (mf::feedbackIndex, "-70%"));
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (-0.70f).margin (1.0e-4f));
    view.applyFeedbackSign (true);
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (0.70f).margin (1.0e-4f));
    // At zero, neither sign button invents an amount
    REQUIRE (view.commitValueText (mf::feedbackIndex, "0"));
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (0.0f).margin (1.0e-5f));
    view.applyFeedbackSign (false);
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (0.0f).margin (1.0e-5f));
    view.applyFeedbackSign (true);
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (0.0f).margin (1.0e-5f));

    // Inline numeric entry on Depth, Delay, Phase, Mix + Unicode minus tolerance
    REQUIRE (view.commitValueText (mf::depthIndex, "80%"));
    CHECK (paramOrDef ("depth", 0.65f) == Approx (0.80f).margin (1.0e-4f));
    REQUIRE (view.commitValueText (mf::delayIndex, "4.2 ms"));
    CHECK (paramOrDef ("delayMs", 2.4f) == Approx (4.2f).margin (1.0e-4f));
    REQUIRE (view.commitValueText (mf::phaseIndex, "180"));
    CHECK (paramOrDef ("phaseDeg", 90.0f) == Approx (180.0f).margin (1.0e-4f));
    REQUIRE (view.commitValueText (mf::mixIndex, "35%"));
    CHECK (paramOrDef ("mix", 0.50f) == Approx (0.35f).margin (1.0e-4f));
    REQUIRE (view.commitValueText (mf::feedbackIndex, juce::String::fromUTF8 ("\xE2\x88\x92") + "95%"));
    CHECK (paramOrDef ("feedback", 0.45f) == Approx (-0.95f).margin (1.0e-4f));

    // Local X/Y toggle & scrub inspection do not alter any DSP parameter
    const float phaseBeforeScrub = paramOrDef ("phaseDeg", 90.0f);
    view.setXyMode (true);
    CHECK (view.isXyMode());
    view.setInspectPhaseForTest (0.375f);
    CHECK (view.displayedPhase01() == Approx (0.375f).margin (1.0e-5f));
    CHECK (paramOrDef ("phaseDeg", 90.0f) == Approx (phaseBeforeScrub));
    view.setInspectPhaseForTest (std::nullopt);
    view.setXyMode (false);

    // A/B compare & copy both ways (A->B and B->A)
    resetToDefault (studio, fxId);
    view.selectBank (0);
    REQUIRE (view.commitValueText (mf::delayIndex, "3.0"));
    view.selectBank (1);
    REQUIRE (view.commitValueText (mf::delayIndex, "7.5"));
    view.selectBank (0);
    CHECK (paramOrDef ("delayMs", 2.4f) == Approx (3.0f).margin (1.0e-3f));
    view.copyActiveBankToOther(); // A -> B
    view.selectBank (1);
    CHECK (paramOrDef ("delayMs", 2.4f) == Approx (3.0f).margin (1.0e-3f));
    REQUIRE (view.commitValueText (mf::delayIndex, "9.0"));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (paramOrDef ("delayMs", 2.4f) == Approx (9.0f).margin (1.0e-3f));

    // Old project recall (JSON round-trip with omitted optional params)
    {
        resetToDefault (studio, fxId);
        applyPresetToEffect (studio, fxId, "mrFlangerHollowMetallic");
        studio.project().findEffect (fxId)->params.erase ("syncRate"); // Simulate older project omitting syncRate
        const auto json = projectToJson (studio.project());
        model::Project loaded;
        REQUIRE (projectFromJson (json, loaded).ok());
        REQUIRE_FALSE (loaded.mixer.empty());
        const model::Effect* lf = nullptr;
        for (const auto& ef : loaded.mixer[0].effects)
            if (ef.type == "mrFlanger")
                lf = &ef;
        REQUIRE (lf != nullptr);
        CHECK (lf->params.at ("feedback") == Approx (-0.70f).margin (1.0e-4f));
        CHECK (lf->params.at ("phaseDeg") == Approx (120.0f).margin (1.0e-4f));
        CHECK (lf->params.count ("syncRate") == 0u);
    }

    // Help guide presence & HelpContent renders cleanly
    {
        REQUIRE (guides::find ("mr-flanger") != nullptr);
        auto helpComp = MrFlangerView::createHelpContent (600, 480);
        REQUIRE (helpComp != nullptr);
        auto helpImg = helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false);
        CHECK (countNonUniformPixels (helpImg) > 5000);
    }

    // Scale matrix: 50%, 75%, 100%, 125%, 150%, 200% + zero footer overlap at 50%
    resetToDefault (studio, fxId);
    for (const float sc : { 0.50f, 0.75f, 1.00f, 1.25f, 1.50f, 2.00f })
    {
        const int w = juce::roundToInt (960.0f * sc);
        const int h = juce::roundToInt (508.0f * sc);
        view.setSize (w, h);
        CHECK (view.plotBounds().getBottom() < view.helpButtonBounds().getY());
        auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > (w * h) / 10);
    }
    view.setSize (960, 508);

    // All 14 built-in Looks + custom external JSON ThemeDocument
    {
        const auto& allLooks = factoryLooks();
        REQUIRE (allLooks.size() >= 14u);
        for (const auto& lk : allLooks)
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            INFO ("Look: " << lk.id.toStdString());
            CHECK (countNonUniformPixels (snap) > 20000);
        }

        auto customDoc = factoryThemeDocuments()[0];
        customDoc.id = model::theme::generateUserThemeId();
        customDoc.name = "Cobalt Flanger Custom";
        customDoc.colours["accent"]     = 0xFF38D9A9u;
        customDoc.colours["accentSoft"] = 0x3338D9A9u;
        customDoc.colours["band4"]      = 0xFF54C7FFu;
        customDoc.colours["warning"]    = 0xFFFFB84Du;
        applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        auto customSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (customSnap) > 20000);
    }

    // Adjacent modulation plugins smoke test (zero regressions)
    for (const auto adjType : { dsp::EffectType::mrDoubler, dsp::EffectType::mrTremolo,
                                dsp::EffectType::chorus, dsp::EffectType::phaser })
    {
        auto fx = dsp::createEffect (adjType);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        std::vector<float> l (256, 0.2f), r (256, -0.2f);
        fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        for (int i = 0; i < 256; ++i)
        {
            CHECK (std::isfinite (l[static_cast<size_t> (i)]));
            CHECK (std::isfinite (r[static_cast<size_t> (i)]));
        }
    }

    // 7. Bit-exact audio parity & QA artifact capture (when MS_MRFLANGER_QA_DIR is set)
    const auto qaDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRFLANGER_QA_DIR", "");
    if (qaDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (qaDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        const auto afterAudio = buildCanonicalFlangerAudioSuite();
        {
            std::ofstream af (outDir / "audio_after.f32", std::ios::binary);
            REQUIRE (af.good());
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }

        const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRFLANGER_BASELINE_DIR", "");
        if (baseDirStr.isNotEmpty())
        {
            const std::filesystem::path beforePath = std::filesystem::path (baseDirStr.toStdString()) / "audio_before.f32";
            REQUIRE (std::filesystem::exists (beforePath));
            std::ifstream bf (beforePath, std::ios::binary);
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDiff == 0.0f);
            CHECK (afterAudio == beforeAudio);
        }

        // UI CPU measurement (100 full paints at 960x508, apples-to-apples with BEFORE + 60 active edits)
        resetToDefault (studio, fxId);
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.clearInsertTelemetry();
        view.clearTelemetryForTest();
        view.setInspectPhaseForTest (std::nullopt);
        view.setXyMode (false);
        view.setSize (960, 508);
        view.sendLookAndFeelChange();

        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            auto im = view.createComponentSnapshot (view.getLocalBounds(), false);
            juce::ignoreUnused (im);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double paint100Ms = std::chrono::duration<double, std::milli> (t1 - t0).count();

        const auto a0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 60; ++i)
        {
            view.setInspectPhaseForTest (static_cast<float> (i) / 60.0f);
            auto im = view.createComponentSnapshot (view.getLocalBounds(), false);
            juce::ignoreUnused (im);
        }
        const auto a1 = std::chrono::steady_clock::now();
        const double active60Ms = std::chrono::duration<double, std::milli> (a1 - a0).count();
        view.setInspectPhaseForTest (std::nullopt);

        {
            std::ofstream cf (outDir / "cpu_after.txt", std::ios::binary);
            cf << "paint_100_frames_960x508_ms=" << paint100Ms << "\n";
            cf << "paint_per_frame_ms=" << (paint100Ms / 100.0) << "\n";
            cf << "active_60_frames_ms=" << active60Ms << "\n";
            cf << "active_per_frame_ms=" << (active60Ms / 60.0) << "\n";
            cf << "audio_float_count=" << afterAudio.size() << "\n";
        }

        // === Capture ALL 6 SVG Reference States (with exact SVG telemetry injection for side-by-side verification) ===
        const auto makeMeters = [] (float inDb, float outDb) -> MrFlangerView::InsertTelemetry
        {
            MrFlangerView::InsertTelemetry t;
            t.hasPeaks = true;
            t.inPeakL = t.inPeakR = inDb <= -119.0f ? 0.0f : dbToLin (inDb);
            t.outPeakL = t.outPeakR = outDb <= -119.0f ? 0.0f : dbToLin (outDb);
            return t;
        };

        // Frame 01 & Frame 02: Default, Moss & Signal (Sweep & X/Y)
        resetToDefault (studio, fxId);
        studio.project().bpm = 120.0;
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrFlangerView f1 (studio, fxId);
            f1.setLookAndFeel (&lnf);
            f1.setSize (960, 508);
            f1.setXyMode (false);
            f1.setInspectPhaseForTest (0.125f);
            f1.setInsertTelemetry (makeMeters (-4.2f, -6.0f));
            f1.sendLookAndFeelChange();
            CHECK (f1.currentPresetLabel() == "Default");
            savePng (f1.createComponentSnapshot (f1.getLocalBounds(), false), outDir / "01_default_sweep.png");

            // Frame 02: Default, Moss & Signal, X/Y (circular locus at phase ~0.378 -> L 3.41 ms, R 1.35 ms)
            f1.setXyMode (true);
            f1.setInspectPhaseForTest (0.378f);
            CHECK (f1.currentPresetLabel() == "Default");
            savePng (f1.createComponentSnapshot (f1.getLocalBounds(), false), outDir / "02_default_xy.png");
            f1.setLookAndFeel (nullptr);
        }

        // Frame 03: Hollow Metallic, Moss & Signal, Negative -70%, 120 deg
        applyPresetToEffect (studio, fxId, "mrFlangerHollowMetallic");
        view.setXyMode (false);
        view.setInspectPhaseForTest (0.25f);
        view.setInsertTelemetry (makeMeters (-4.2f, -4.9f));
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "03_hollow_metallic.png");

        // Frame 04: Wide Stereo Tape, Porcelain (light theme, 180 deg opposed sweeps)
        applyPresetToEffect (studio, fxId, "mrFlangerWideTape");
        applyLook ("porcelain");
        lnf.applyTokens();
        view.setXyMode (false);
        view.setInspectPhaseForTest (0.18f);
        view.setInsertTelemetry (makeMeters (-4.2f, -4.8f));
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "04_wide_stereo_tape_porcelain.png");

        // Frame 05: Synced 4-Bar Build, Studio Night (4 bars at 120 BPM = 8 s, 0.125 Hz)
        applyPresetToEffect (studio, fxId, "mrFlangerSynced4Bar");
        studio.project().bpm = 120.0;
        applyLook ("studio-night");
        lnf.applyTokens();
        view.setXyMode (false);
        view.setInspectPhaseForTest (0.568f);
        view.setInsertTelemetry (makeMeters (-4.2f, -5.1f));
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "05_synced_4bar_studio_night.png");

        // Frame 06: Classic Jet Sweep, Moss & Signal, Bypassed, silence (empty peak meters)
        applyPresetToEffect (studio, fxId, "mrFlangerClassicJet");
        studio.project().findEffect (fxId)->bypassed = true;
        studio.changed();
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setXyMode (false);
        view.setInspectPhaseForTest (0.0f);
        view.setInsertTelemetry (makeMeters (-120.0f, -120.0f));
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "06_classic_jet_bypass.png");
        studio.project().findEffect (fxId)->bypassed = false;
        studio.changed();

        // Extra captures: Runtime default (no meters -> expanded plot), Depth 0% flat, 50% scale, 200% scale, Controls drawer, Keyboard focus, Custom JSON Look
        resetToDefault (studio, fxId);
        view.clearInsertTelemetry();
        view.setInspectPhaseForTest (0.125f);
        view.setXyMode (false);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_runtime_expanded_no_meters.png");

        REQUIRE (view.commitValueText (mf::depthIndex, "0%"));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_depth_zero_flat.png");
        resetToDefault (studio, fxId);

        view.setSize (480, 254);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_scale_50pct.png");

        view.setSize (1920, 1016);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_scale_200pct.png");
        view.setSize (960, 508);

        view.focusRateKnobForTest();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_keyboard_focus.png");
        view.clearFocusOverrideForTest();

        view.setControlsDrawerOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_controls_drawer.png");
        view.setControlsDrawerOpen (false);

        auto customDoc = factoryThemeDocuments()[0];
        customDoc.id = model::theme::generateUserThemeId();
        customDoc.name = "Cobalt Flanger Custom";
        customDoc.colours["accent"]     = 0xFF38D9A9u;
        customDoc.colours["accentSoft"] = 0x3338D9A9u;
        customDoc.colours["band4"]      = 0xFF54C7FFu;
        customDoc.colours["warning"]    = 0xFFFFB84Du;
        applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_custom_json_look.png");
    }

    MrFlangerView::saveDefaultScale (savedScaleBefore);
    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
