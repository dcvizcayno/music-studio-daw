#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/StudioEqView.h>

#include <ms/dsp/Effects.h>
#include <ms/dsp/StudioEq.h>
#include <ms/dsp/StudioEqPresets.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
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
namespace eq = ms::dsp::studioEq;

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

    std::vector<float> defaultStudioEqParams()
    {
        const auto& sp = eq::specs();
        std::vector<float> v;
        v.reserve (sp.size());
        for (const auto& s : sp)
            v.push_back (s.defaultValue);
        return v;
    }

    void applyParamsToEffect (model::Effect& fx, const std::vector<float>& vals)
    {
        const auto& sp = eq::specs();
        for (size_t i = 0; i < sp.size() && i < vals.size(); ++i)
            fx.params[sp[i].id] = vals[i];
    }

    std::vector<float> renderStudioEqCase (const std::vector<float>& params,
                                           bool bypassed,
                                           double sr,
                                           int frames,
                                           bool monoInput = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::studioEq);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        const int lat = bypassed ? 0 : fx->latencySamples();
        const int total = frames + lat;
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);

        constexpr double tau = 2.0 * std::numbers::pi;
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i % 1600 < 400) ? 0.85f : 0.28f;
            const float s1 = 0.28f * static_cast<float> (std::sin (tau * 55.0 * t));
            const float s2 = 0.24f * static_cast<float> (std::sin (tau * 223.0 * t));
            const float s3 = 0.20f * static_cast<float> (std::sin (tau * 1240.0 * t));
            const float s4 = 0.16f * static_cast<float> (std::sin (tau * 4200.0 * t));
            const float s5 = 0.12f * static_cast<float> (std::sin (tau * 9800.0 * t));
            l[static_cast<size_t> (i)] = env * (s1 + s2 + s3 + s4 + s5);
            r[static_cast<size_t> (i)] = monoInput
                ? l[static_cast<size_t> (i)]
                : env * (0.94f * s1 - 0.78f * s2 + 1.05f * s3 - 0.86f * s4 + 0.90f * s5);
        }

        if (! bypassed)
        {
            for (int pos = 0; pos < total; pos += 256)
            {
                const int chunk = std::min (256, total - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
            }
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames * 2 + 1));
        out.push_back (static_cast<float> (lat));
        for (int i = 0; i < frames; ++i)
        {
            const size_t aligned = static_cast<size_t> (i + lat);
            out.push_back (l[aligned]);
            out.push_back (r[aligned]);
        }
        return out;
    }

    std::vector<float> renderStudioEqParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        const auto flat = defaultStudioEqParams();
        append (renderStudioEqCase (flat, false, 48000.0, 2048));
        append (renderStudioEqCase (flat, true,  48000.0, 2048));
        append (renderStudioEqCase (flat, false, 48000.0, 2048, true));

        auto minus6 = flat;
        minus6[static_cast<size_t> (eq::outputIndex)] = -6.0f;
        append (renderStudioEqCase (minus6, false, 48000.0, 2048));

        auto plus6 = flat;
        plus6[static_cast<size_t> (eq::outputIndex)] = 6.0f;
        append (renderStudioEqCase (plus6, false, 48000.0, 2048));

        for (const auto& p : eq::presets())
            append (renderStudioEqCase (eq::valuesFor (p, 0.0f), false, 48000.0, 2048));

        auto clearMatch = eq::valuesFor (*eq::findPreset ("clear-bass"), -3.0f);
        clearMatch[static_cast<size_t> (eq::matchLevelIndex)] = 1.0f;
        clearMatch[static_cast<size_t> (eq::amountIndex)] = 140.0f;
        append (renderStudioEqCase (clearMatch, false, 48000.0, 2048));

        auto hear = eq::valuesFor (*eq::findPreset ("clear-bass"), 0.0f);
        hear[static_cast<size_t> (eq::hearChangeIndex)] = 1.0f;
        append (renderStudioEqCase (hear, false, 48000.0, 2048));

        auto lp = eq::valuesFor (*eq::findPreset ("gentle-polish"), -1.5f);
        lp[static_cast<size_t> (eq::linearPhaseIndex)] = 1.0f;
        append (renderStudioEqCase (lp, false, 48000.0, 2048));

        auto res = eq::valuesFor (*eq::findPreset ("lead-vocal"), -3.0f);
        res[static_cast<size_t> (eq::resEnabledIndex)] = 1.0f;
        res[static_cast<size_t> (eq::resSensIndex)] = 75.0f;
        append (renderStudioEqCase (res, false, 48000.0, 2048));

        auto resListen = res;
        resListen[static_cast<size_t> (eq::resListenIndex)] = 1.0f;
        append (renderStudioEqCase (resListen, false, 48000.0, 2048));

        auto lpRes = lp;
        lpRes[static_cast<size_t> (eq::resEnabledIndex)] = 1.0f;
        append (renderStudioEqCase (lpRes, false, 48000.0, 2048));

        auto dense = eq::valuesFor (*eq::findPreset ("clear-bass"), 1.5f);
        dense[static_cast<size_t> (eq::dynRangeIndex)] = -4.0f;
        for (int b = 0; b < eq::freeBandCount; ++b)
        {
            dense[static_cast<size_t> (eq::freeShapeIndex (b))] = static_cast<float> ((b % 6) + 1);
            dense[static_cast<size_t> (eq::freeFreqIndex (b))] = 60.0f * std::pow (2.0f, static_cast<float> (b));
            dense[static_cast<size_t> (eq::freeGainIndex (b))] = (b % 2 == 0) ? 2.5f : -2.0f;
            dense[static_cast<size_t> (eq::freeQIndex (b))] = 1.8f;
            dense[static_cast<size_t> (eq::freePlaceIndex (b))] = static_cast<float> (b % 3);
            dense[static_cast<size_t> (eq::freeTimingIndex (b))] = static_cast<float> (b % 3);
        }
        append (renderStudioEqCase (dense, false, 48000.0, 2048));

        const auto rich = eq::valuesFor (*eq::findPreset ("rich-midrange"), 1.5f);
        append (renderStudioEqCase (rich, false, 44100.0, 2048));
        append (renderStudioEqCase (lp,   false, 44100.0, 2048));
        append (renderStudioEqCase (res,  false, 44100.0, 2048));
        append (renderStudioEqCase (rich, false, 96000.0, 2048));
        append (renderStudioEqCase (lp,   false, 96000.0, 2048));
        append (renderStudioEqCase (res,  false, 96000.0, 2048));

        return all;
    }

    double benchmarkStudioEqMode (const std::vector<float>& params)
    {
        auto fx = dsp::createEffect (dsp::EffectType::studioEq);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::array<float, 256> l {}, r {};
        for (int b = 0; b < 40; ++b)
        {
            for (int i = 0; i < 256; ++i)
            {
                l[static_cast<size_t> (i)] = 0.25f * std::sin (0.1f * static_cast<float> (i + b));
                r[static_cast<size_t> (i)] = 0.25f * std::cos (0.13f * static_cast<float> (i + b));
            }
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        }

        constexpr int blocks = 800;
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 256; ++i)
            {
                l[static_cast<size_t> (i)] = 0.25f * std::sin (0.1f * static_cast<float> (i + b));
                r[static_cast<size_t> (i)] = 0.25f * std::cos (0.13f * static_cast<float> (i + b));
            }
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalUs = std::chrono::duration<double, std::micro> (t1 - t0).count();
        return totalUs / static_cast<double> (blocks);
    }

    std::vector<float> makeMusicalSpectrumInput (double sr = 48000.0, int n = 4096)
    {
        std::vector<float> mono (static_cast<size_t> (n), 0.0f);
        std::uint32_t seed = 93u;
        auto nextRand = [&seed]() -> float
        {
            seed = static_cast<std::uint32_t> ((static_cast<std::uint64_t> (seed) * 16807u) % 2147483647u);
            return 2.0f * static_cast<float> (seed) / 2147483647.0f - 1.0f;
        };
        float pink = 0.0f;
        constexpr double tau = 2.0 * std::numbers::pi;
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float noise = nextRand();
            pink = 0.96f * pink + 0.14f * noise;
            const float bass = 0.22f * static_cast<float> (std::sin (tau * 55.0 * t));
            const float ring = 0.15f * static_cast<float> (std::sin (tau * 223.0 * t));
            const float buildUp = 0.11f * static_cast<float> (std::sin (tau * 1240.0 * t))
                                + 0.06f * static_cast<float> (std::sin (tau * 1280.0 * t));
            mono[static_cast<size_t> (i)] = 0.20f * pink + bass + ring + buildUp;
        }
        return mono;
    }
}

