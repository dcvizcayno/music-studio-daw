#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrTremoloView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrTremolo.h>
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

    std::vector<float> renderTremoloCase (const std::array<float, 9>& params,
                                          double bpm = 120.0,
                                          double sr = 48000.0,
                                          bool silence = false,
                                          double startBeat = 0.0,
                                          bool setBeat = true)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrTremolo);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (int i = 0; i < 9; ++i)
            fx->setParam (i, params[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800; // 100 ms at 48 kHz
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        if (! silence)
        {
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                l[static_cast<size_t> (i)] = static_cast<float> (
                    0.22 * std::sin (2.0 * std::numbers::pi * 220.0 * t)
                  + 0.14 * std::sin (2.0 * std::numbers::pi * 554.37 * t)
                  + 0.10 * std::sin (2.0 * std::numbers::pi * 1320.0 * t));
                r[static_cast<size_t> (i)] = static_cast<float> (
                    0.20 * std::cos (2.0 * std::numbers::pi * 220.0 * t)
                  + 0.15 * std::sin (2.0 * std::numbers::pi * 659.25 * t)
                  + 0.09 * std::cos (2.0 * std::numbers::pi * 1760.0 * t));
            }
        }

        double beat = startBeat;
        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            if (setBeat)
                fx->setTransportBeat (beat, true);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, bpm);
            beat += (static_cast<double> (chunk) / sr) * (bpm / 60.0);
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

    std::vector<float> buildCanonicalMrTremoloAudioSuite()
    {
        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };

        // 1. Default (Init: Tremolo, Sync, 1/8 = 4 Hz @ 120 BPM, Depth 70%, Sine, Phase 0, Smooth 20%, Output 0 dB)
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 4.0f, 0.70f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));

        // 2. All 5 factory presets
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTremolo);
        REQUIRE (presets.size() == 5u);
        for (const auto& p : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrTremolo, p);
            REQUIRE (vals.size() == 9u);
            std::array<float, 9> arr {};
            for (size_t i = 0; i < 9u; ++i)
                arr[i] = vals[i];
            append (renderTremoloCase (arr, 120.0));
        }

        // 3. Custom 1/2 (1 Hz @ 120 BPM) and 1/8 (4 Hz @ 120 BPM)
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 7.0f, 0.70f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 4.0f, 0.70f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));

        // 4. Tremolo vs AutoPan & Free vs Sync
        append (renderTremoloCase ({ 0.0f, 0.0f, 2.0f, 4.0f, 0.85f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 1.0f, 0.0f, 2.0f, 4.0f, 0.85f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 0.0f, 0.0f, 0.1f, 4.0f, 0.80f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 1.0f, 0.0f, 20.0f, 4.0f, 0.80f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));

        // 5. All 4 waveforms
        for (int shape = 0; shape < 4; ++shape)
            append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 2.0f, 0.90f, static_cast<float> (shape), 0.0f, 0.15f, 0.0f }, 120.0));

        // 6. Phase 0 / 90 / 180 deg in both Tremolo and AutoPan
        for (const float mode : { 0.0f, 1.0f })
            for (const float ph : { 0.0f, 90.0f, 180.0f })
                append (renderTremoloCase ({ mode, 0.0f, 4.0f, 4.0f, 0.80f, 0.0f, ph, 0.10f, 0.0f }, 120.0));

        // 7. Smooth 0% and 100%, Depth 0% and 100%, Output -12 dB and +12 dB
        append (renderTremoloCase ({ 0.0f, 0.0f, 6.0f, 4.0f, 0.90f, 2.0f, 0.0f, 0.0f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 0.0f, 0.0f, 6.0f, 4.0f, 0.90f, 2.0f, 0.0f, 1.0f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 4.0f, 0.0f, 0.0f, 0.0f, 0.20f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 1.0f, 1.0f, 2.0f, 4.0f, 1.0f, 1.0f, 90.0f, 0.20f, 0.0f }, 120.0));
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 4.0f, 0.70f, 0.0f, 0.0f, 0.20f, -12.0f }, 120.0));
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 4.0f, 0.70f, 0.0f, 0.0f, 0.20f, 12.0f }, 120.0));

        // 8. Silence input + seek beat offset + alternate tempo
        append (renderTremoloCase ({ 0.0f, 1.0f, 2.0f, 4.0f, 0.80f, 2.0f, 90.0f, 0.20f, 6.0f }, 120.0, 48000.0, true));
        append (renderTremoloCase ({ 1.0f, 1.0f, 2.0f, 7.0f, 0.80f, 0.0f, 45.0f, 0.20f, 0.0f }, 95.0, 48000.0, false, 7.25, true));
        return allAudio;
    }

    float dbToLin (double db) noexcept
    {
        return static_cast<float> (std::pow (10.0, db / 20.0));
    }

    void applyPresetById (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTremolo);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        for (const auto& [k, v] : it->params)
            e->params[k] = v;
        e->bypassed = false;
        studio.changed();
    }

    void resetEffectToDefault (Studio& studio, model::Id fxId)
    {
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        for (const auto& sp : dsp::mrTremolo::specs())
            e->params[sp.id] = sp.defaultValue;
        e->bypassed = false;
        studio.changed();
    }
}