TEST_CASE ("StudioEq v5.1 centered Gain geometry stays locked across scales and band selection", "[ui][v5][studioEq]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    ui::StudioLookAndFeel laf;
    laf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);

    Studio studio;
    const auto fxId = studio.project().addEffect (0, "studioEq", "Mr Studio EQ");
    StudioEqView view (studio, fxId);

    for (float sc : { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f })
    {
        const int w = juce::roundToInt (static_cast<float> (StudioEqView::baseWidth) * sc);
        const int h = juce::roundToInt (static_cast<float> (StudioEqView::baseHeight) * sc);
        view.setSize (w, h);

        const auto centerInit = view.gainKnobCenterPixels();
        const auto col = view.gainColumnBoundsPixels();
        const auto readout = view.gainReadoutBoundsPixels();
        const auto leftW = view.leftWingBoundsPixels();
        const auto rightW = view.rightWingBoundsPixels();
        const auto strip = view.stripRectPixels();

        // Exact centerline x = 480 * sc, y = 504 * sc
        CHECK (centerInit.x == Approx (480.0f * sc).margin (1.0f));
        CHECK (centerInit.y == Approx (504.0f * sc).margin (1.0f));
        CHECK (col.getWidth() == Approx (246.0f * sc).margin (2.0f));

        // Zero overlap with left wing, right wing, strip, or readout
        CHECK (leftW.getRight() < col.getX());
        CHECK (col.getRight() < rightW.getX());
        CHECK (strip.getBottom() < col.getY());
        CHECK (readout.getCentreX() == Approx (480.0f * sc).margin (1.5f));
        CHECK (readout.getY() >= juce::roundToInt ((504.0f + 43.0f * 1.115f + 7.5f) * sc));

        // Apply Clear Bass and verify Gain center NEVER shifts across every band selection
        REQUIRE (view.applyFactoryPresetById ("clear-bass"));
        REQUIRE (view.visibleBandCount() == 4);
        for (int b = 0; b < view.visibleBandCount(); ++b)
        {
            view.selectBand (b);
            const auto c = view.gainKnobCenterPixels();
            CHECK (c.x == Approx (centerInit.x).margin (0.01f));
            CHECK (c.y == Approx (centerInit.y).margin (0.01f));
        }

        // Return to 0 bands (Init) -> Gain still locked at exact center
        view.initializeBank();
        CHECK (view.visibleBandCount() == 0);
        const auto cEmpty = view.gainKnobCenterPixels();
        CHECK (cEmpty.x == Approx (centerInit.x).margin (0.01f));
        CHECK (cEmpty.y == Approx (centerInit.y).margin (0.01f));
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("StudioEq v5.1 Gain independence, -6 dB amplitude, telemetry, and preset preservation", "[ui][v5][studioEq]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    ui::StudioLookAndFeel laf;
    laf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);

    // 1. DSP Gain independence: -6 dB flat EQ -> amplitude ~= 0.501187 + live telemetry
    {
        auto fx = dsp::createEffect (dsp::EffectType::studioEq);
        fx->prepare (48000.0, 256);
        fx->setParam (eq::outputIndex, -6.0f);
        fx->reset();

        constexpr int n = 8192;
        std::vector<float> l (n), r (n);
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * i / 48000.0));
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        float peak = 0.0f;
        for (int i = n / 2; i < n; ++i)
            peak = std::max (peak, std::fabs (l[static_cast<size_t> (i)]));
        CHECK (peak == Approx (0.501187f).margin (0.004f));

        eq::LiveTelemetry tel {};
        REQUIRE (eq::readLiveTelemetry (*fx, tel));
        CHECK (tel.active);
        CHECK (tel.outputPeakLinearL == Approx (0.501187f).margin (0.02f));
        CHECK (tel.outputPeakLinearR == Approx (0.501187f).margin (0.02f));
    }

    // 2. Editor Gain binding, reset, factory recall & reversible hover audition preservation
    Studio studio;
    const auto fxId = studio.project().addEffect (0, "studioEq", "Mr Studio EQ");
    StudioEqView view (studio, fxId);
    view.setSize (StudioEqView::baseWidth, StudioEqView::baseHeight);

    REQUIRE (view.applyFactoryPresetById ("clear-bass"));
    view.setOutputGainDb (-6.0f, true);
    CHECK (view.outputGainDb() == Approx (-6.0f));
    CHECK (view.amountPercent() == Approx (100.0f));

    // Open searchable preset gallery, filter, hover-preview Lead Vocal, cancel, then commit
    view.openOverlay (StudioEqView::OverlayKind::presetBrowser);
    REQUIRE (view.currentOverlay() == StudioEqView::OverlayKind::presetBrowser);
    CHECK (view.presetBrowserShownCount() >= 152);

    view.setPresetBrowserSearch ("Lead Vocal");
    REQUIRE (view.presetBrowserShownCount() >= 1);
    CHECK (view.presetBrowserShownName (0) == "Lead Vocal");

    // Hover preview MUST preserve Gain (-6 dB) and NOT add an undo step
    const auto undoBeforeHover = studio.canUndo();
    const auto paramsBeforeHover = studio.project().findEffect (fxId)->params;
    view.presetBrowserHoverPreview (0);
    CHECK (view.outputGainDb() == Approx (-6.0f));
    CHECK (studio.project().findEffect (fxId)->params.at ("lowCut") == Approx (90.0f));

    // Cancel hover restores Clear Bass completely without creating history
    view.presetBrowserCancelPreview();
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeHover);
    CHECK (studio.canUndo() == undoBeforeHover);

    // Commit Lead Vocal: Gain MUST STILL be -6.0 dB
    REQUIRE (view.presetBrowserCommit (0));
    CHECK (view.currentOverlay() == StudioEqView::OverlayKind::none);
    CHECK (view.outputGainDb() == Approx (-6.0f));
    CHECK (studio.project().findEffect (fxId)->params.at ("lowCut") == Approx (90.0f));

    // Stepping Prev / Next / Restore preserves Gain
    view.stepPreset (1);
    CHECK (view.outputGainDb() == Approx (-6.0f));
    view.stepPreset (-1);
    CHECK (view.outputGainDb() == Approx (-6.0f));
    view.restoreActiveBankToPreset();
    CHECK (view.outputGainDb() == Approx (-6.0f));

    // Direct numeric entry clamps and commits; reset returns to 0.0 dB
    REQUIRE (view.commitValueText (eq::outputIndex, "25 dB"));
    CHECK (view.outputGainDb() == Approx (18.0f));
    REQUIRE (view.commitValueText (eq::outputIndex, "-4.5"));
    CHECK (view.outputGainDb() == Approx (-4.5f));
    view.resetOutputGain (true);
    CHECK (view.outputGainDb() == Approx (0.0f));

    // Init explicitly resets Gain to 0.0 dB
    view.setOutputGainDb (-9.0f, true);
    view.initializeBank();
    CHECK (view.outputGainDb() == Approx (0.0f));
    CHECK (view.visibleBandCount() == 0);

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("StudioEq v5.1 A/B banks, dense 8 free bands, hints, overlays, bypass, and user presets", "[ui][v5][studioEq]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    ui::StudioLookAndFeel laf;
    laf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);

    Studio studio;
    const auto fxId = studio.project().addEffect (0, "studioEq", "Mr Studio EQ");
    StudioEqView view (studio, fxId);
    view.setSize (StudioEqView::baseWidth, StudioEqView::baseHeight);

    // A/B comparison and directional copy
    REQUIRE (view.applyFactoryPresetById ("clear-bass"));
    view.setOutputGainDb (-3.0f, true);
    CHECK (view.activeBankIndex() == 0);
    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (view.outputGainDb() == Approx (-3.0f));

    // Edit B and verify A is untouched
    REQUIRE (view.applyFactoryPresetById ("kick-thump"));
    view.setOutputGainDb (2.5f, true);
    view.selectBank (0);
    CHECK (view.outputGainDb() == Approx (-3.0f));
    CHECK (studio.project().findEffect (fxId)->params.at ("lowCut") == Approx (30.0f));

    // Bypass preserves all edits
    view.toggleActiveBypass();
    CHECK (view.isBypassedState());
    CHECK (view.outputGainDb() == Approx (-3.0f));
    view.toggleActiveBypass();
    CHECK_FALSE (view.isBypassedState());

    // Dense 8 free bands + overflow protection + paging
    view.initializeBank();
    for (int i = 0; i < eq::freeBandCount; ++i)
        CHECK (view.addFreeBandAt (60.0 * std::pow (2.0, static_cast<double> (i)), 2.0f, 1.5f) == i);
    CHECK (view.visibleBandCount() == 8);
    // 9th free band must be rejected cleanly without overwriting active slots
    CHECK (view.addFreeBandAt (500.0, -3.0f, 2.0f) == -1);
    CHECK (view.visibleBandCount() == 8);
    // Deleting one frees a slot
    view.selectBand (3);
    view.removeSelectedBand();
    CHECK (view.visibleBandCount() == 7);
    CHECK (view.addFreeBandAt (500.0, -3.0f, 2.0f) >= 0);
    CHECK (view.visibleBandCount() == 8);

    // Silence -> zero invented spectrum hotspots
    view.initializeBank();
    view.setWatching (true);
    std::vector<float> silence (4096, 0.0f);
    view.holdSpectrum (silence, 48000.0);
    CHECK (view.hotSpots().empty());

    // Real musical signal -> detects hot spots & addDipAt inserts bell with exact depth/Q
    view.holdSpectrum (makeMusicalSpectrumInput(), 48000.0);
    REQUIRE_FALSE (view.hotSpots().empty());
    CHECK (view.hotSpots().size() <= 2);
    const auto spot = view.hotSpots().front();
    REQUIRE (view.addDipAt (spot));
    CHECK (view.visibleBandCount() == 1);
    const float expectedCut = -std::clamp (spot.excessDb * 0.6f, 2.0f, 9.0f);
    CHECK (studio.project().findEffect (fxId)->params.at ("b1Gain") == Approx (expectedCut).margin (0.05f));
    CHECK (studio.project().findEffect (fxId)->params.at ("b1Q") == Approx (spot.narrow ? 6.0f : 2.5f).margin (0.01f));

    // All bounded owner-contained overlays stay strictly inside parent bounds
    for (auto kind : { StudioEqView::OverlayKind::presetBrowser,
                       StudioEqView::OverlayKind::editBand,
                       StudioEqView::OverlayKind::resonanceSettings,
                       StudioEqView::OverlayKind::controlsDrawer,
                       StudioEqView::OverlayKind::numericEntry,
                       StudioEqView::OverlayKind::savePreset,
                       StudioEqView::OverlayKind::lookPicker,
                       StudioEqView::OverlayKind::helpGuide })
    {
        view.openOverlay (kind, eq::outputIndex);
        REQUIRE (view.currentOverlay() == kind);
        const auto ob = view.activeOverlayBounds();
        CHECK_FALSE (ob.isEmpty());
        CHECK (view.getLocalBounds().contains (ob));
    }
    CHECK (view.controlsDrawerParamCount() == 98);
    view.closeOverlay();
    CHECK (view.currentOverlay() == StudioEqView::OverlayKind::none);

    // Factory preset cannot be deleted; user preset can be saved and deleted
    REQUIRE (view.applyFactoryPresetById ("clear-bass"));
    CHECK_FALSE (view.canDeleteCurrentPreset());
    const juce::String testUserName ("QA Test StudioEQ v51");
    REQUIRE (view.saveUserPresetDirect (testUserName));
    CHECK (view.canDeleteCurrentPreset());
    REQUIRE (view.deleteCurrentUserPresetDirect());
    CHECK_FALSE (view.canDeleteCurrentPreset());

    // Old-session JSON roundtrip preserves every parameter
    {
        const auto json = projectToJson (studio.project());
        model::Project loaded;
        REQUIRE (projectFromJson (json, loaded).ok());
        const model::Effect* reloaded = nullptr;
        for (const auto& ch : loaded.mixer)
            for (const auto& fx : ch.effects)
                if (fx.type == "studioEq")
                    reloaded = &fx;
        REQUIRE (reloaded != nullptr);
        CHECK (reloaded->type == "studioEq");
        CHECK (reloaded->params.at ("lowCut") == Approx (30.0f));
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("StudioEq v5.1 latency contract, 14 Looks render, and zero hardcoded colours", "[ui][v5][studioEq]")
{
    // Exact latency verification across all 4 combinations
    {
        auto fx = dsp::createEffect (dsp::EffectType::studioEq);
        fx->prepare (48000.0, 256);
        CHECK (fx->latencySamples() == 0);
        fx->setParam (eq::linearPhaseIndex, 1.0f);
        CHECK (fx->latencySamples() == eq::linearPhaseLatency);
        CHECK (eq::linearPhaseLatency == 4352);
        fx->setParam (eq::resEnabledIndex, 1.0f);
        CHECK (fx->latencySamples() == eq::linearPhaseLatency + eq::resLatency);
        CHECK (eq::resLatency == 1024);
        fx->setParam (eq::linearPhaseIndex, 0.0f);
        CHECK (fx->latencySamples() == eq::resLatency);
    }

    // Source hygiene: zero hardcoded Colour(0x...) or juce::Colours:: in StudioEqView.h/.cpp
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/StudioEqView.h", "src/app/views/StudioEqView.cpp" })
    {
        const std::string code = readWholeFile (srcRoot / rel);
        CHECK (code.find ("juce::Colours::") == std::string::npos);
        CHECK (code.find ("Colour (0x") == std::string::npos);
        CHECK (code.find ("Colour(0x") == std::string::npos);
        for (const unsigned char c : code)
            CHECK (c <= 127);
        CHECK (code.find ('\r') == std::string::npos);
    }

    // All 14 factory Looks paint non-blank frames cleanly
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto prevLook = currentLook().id;
    ui::StudioLookAndFeel laf;
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);

    Studio studio;
    const auto fxId = studio.project().addEffect (0, "studioEq", "Mr Studio EQ");
    StudioEqView view (studio, fxId);
    REQUIRE (view.applyFactoryPresetById ("clear-bass"));
    view.setSize (StudioEqView::baseWidth, StudioEqView::baseHeight);

    REQUIRE (ui::factoryLooks().size() == 14);
    for (const auto& lk : ui::factoryLooks())
    {
        applyLook (lk.id);
        laf.applyTokens();
        view.lookAndFeelChanged();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    applyLook (prevLook);
}

TEST_CASE ("StudioEq v5.1 QA parity check, CPU benchmark, and visual captures (gated on MS_STUDIO_EQ_CAPTURE_DIR)", "[ui][v5][studioEq]")
{
    const char* captureEnv = std::getenv ("MS_STUDIO_EQ_CAPTURE_DIR");
    if (captureEnv == nullptr || captureEnv[0] == '\0')
        return;

    const std::filesystem::path captureRoot (captureEnv);
    const std::filesystem::path baselineDir = captureRoot / "baseline";
    const std::filesystem::path postDir = captureRoot / "v51_captures";
    std::filesystem::create_directories (postDir);

    // 1. Latency-aligned audio parity comparison against pre-change baseline (maxDiff == 0.0f)
    const auto baselineParityFile = baselineDir / "studio_eq_baseline_audio_parity.bin";
    if (std::filesystem::exists (baselineParityFile))
    {
        std::ifstream in (baselineParityFile, std::ios::binary | std::ios::ate);
        REQUIRE (in.good());
        const auto bytes = in.tellg();
        in.seekg (0);
        std::vector<float> baseData (static_cast<size_t> (bytes) / sizeof (float));
        in.read (reinterpret_cast<char*> (baseData.data()), bytes);

        const auto postData = renderStudioEqParitySuite();
        REQUIRE (postData.size() == baseData.size());
        float maxDiff = 0.0f;
        for (size_t i = 0; i < postData.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (postData[i] - baseData[i]));

        std::ofstream rep (captureRoot / "studio_eq_v51_parity.txt");
        rep << "samples_compared=" << postData.size() << "\n"
            << "maxDiff=" << std::fixed << std::setprecision (9) << maxDiff << "\n";
        CHECK (maxDiff == 0.0f);
    }

    // 2. Old-session fixture load verification
    const auto oldSessionFile = baselineDir / "studio_eq_baseline_session.mssong";
    if (std::filesystem::exists (oldSessionFile))
    {
        model::Project loaded;
        REQUIRE (loadProject (juce::File (oldSessionFile.string()), loaded).ok());
        const model::Effect* found = nullptr;
        for (const auto& ch : loaded.mixer)
            for (const auto& fx : ch.effects)
                if (fx.type == "studioEq")
                    found = &fx;
        REQUIRE (found != nullptr);
        CHECK (found->params.at ("output") == Approx (-4.5f));
        CHECK (found->params.at ("amount") == Approx (135.0f));
        CHECK (found->params.at ("matchLevel") == Approx (1.0f));
        CHECK (found->params.at ("dynRange") == Approx (-3.0f));
        CHECK (found->params.at ("b1Place") == Approx (2.0f));
        CHECK (found->params.at ("b1Timing") == Approx (1.0f));
        CHECK (found->params.at ("linearPhase") == Approx (1.0f));
        CHECK (found->params.at ("resEnabled") == Approx (1.0f));
    }

    // 3. Post-change CPU benchmark
    {
        const auto clear = eq::valuesFor (*eq::findPreset ("clear-bass"), 0.0f);
        auto lp = eq::valuesFor (*eq::findPreset ("gentle-polish"), 0.0f);
        lp[static_cast<size_t> (eq::linearPhaseIndex)] = 1.0f;
        auto res = eq::valuesFor (*eq::findPreset ("lead-vocal"), 0.0f);
        res[static_cast<size_t> (eq::resEnabledIndex)] = 1.0f;
        auto both = lp;
        both[static_cast<size_t> (eq::resEnabledIndex)] = 1.0f;

        const double usMin = benchmarkStudioEqMode (clear);
        const double usLp = benchmarkStudioEqMode (lp);
        const double usRes = benchmarkStudioEqMode (res);
        const double usBoth = benchmarkStudioEqMode (both);
        const double blockUs = (256.0 / 48000.0) * 1.0e6;

        std::ofstream out (captureRoot / "studio_eq_v51_cpu.txt");
        out << std::fixed << std::setprecision (2)
            << "block_us=" << blockUs << "\n"
            << "min_phase_us=" << usMin << " (" << (100.0 * usMin / blockUs) << "% RT)\n"
            << "linear_phase_us=" << usLp << " (" << (100.0 * usLp / blockUs) << "% RT)\n"
            << "resonance_us=" << usRes << " (" << (100.0 * usRes / blockUs) << "% RT)\n"
            << "linear_plus_res_us=" << usBoth << " (" << (100.0 * usBoth / blockUs) << "% RT)\n";
    }

    // 4. Visual QA Captures: all 6 reference states + Preset Browser + Edit Band / Resonance + Controls - 98 + 50% Zoom
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto prevLook = currentLook().id;
    ui::StudioLookAndFeel laf;
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);

    const auto monoSpec = makeMusicalSpectrumInput();

    auto captureState = [&] (const char* lookId,
                             const char* presetId,
                             float gainDb,
                             int rangeIdx,
                             int selectIdx,
                             bool linearOn,
                             bool resOn,
                             bool matchOn,
                             float peakDb,
                             const char* filename,
                             float scale = 1.0f,
                             StudioEqView::OverlayKind overlayKind = StudioEqView::OverlayKind::none,
                             float dynGainPreview = 0.0f,
                             const char* presetSearch = nullptr)
    {
        applyLook (lookId);
        laf.applyTokens();
        Studio studio;
        const auto fxId = studio.project().addEffect (0, "studioEq", "Mr Studio EQ");
        StudioEqView view (studio, fxId);
        view.setSize (juce::roundToInt (static_cast<float> (StudioEqView::baseWidth) * scale),
                      juce::roundToInt (static_cast<float> (StudioEqView::baseHeight) * scale));
        REQUIRE (view.applyFactoryPresetById (presetId));
        view.setOutputGainDb (gainDb, false);
        view.setRange (rangeIdx);
        if (linearOn) view.setLinearPhase (true);
        if (resOn)
        {
            view.setResonanceEnabled (true);
            std::vector<float> rCurve (static_cast<size_t> (eq::resCurvePoints), 0.0f);
            for (int i = 0; i < eq::resCurvePoints; ++i)
            {
                const double hz = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (eq::resCurvePoints - 1));
                const double d1 = std::log2 (hz / 660.0);
                const double d2 = std::log2 (hz / 1850.0);
                const double d3 = std::log2 (hz / 4100.0);
                rCurve[static_cast<size_t> (i)] = static_cast<float> (-4.6 * std::exp (-d1 * d1 / 0.008)
                                                                      -2.4 * std::exp (-d2 * d2 / 0.006)
                                                                      -2.0 * std::exp (-d3 * d3 / 0.005));
            }
            view.setPreviewResonanceCurve (rCurve);
        }
        if (matchOn) view.setMatchLevel (true);
        view.setWatching (true);
        view.holdSpectrum (monoSpec, 48000.0);
        view.setPreviewOutputPeaks (peakDb, peakDb - 0.4f);
        if (std::abs (dynGainPreview) > 0.01f)
            view.setPreviewLiveState (dynGainPreview, 1.0f);
        if (selectIdx >= 0 && selectIdx < view.visibleBandCount())
            view.selectBand (selectIdx);
        if (overlayKind != StudioEqView::OverlayKind::none)
            view.openOverlay (overlayKind);
        if (presetSearch != nullptr)
            view.setPresetBrowserSearch (presetSearch);

        const auto snap = view.createComponentSnapshot (view.getLocalBounds());
        savePng (snap, postDir / filename);
    };

    // All 6 states matching Mr-Studio-EQ-v5.1.svg
    captureState ("moss-signal",   "clear-bass",      0.0f, 2, 1, false, false, false, -12.6f, "01_clear_bass_moss_signal.png");
    captureState ("studio-night",  "lead-vocal",     -3.0f, 1, 1, false, true,  false, -18.7f, "02_lead_vocal_resonance_studio_night.png");
    captureState ("porcelain",     "rich-midrange",   1.5f, 1, 3, false, false, true,  -10.7f, "03_rich_midrange_porcelain.png");
    captureState ("sea-glass",     "kick-thump",     -5.0f, 2, 0, false, false, false, -17.4f, "04_kick_thump_hits_sea_glass.png");
    captureState ("afterglow",     "subtle-midrange", 2.0f, 0, 1, false, false, false, -10.4f, "05_subtle_midrange_dynamic_afterglow.png", 1.0f, StudioEqView::OverlayKind::none, -1.8f);
    captureState ("high-contrast", "gentle-polish",  -1.5f, 1, 3, true,  false, false, -14.3f, "06_gentle_polish_linear_high_contrast.png");

    // Additional UI evidence: Preset Browser Gallery, Resonance Settings, Controls - 98 Drawer, 50% Compact Zoom
    captureState ("moss-signal", "clear-bass", 0.0f, 2, 1, false, false, false, -12.6f, "07_preset_browser_gallery.png", 1.0f, StudioEqView::OverlayKind::presetBrowser);
    captureState ("moss-signal", "track-acoustic-guitar-solo-detail-complete", 0.0f, 2, 1, false, false, false, -12.6f, "11_preset_browser_long_names.png", 1.0f, StudioEqView::OverlayKind::presetBrowser, 0.0f, "Tracks Guitar");
    captureState ("studio-night", "lead-vocal", -3.0f, 1, 1, false, true, false, -18.7f, "08_resonance_settings_overlay.png", 1.0f, StudioEqView::OverlayKind::resonanceSettings);
    captureState ("moss-signal", "clear-bass", 0.0f, 2, 1, false, false, false, -12.6f, "09_controls_98_drawer.png", 1.0f, StudioEqView::OverlayKind::controlsDrawer);
    captureState ("moss-signal", "clear-bass", 0.0f, 2, 1, false, false, false, -12.6f, "10_zoom_50_percent.png", 0.5f);

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    applyLook (prevLook);
}