TEST_CASE ("Mr Tremolo v5.1 contract, DSP envelope parity, UI interactions, Looks, Help, audio parity and captures", "[ui][mrTremolo]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrTremoloView::loadDefaultScale();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Clean-room source invariants: zero juce::Colours::, zero hardcoded hex, pure ASCII, LF-only
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/MrTremoloView.h",
                                 "src/app/views/MrTremoloView.cpp",
                                 "resources/guides/mr-tremolo.json" })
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

    // 2. Nine-parameter contract in exact order, ranges, defaults, zero latency, no sidechain
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrTremolo);
    REQUIRE (specs.size() == 9u);
    CHECK (specs[0].id == std::string ("mode"));     CHECK (specs[0].defaultValue == Approx (0.0f));
    CHECK (specs[1].id == std::string ("sync"));     CHECK (specs[1].defaultValue == Approx (1.0f));
    CHECK (specs[2].id == std::string ("rate"));     CHECK (specs[2].min == Approx (0.1f)); CHECK (specs[2].max == Approx (20.0f)); CHECK (specs[2].defaultValue == Approx (2.0f)); CHECK (specs[2].logarithmic);
    CHECK (specs[3].id == std::string ("syncRate")); CHECK (specs[3].min == Approx (0.0f)); CHECK (specs[3].max == Approx (10.0f)); CHECK (specs[3].defaultValue == Approx (4.0f)); // 1/8 note!
    CHECK (specs[4].id == std::string ("depth"));    CHECK (specs[4].min == Approx (0.0f)); CHECK (specs[4].max == Approx (1.0f));  CHECK (specs[4].defaultValue == Approx (0.70f));
    CHECK (specs[5].id == std::string ("shape"));    CHECK (specs[5].min == Approx (0.0f)); CHECK (specs[5].max == Approx (3.0f));  CHECK (specs[5].defaultValue == Approx (0.0f));
    CHECK (specs[6].id == std::string ("phaseDeg")); CHECK (specs[6].min == Approx (0.0f)); CHECK (specs[6].max == Approx (180.0f)); CHECK (specs[6].defaultValue == Approx (0.0f));
    CHECK (specs[7].id == std::string ("smooth"));   CHECK (specs[7].min == Approx (0.0f)); CHECK (specs[7].max == Approx (1.0f));  CHECK (specs[7].defaultValue == Approx (0.20f));
    CHECK (specs[8].id == std::string ("outputDb")); CHECK (specs[8].min == Approx (-12.0f)); CHECK (specs[8].max == Approx (12.0f)); CHECK (specs[8].defaultValue == Approx (0.0f));

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::mrTremolo));
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrTremolo);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 512);
        CHECK (fx->latencySamples() == 0);
    }

    // All 11 Sync Rates at 120 BPM (Init = 1/8 -> 4 Hz; Custom = 1/2 -> 1 Hz)
    const std::array<double, 11> expectedHz120 { 16.0, 12.0, 8.0, 6.0, 4.0, 8.0 / 3.0, 2.0, 1.0, 0.5, 0.25, 0.125 };
    for (int i = 0; i < 11; ++i)
        CHECK (MrTremoloView::effectiveRateHz (true, 2.0f, i, 120.0) == Approx (expectedHz120[static_cast<size_t> (i)]).margin (1.0e-6));
    CHECK (MrTremoloView::effectiveRateHz (true, 2.0f, 4, 120.0) == Approx (4.0));
    CHECK (MrTremoloView::effectiveRateHz (true, 2.0f, 7, 120.0) == Approx (1.0));
    CHECK (MrTremoloView::effectiveRateHz (false, 3.5f, 7, 120.0) == Approx (3.5));

    // 3. Exact DSP math parity: Tremolo Phase (R-only), AutoPan equal-power law + shared Phase, and settled smoothing
    {
        // Tremolo: Phase offsets R only; L stays identical across 0/90/180 deg
        const auto t0   = MrTremoloView::evaluateTargetGain (0, 0, 0.25, 0.8f, 0.0f);
        const auto t90  = MrTremoloView::evaluateTargetGain (0, 0, 0.25, 0.8f, 90.0f);
        const auto t180 = MrTremoloView::evaluateTargetGain (0, 0, 0.25, 0.8f, 180.0f);
        CHECK (t0.left == Approx (1.0));
        CHECK (t90.left == Approx (1.0));
        CHECK (t180.left == Approx (1.0));
        CHECK (t0.right == Approx (1.0));
        CHECK (t90.right == Approx (0.6));
        CHECK (t180.right == Approx (0.2));

        // AutoPan: constant-power law 0.5*(gL^2 + gR^2) == 1.0 everywhere, unity at center, sqrt(2) (+3.01 dB) at full pan
        for (int k = 0; k < 32; ++k)
        {
            const double p = static_cast<double> (k) / 32.0;
            const auto ap = MrTremoloView::evaluateTargetGain (1, 0, p, 1.0f, 0.0f);
            CHECK (0.5 * (ap.left * ap.left + ap.right * ap.right) == Approx (1.0).margin (1.0e-9));
        }
        const auto apCenter = MrTremoloView::evaluateTargetGain (1, 0, 0.0, 1.0f, 0.0f);
        CHECK (apCenter.left == Approx (1.0).margin (1.0e-9));
        CHECK (apCenter.right == Approx (1.0).margin (1.0e-9));
        const auto apFull = MrTremoloView::evaluateTargetGain (1, 0, 0.25, 1.0f, 0.0f);
        CHECK (apFull.right == Approx (std::sqrt (2.0)).margin (1.0e-9));
        CHECK (apFull.left == Approx (0.0).margin (1.0e-9));
        // AutoPan Phase shifts shared panning oscillator by phaseDeg/360
        const auto apShifted = MrTremoloView::evaluateTargetGain (1, 0, 0.0, 1.0f, 90.0f);
        CHECK (apShifted.left == Approx (apFull.left).margin (1.0e-9));
        CHECK (apShifted.right == Approx (apFull.right).margin (1.0e-9));

        // Compare computeSettledCycle against live MrTremolo DSP output on DC 1.0 after settling
        for (const int testMode : { 0, 1 })
        {
            for (const int testShape : { 0, 1, 2, 3 })
            {
                auto fx = dsp::createEffect (dsp::EffectType::mrTremolo);
                fx->prepare (48000.0, 256);
                fx->setParam (dsp::mrTremolo::modeIndex, static_cast<float> (testMode));
                fx->setParam (dsp::mrTremolo::syncIndex, 0.0f);
                fx->setParam (dsp::mrTremolo::rateIndex, 2.0f);
                fx->setParam (dsp::mrTremolo::depthIndex, 0.85f);
                fx->setParam (dsp::mrTremolo::shapeIndex, static_cast<float> (testShape));
                fx->setParam (dsp::mrTremolo::phaseIndex, testMode == 0 ? 90.0f : 45.0f);
                fx->setParam (dsp::mrTremolo::smoothIndex, 0.25f);
                fx->setParam (dsp::mrTremolo::outputIndex, 0.0f);
                fx->reset();

                const int samplesPerCycle = 24000;
                const int total = samplesPerCycle * 3;
                std::vector<float> l (static_cast<size_t> (total), 1.0f);
                std::vector<float> r (static_cast<size_t> (total), 1.0f);
                fx->process (l.data(), r.data(), total, nullptr, nullptr, 120.0);

                const auto settled = MrTremoloView::computeSettledCycle (testMode, testShape, 0.85f,
                                                                         testMode == 0 ? 90.0f : 45.0f,
                                                                         0.25f, 2.0);
                double maxErr = 0.0;
                for (int k = 0; k < 64; ++k)
                {
                    const double p = static_cast<double> (k) / 64.0;
                    const int idx = samplesPerCycle * 2 + static_cast<int> (std::round (p * samplesPerCycle));
                    const auto est = settled.sampleAt (p);
                    maxErr = std::max (maxErr, std::abs (est.left  - static_cast<double> (l[static_cast<size_t> (idx)])));
                    maxErr = std::max (maxErr, std::abs (est.right - static_cast<double> (r[static_cast<size_t> (idx)])));
                }
                INFO ("mode=" << testMode << " shape=" << testShape << " maxErr=" << maxErr);
                CHECK (maxErr < 0.015);
            }
        }

        // Silence formats cleanly to -inf
        CHECK (MrTremoloView::formatPeakDb (0.0f) == juce::String::fromUTF8 ("\xE2\x88\x92\xE2\x88\x9E"));
        CHECK (MrTremoloView::formatPeakDb (1.0f) == "0.0");
    }

    // 4. Native MrTremoloView interactions, layout, local span, Free/Sync independence, A/B, Undo/Redo, Help
    Studio studio;
    auto& song = studio.project();
    song.bpm = 120.0;
    song.timeSigNumerator = 4;
    song.timeSigDenominator = 4;
    const auto fxId = song.addEffect (0, "mrTremolo");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrTremoloView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    // Init defaults: Sync ON, 1/8 = 4 Hz @ 120 BPM, Tremolo, Sine, merged L+R, Output meter omitted -> Shape expanded to 936px
    CHECK (view.isSyncOn());
    CHECK (view.currentMode() == 0);
    CHECK (view.currentShape() == 0);
    CHECK (view.channelsMerged());
    CHECK (view.displayedRateHz() == Approx (4.0));
    CHECK_FALSE (view.hasInsertPeakTelemetry());
    CHECK (view.shapeCardBounds().getWidth() == Approx (936).margin (2));
    CHECK (view.outputMeterBounds().isEmpty());

    // Dial center alignment (x=310, 451, 592, 733, 874) & left selectors left of dials
    CHECK (view.modeSelectorBounds().getRight() < view.activeRateKnobBounds().getX());
    CHECK (view.clockSelectorBounds().getRight() < view.activeRateKnobBounds().getX());
    CHECK (view.activeRateKnobBounds().getCentreX() == Approx (310).margin (2));
    CHECK (view.depthKnobBounds().getCentreX()      == Approx (451).margin (2));
    CHECK (view.phaseKnobBounds().getCentreX()      == Approx (592).margin (2));
    CHECK (view.smoothKnobBounds().getCentreX()     == Approx (733).margin (2));
    CHECK (view.outputKnobBounds().getCentreX()     == Approx (874).margin (2));

    // Controls - 9 drawer stays above z-index 0 controls
    CHECK (view.controlsDrawerParamCount() == 9);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // Local display span (1, 2, 4) NEVER mutates DSP parameters, preset label, or undo stack
    const auto paramsBeforeSpan = studio.project().findEffect (fxId)->params;
    const auto presetBeforeSpan = view.currentPresetLabel();
    const bool canUndoBeforeSpan = studio.canUndo();
    for (const int sp : { 1, 2, 4, 2, 1, 4 })
    {
        view.setDisplaySpan (sp);
        CHECK (view.displaySpan() == sp);
    }
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeSpan);
    CHECK (view.currentPresetLabel() == presetBeforeSpan);
    CHECK (studio.canUndo() == canUndoBeforeSpan);

    // Free <-> Sync independence: changing free rate does not change syncRate, and vice versa
    view.selectSync (false);
    CHECK_FALSE (view.isSyncOn());
    REQUIRE (view.commitValueText (dsp::mrTremolo::rateIndex, "5.25 Hz"));
    CHECK (paramOrDef ("rate", 2.0f) == Approx (5.25f));
    CHECK (paramOrDef ("syncRate", 4.0f) == Approx (4.0f));
    view.selectSync (true);
    CHECK (view.isSyncOn());
    view.selectSyncRateChoice (7); // 1/2 = 1 Hz @ 120 BPM
    CHECK (paramOrDef ("syncRate", 4.0f) == Approx (7.0f));
    CHECK (paramOrDef ("rate", 2.0f) == Approx (5.25f)); // Free rate untouched!
    CHECK (view.displayedRateHz() == Approx (1.0));
    view.selectSync (false);
    CHECK (view.displayedRateHz() == Approx (5.25));

    // Waveform buttons bind to shape + Undo/Redo
    for (int sh = 1; sh < 4; ++sh)
    {
        view.selectShape (sh);
        CHECK (view.currentShape() == sh);
        CHECK (paramOrDef ("shape", 0.0f) == Approx (static_cast<float> (sh)));
    }
    studio.undo();
    CHECK (view.currentShape() == 2);
    studio.redo();
    CHECK (view.currentShape() == 3);

    // Mode switch & Phase split/merge behavior
    resetEffectToDefault (studio, fxId);
    CHECK (view.channelsMerged());
    REQUIRE (view.commitValueText (dsp::mrTremolo::phaseIndex, "90"));
    CHECK_FALSE (view.channelsMerged()); // Tremolo + 90 deg splits L and R
    REQUIRE (view.commitValueText (dsp::mrTremolo::depthIndex, "0%"));
    CHECK (view.channelsMerged()); // Depth 0% merges back to L+R
    REQUIRE (view.commitValueText (dsp::mrTremolo::depthIndex, "80%"));
    REQUIRE (view.commitValueText (dsp::mrTremolo::phaseIndex, "0"));
    CHECK (view.channelsMerged());
    view.selectMode (1); // AutoPan always splits L and R when Depth > 0
    CHECK_FALSE (view.channelsMerged());

    // Direct typed value entry validation, clamping, and Sync division parsing
    REQUIRE (view.commitValueText (dsp::mrTremolo::outputIndex, "+1.5 dB"));
    CHECK (paramOrDef ("outputDb", 0.0f) == Approx (1.5f));
    REQUIRE (view.commitValueText (dsp::mrTremolo::outputIndex, juce::String::fromUTF8 ("\xE2\x88\x92") + "99 dB"));
    CHECK (paramOrDef ("outputDb", 0.0f) == Approx (-12.0f));
    CHECK_FALSE (view.commitValueText (dsp::mrTremolo::outputIndex, "not-a-number"));
    REQUIRE (view.commitValueText (dsp::mrTremolo::syncRateIndex, "1/16"));
    CHECK (paramOrDef ("syncRate", 4.0f) == Approx (2.0f));
    CHECK_FALSE (view.commitValueText (dsp::mrTremolo::syncRateIndex, "bogus"));

    // Inspection scrubbing NEVER mutates parameters or transport
    {
        const auto paramsBeforeInspect = studio.project().findEffect (fxId)->params;
        const double beatBeforeInspect = studio.player().playheadBeat();
        view.setInspectNormForTest (0.37);
        CHECK (view.isInspecting());
        view.setInspectNormForTest (std::nullopt);
        CHECK_FALSE (view.isInspecting());
        CHECK (studio.project().findEffect (fxId)->params == paramsBeforeInspect);
        CHECK (studio.player().playheadBeat() == Approx (beatBeforeInspect));
    }

    // A/B bank isolation, directional copy BOTH ways (A->B and B->A), and Restore preserving outer bypass
    resetEffectToDefault (studio, fxId);
    REQUIRE (view.commitValueText (dsp::mrTremolo::depthIndex, "45%"));
    view.selectBank (1);
    REQUIRE (view.commitValueText (dsp::mrTremolo::depthIndex, "90%"));
    view.selectBank (0);
    CHECK (paramOrDef ("depth", 0.7f) == Approx (0.45f));
    view.copyActiveBankToOther(); // A -> B
    view.selectBank (1);
    CHECK (paramOrDef ("depth", 0.7f) == Approx (0.45f));
    REQUIRE (view.commitValueText (dsp::mrTremolo::smoothIndex, "85%"));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (paramOrDef ("smooth", 0.2f) == Approx (0.85f));
    studio.project().findEffect (fxId)->bypassed = true;
    studio.changed();
    view.restoreActiveBankToPreset();
    CHECK (studio.project().findEffect (fxId)->bypassed == true); // outer bypass preserved!
    studio.project().findEffect (fxId)->bypassed = false;
    studio.changed();

    // Automation anti-feedback check
    {
        const auto beforeAuto = studio.project().findEffect (fxId)->params;
        view.syncAutomationNow();
        CHECK (studio.project().findEffect (fxId)->params == beforeAuto);
    }

    // Visibility timer teardown + partial repaint check
    view.setVisible (true);
    CHECK (view.isEditorTimerRunning());
    view.setVisible (false);
    CHECK_FALSE (view.isEditorTimerRunning());
    view.setVisible (true);
    CHECK (view.isEditorTimerRunning());

    // Partial repaint check via playhead override step
    {
        MrTremoloView::InsertTelemetry it;
        it.hasPeakLevels = true;
        it.peakL = dbToLin (-5.5);
        it.peakR = dbToLin (-5.5);
        it.playheadNormOverride = 0.20;
        view.setInsertTelemetry (it);
        CHECK (view.hasInsertPeakTelemetry());
        CHECK (view.shapeCardBounds().getWidth() == Approx (702).margin (2));
        CHECK (view.outputMeterBounds().getWidth() == Approx (226).margin (2));
        view.clearInsertTelemetry();
        CHECK_FALSE (view.hasInsertPeakTelemetry());
        CHECK (view.shapeCardBounds().getWidth() == Approx (936).margin (2));
    }

    // Multiple simultaneous MrTremoloView instances + repeated open/close lifecycle safety
    {
        const auto fxId2 = song.addEffect (0, "mrTremolo");
        REQUIRE (fxId2 != model::invalidId);
        studio.changed();
        for (int iter = 0; iter < 3; ++iter)
        {
            MrTremoloView v2 (studio, fxId2);
            v2.setLookAndFeel (&lnf);
            v2.setSize (960, 508);
            auto snap = v2.createComponentSnapshot (v2.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            v2.setLookAndFeel (nullptr);
        }
    }

    // Help guide presence & HelpContent rendering
    {
        const auto* guide = guides::find ("mr-tremolo");
        REQUIRE (guide != nullptr);
        CHECK (guide->steps.size() == 6u);
        auto helpComp = MrTremoloView::createHelpContent (680, 560);
        REQUIRE (helpComp != nullptr);
        helpComp->setLookAndFeel (&lnf);
        const auto helpSnap = helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false);
        REQUIRE (helpSnap.isValid());
        CHECK (countNonUniformPixels (helpSnap) > 10000);
        helpComp->setLookAndFeel (nullptr);
    }

    // All 14 factory Looks + external custom JSON ThemeDocument + scales 50/75/100/125/150/200%
    // NEVER mutate parameters, and body stays strictly above footer even at 50%!
    resetEffectToDefault (studio, fxId);
    const auto paramsBeforeLooks = studio.project().findEffect (fxId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }
    {
        auto customDoc = ui::factoryThemeDocuments()[0];
        customDoc.id = model::theme::generateUserThemeId();
        customDoc.name = "Emerald Signal Custom";
        customDoc.colours["accent"]     = 0xFF2ED573u;
        customDoc.colours["accentSoft"] = 0x332ED573u;
        customDoc.colours["band4"]      = 0xFF45AAF2u;
        applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    applyLook ("moss-signal");
    lnf.applyTokens();
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        CHECK (view.rhythmPlotBounds().getBottom() < view.helpButtonBounds().getY());
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeLooks);
    view.setSize (960, 508);

    // Default scale save/reset persistence
    MrTremoloView::saveDefaultScale (1.25f);
    CHECK (MrTremoloView::loadDefaultScale() == Approx (1.25f));
    MrTremoloView::resetDefaultScale();
    CHECK (MrTremoloView::loadDefaultScale() == Approx (1.0f));
    MrTremoloView::saveDefaultScale (savedScaleBefore);

    // 5. Host meter variation check (3/4, 6/8, unavailable meter fallback)
    {
        song.timeSigNumerator = 3;
        song.timeSigDenominator = 4;
        studio.changed();
        const auto snap34 = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap34.isValid());
        song.timeSigNumerator = 0;
        song.timeSigDenominator = 0;
        studio.changed();
        const auto snapNoMeter = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snapNoMeter.isValid());
        song.timeSigNumerator = 4;
        song.timeSigDenominator = 4;
        studio.changed();
    }

    // 6. QA captures of ALL 6 SVG acceptance states, extras, bit-exact audio parity & CPU metrics
    const auto qaDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTREMOLO_QA_DIR", "");
    if (qaDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (qaDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Bit-exact audio parity against BEFORE baseline
        const auto afterAudio = buildCanonicalMrTremoloAudioSuite();
        {
            std::ofstream af (outDir / "audio_after.f32", std::ios::binary);
            REQUIRE (af.good());
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }

        const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTREMOLO_BASELINE_DIR", "");
        if (baseDirStr.isNotEmpty())
        {
            const std::filesystem::path beforePath = std::filesystem::path (baseDirStr.toStdString()) / "audio_before.f32";
            REQUIRE (std::filesystem::exists (beforePath));
            std::ifstream bf (beforePath, std::ios::binary);
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));

            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDiff == 0.0f);
            CHECK (afterAudio == beforeAudio);
        }

        // UI Paint CPU timing (100 full paints at 960x508, Moss & Signal) + steady timer overhead
        resetEffectToDefault (studio, fxId);
        view.clearInsertTelemetry();
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setSize (960, 508);
        view.sendLookAndFeelChange();

        const auto p0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            auto im = view.createComponentSnapshot (view.getLocalBounds(), false);
            juce::ignoreUnused (im);
        }
        const auto p1 = std::chrono::steady_clock::now();
        const double paint100Ms = std::chrono::duration<double, std::milli> (p1 - p0).count();

        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
            view.stepTimerForTest();
        const auto t1 = std::chrono::steady_clock::now();
        const double timer100Ms = std::chrono::duration<double, std::milli> (t1 - t0).count();

        {
            std::ofstream mf (outDir / "after_metrics.txt", std::ios::binary);
            mf << std::fixed << std::setprecision (4);
            mf << "audio_samples=" << afterAudio.size() << "\n";
            mf << "paint_100_frames_ms=" << paint100Ms << "\n";
            mf << "paint_per_frame_ms=" << (paint100Ms / 100.0) << "\n";
            mf << "idle_timer_100_ticks_ms=" << timer100Ms << "\n";
            mf << "idle_timer_per_tick_ms=" << (timer100Ms / 100.0) << "\n";
        }

        // Extra: Runtime default expanded layout (Init 1/8, NO peak telemetry -> Shape expands 936px)
        resetEffectToDefault (studio, fxId);
        view.clearInsertTelemetry();
        view.setDisplaySpan (4);
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setSize (960, 508);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra_runtime_init_expanded.png");

        // === Capture ALL 6 SVG Acceptance States (960x508) ===
        // Frame 01: Custom * (half note 1/2, 120 BPM, 4 bars, Moss & Signal, L+R linked)
        resetEffectToDefault (studio, fxId);
        studio.project().findEffect (fxId)->params["syncRate"] = 7.0f; // 1/2
        studio.changed();
        {
            MrTremoloView f1 (studio, fxId);
            f1.setLookAndFeel (&lnf);
            f1.setSize (960, 508);
            f1.setDisplaySpan (4);
            f1.setInsertTelemetry ({ true, dbToLin (-5.5), dbToLin (-5.5), 0.17, 120.0 });
            f1.sendLookAndFeelChange();
            savePng (f1.createComponentSnapshot (f1.getLocalBounds(), false),
                     outDir / "native_frame_01.png");
            f1.setLookAndFeel (nullptr);
        }

        // Frame 02: Classic EP AutoPan, 2 bars, Moss & Signal
        applyPresetById (studio, fxId, "mrTremoloRhodesAutoPan");
        {
            MrTremoloView f2 (studio, fxId);
            f2.setLookAndFeel (&lnf);
            f2.setSize (960, 508);
            f2.setDisplaySpan (2);
            f2.setInsertTelemetry ({ true, dbToLin (-6.7), dbToLin (-2.0), 0.33, 120.0 });
            f2.sendLookAndFeelChange();
            savePng (f2.createComponentSnapshot (f2.getLocalBounds(), false),
                     outDir / "native_frame_02.png");
            f2.setLookAndFeel (nullptr);
        }

        // Frame 03: 1/16 Chop Gate, 1 bar, Moss & Signal
        applyPresetById (studio, fxId, "mrTremoloHelicopter");
        {
            MrTremoloView f3 (studio, fxId);
            f3.setLookAndFeel (&lnf);
            f3.setSize (960, 508);
            f3.setDisplaySpan (1);
            f3.setInsertTelemetry ({ true, dbToLin (-4.0), dbToLin (-3.8), 0.415, 120.0 });
            f3.sendLookAndFeelChange();
            savePng (f3.createComponentSnapshot (f3.getLocalBounds(), false),
                     outDir / "native_frame_03.png");
            f3.setLookAndFeel (nullptr);
        }

        // Frame 04: 1/4 Triangle Pan, Porcelain, 2 bars
        applyPresetById (studio, fxId, "mrTremoloWidePingPan");
        applyLook ("porcelain");
        lnf.applyTokens();
        {
            MrTremoloView f4 (studio, fxId);
            f4.setLookAndFeel (&lnf);
            f4.setSize (960, 508);
            f4.setDisplaySpan (2);
            f4.setInsertTelemetry ({ true, dbToLin (-1.6), dbToLin (-1.3), 0.18, 120.0 });
            f4.sendLookAndFeelChange();
            savePng (f4.createComponentSnapshot (f4.getLocalBounds(), false),
                     outDir / "native_frame_04.png");
            f4.setLookAndFeel (nullptr);
        }

        // Frame 05: 1/4 Saw Duck Pump, Studio Night, 2 bars
        applyPresetById (studio, fxId, "mrTremoloSidechainPump");
        applyLook ("studio-night");
        lnf.applyTokens();
        {
            MrTremoloView f5 (studio, fxId);
            f5.setLookAndFeel (&lnf);
            f5.setSize (960, 508);
            f5.setDisplaySpan (2);
            f5.setInsertTelemetry ({ true, dbToLin (-5.3), dbToLin (-5.4), 0.57, 120.0 });
            f5.sendLookAndFeelChange();
            savePng (f5.createComponentSnapshot (f5.getLocalBounds(), false),
                     outDir / "native_frame_05.png");
            f5.setLookAndFeel (nullptr);
        }

        // Frame 06: Vintage Amp Trem edited to Free, 2 Hz, 180 deg, bypassed, Moss & Signal, 2 cycles, silence (-inf)
        applyPresetById (studio, fxId, "mrTremoloVintageAmp");
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrTremoloView f6 (studio, fxId);
            f6.setLookAndFeel (&lnf);
            f6.setSize (960, 508);
            // Edit after view creation so PluginChrome keeps "Vintage Amp Trem *"
            if (auto* e = studio.project().findEffect (fxId))
            {
                e->params["sync"] = 0.0f;
                e->params["rate"] = 2.0f;
                e->params["phaseDeg"] = 180.0f;
                e->bypassed = true;
            }
            studio.changed();
            f6.setDisplaySpan (2);
            f6.setInsertTelemetry ({ true, 0.0f, 0.0f, std::nullopt, 120.0 });
            f6.sendLookAndFeelChange();
            savePng (f6.createComponentSnapshot (f6.getLocalBounds(), false),
                     outDir / "native_frame_06.png");
            f6.setLookAndFeel (nullptr);
        }

        // Extra captures: 50% scale, 150% scale, Controls-9 drawer, Help dialog, Inspection scrub
        applyPresetById (studio, fxId, "mrTremoloRhodesAutoPan");
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setDisplaySpan (2);
        view.setInsertTelemetry ({ true, dbToLin (-6.7), dbToLin (-2.0), 0.33, 120.0 });

        view.setSize (480, 254);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_scale_50pct.png");

        view.setSize (1440, 762);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_scale_150pct.png");

        view.setSize (960, 508);
        view.setInspectNormForTest (0.28);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_inspect_scrub.png");
        view.setInspectNormForTest (std::nullopt);

        view.setControlsDrawerOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "extra_controls_drawer.png");
        view.setControlsDrawerOpen (false);

        if (auto helpComp = MrTremoloView::createHelpContent (680, 560))
        {
            helpComp->setLookAndFeel (&lnf);
            savePng (helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false),
                     outDir / "extra_help_dialog.png");
            helpComp->setLookAndFeel (nullptr);
        }
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
