#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrSpectralDelayView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSpectralDelay.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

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
namespace sd = ms::dsp::spectralDelay;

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

    void makeParityInput (std::vector<float>& l, std::vector<float>& r, int frames, double sr)
    {
        l.assign (static_cast<size_t> (frames), 0.0f);
        r.assign (static_cast<size_t> (frames), 0.0f);
        constexpr double tau = 2.0 * std::numbers::pi;
        std::uint32_t seed = 93u;
        auto nextRand = [&seed]() -> float
        {
            seed = static_cast<std::uint32_t> ((static_cast<std::uint64_t> (seed) * 16807u) % 2147483647u);
            return 2.0f * static_cast<float> (seed) / 2147483647.0f - 1.0f;
        };
        const int activeFrames = frames / 2;
        for (int i = 0; i < activeFrames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double env = (i % 4800 < 1600) ? 0.65 : 0.12;
            const float nL = nextRand();
            const float nR = nextRand();
            const double low = 0.35 * std::sin (tau * 85.0 * t);
            const double mid = 0.28 * std::sin (tau * 780.0 * t);
            const double hi = 0.22 * std::sin (tau * 5600.0 * t);
            l[static_cast<size_t> (i)] = static_cast<float> (env * (low + mid + hi + 0.08 * nL));
            r[static_cast<size_t> (i)] = static_cast<float> (env * (0.9 * low - 0.85 * mid + 1.05 * hi + 0.08 * nR));
        }
    }

    std::vector<float> renderParityCase (const std::vector<float>& params, double sr, int frames, double bpm = 120.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrSpectralDelay);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l, r;
        makeParityInput (l, r, frames, sr);
        for (int pos = 0; pos < frames; pos += 256)
        {
            const int n = std::min (256, frames - pos);
            fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, bpm);
        }
        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames * 2 + 1));
        for (int i = 0; i < frames; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (static_cast<float> (fx->latencySamples()));
        return out;
    }

    std::vector<float> buildLegacyParitySuite()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSpectralDelay);
        std::vector<float> defParams;
        for (const auto& sp : specs)
            defParams.push_back (sp.defaultValue);

        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };
        constexpr int frames = 48000;
        append (renderParityCase (defParams, 48000.0, frames, 120.0));
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrSpectralDelay))
            append (renderParityCase (dsp::valuesFor (dsp::EffectType::mrSpectralDelay, p), 48000.0, frames, 120.0));
        return all;
    }

    void generatePreviewAudio (std::vector<float>& preL, std::vector<float>& preR,
                               std::vector<float>& postL, std::vector<float>& postR,
                               std::array<float, 3>& bandEnergy,
                               const std::array<float, sd::numParams>& params,
                               double bpm, double sr = 48000.0)
    {
        constexpr int fftN = sd::analysisFftSize;
        const int settle = static_cast<int> (sr * 1.25);
        const int total = settle + fftN;
        std::vector<float> srcL (static_cast<size_t> (total), 0.0f);
        std::vector<float> srcR (static_cast<size_t> (total), 0.0f);

        constexpr double tau = 2.0 * std::numbers::pi;
        std::uint32_t seed = 93u;
        auto nextRand = [&seed]() -> float
        {
            seed = static_cast<std::uint32_t> ((static_cast<std::uint64_t> (seed) * 16807u) % 2147483647u);
            return 2.0f * static_cast<float> (seed) / 2147483647.0f - 1.0f;
        };

        float pinkL = 0.0f, pinkR = 0.0f, redL = 0.0f, redR = 0.0f, prevL = 0.0f, prevR = 0.0f;
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double u = std::fmod (t, 0.5);
            const double m = std::fmod (t, 0.25);
            const float nL = nextRand();
            const float nR = nextRand();
            pinkL = 0.97f * pinkL + 0.15f * nL;
            pinkR = 0.97f * pinkR + 0.15f * nR;
            redL = 0.997f * redL + 0.032f * nL;
            redR = 0.997f * redR + 0.032f * nR;

            const double kick = 0.34 * std::sin (tau * (49.0 * u + 2.3 * (1.0 - std::exp (-u * 47.0)))) * std::exp (-u * 15.0);
            const double bass = 0.14 * (std::sin (tau * 55.0 * u) + 0.32 * std::sin (tau * 110.0 * u) + 0.17 * std::sin (tau * 165.0 * u)) * std::exp (-1.6 * u);
            double pluck = 0.0;
            for (int h = 1; h <= 8; ++h)
                pluck += std::sin (tau * 220.0 * h * m + 0.15 * h) * std::exp (-(8.0 + 2.0 * h) * m) / h;
            const double hatL = 0.046 * (nL - prevL) * std::exp (-m * 44.0);
            const double hatR = 0.046 * (nR - prevR) * std::exp (-m * 44.0);
            prevL = nL;
            prevR = nR;

            srcL[static_cast<size_t> (i)] = static_cast<float> (kick + bass + 0.16 * pluck + hatL + 0.044 * (0.36f * nL + pinkL + redL));
            srcR[static_cast<size_t> (i)] = static_cast<float> (kick + bass + 0.15 * pluck + hatR + 0.044 * (0.36f * nR + pinkR + redR));
        }

        auto fx = dsp::createEffect (dsp::EffectType::mrSpectralDelay);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();
        sd::addAnalysisSubscriber (*fx);

        std::vector<float> procL = srcL;
        std::vector<float> procR = srcR;
        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (procL.data() + pos, procR.data() + pos, chunk, nullptr, nullptr, bpm);
        }

        sd::AnalysisSnapshot snap;
        if (sd::readAnalysisSnapshot (*fx, snap, 0, true))
            bandEnergy = snap.bandEnergy;
        else
            bandEnergy = { 0.0f, 0.0f, 0.0f };
        sd::removeAnalysisSubscriber (*fx);

        preL.assign (srcL.begin() + settle, srcL.end());
        preR.assign (srcR.begin() + settle, srcR.end());
        postL.assign (procL.begin() + settle, procL.end());
        postR.assign (procR.begin() + settle, procR.end());
    }
}

TEST_CASE ("Mr Spectral Delay v5.1 native 960x680 UI layout, rotary hierarchy, gain independence, factory preset gain preservation, FFT, themes, and QA captures", "[ui][mrSpectralDelay]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;

    // 1. Source hygiene: zero hardcoded colour literals and pure ASCII in MrSpectralDelayView.h/.cpp
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const auto& rel : { "src/app/views/MrSpectralDelayView.h", "src/app/views/MrSpectralDelayView.cpp" })
        {
            const auto content = readWholeFile (srcRoot / rel);
            INFO (rel);
            CHECK (content.find ("juce::Colours::") == std::string::npos);
            CHECK (content.find ("Colour (0x") == std::string::npos);
            CHECK (content.find ("Colour(0x") == std::string::npos);
            for (const unsigned char c : content)
                CHECK (c <= 0x7Fu);
        }
    }

    // 2. Pure static math: frequency/gain axes, echo span & repeats, flat unity wet envelope
    {
        CHECK (MrSpectralDelayView::freqToLogicalX (20.0) == Approx (406.0f).margin (0.01f));
        CHECK (MrSpectralDelayView::freqToLogicalX (20000.0) == Approx (895.0f).margin (0.01f));
        CHECK (MrSpectralDelayView::logicalXToFreq (MrSpectralDelayView::freqToLogicalX (250.0)) == Approx (250.0).margin (0.1));
        CHECK (MrSpectralDelayView::logicalXToFreq (MrSpectralDelayView::freqToLogicalX (2500.0)) == Approx (2500.0).margin (1.0));

        CHECK (MrSpectralDelayView::gainDbToLogicalY (12.0) == Approx (122.0f).margin (0.01f));
        CHECK (MrSpectralDelayView::gainDbToLogicalY (0.0) == Approx (170.0f).margin (0.01f));
        CHECK (MrSpectralDelayView::gainDbToLogicalY (-24.0) == Approx (266.0f).margin (0.01f));
        CHECK (MrSpectralDelayView::logicalYToGainDb (170.0f) == Approx (0.0).margin (0.01));

        // Flat unity wet envelope at default 0 dB band gains
        std::array<float, sd::numParams> defP {};
        const auto& specs = sd::specs();
        for (size_t i = 0; i < specs.size(); ++i)
            defP[i] = specs[i].defaultValue;
        for (double f : { 25.0, 120.0, 250.0, 900.0, 2500.0, 12000.0 })
            CHECK (MrSpectralDelayView::computeWetGainEnvelopeDb (f, defP, 48000.0) == Approx (0.0).margin (1.0e-5));

        // Echo span rounds up to 250 ms multiple beyond 3.3 * maxDelayMs
        CHECK (MrSpectralDelayView::computeEchoSpanMs (defP, 120.0) == Approx (1250.0)); // 320 * 3.3 = 1056 -> 1250

        // Zero feedback produces a single repeat per band
        auto zeroFb = defP;
        zeroFb[sd::pLowFb] = zeroFb[sd::pMidFb] = zeroFb[sd::pHighFb] = 0.0f;
        const auto zeroTaps = MrSpectralDelayView::computePredictedEchoes (zeroFb, 120.0);
        CHECK (zeroTaps.size() == 3u);
    }

    // 3. Construct native 960x680 editor bound to real Studio project
    Studio studio;
    auto& song = studio.project();
    song.bpm = 120.0;
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[0].name = "Master";
    const auto fxId = song.addEffect (0, "mrSpectralDelay");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    applyLook ("moss-signal");
    lnf.applyTokens();

    MrSpectralDelayView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (MrSpectralDelayView::baseWidth, MrSpectralDelayView::baseHeight);

    // 4. Layout & rotary hierarchy verification
    CHECK (view.getWidth() == 960);
    CHECK (view.getHeight() == 680);
    CHECK (view.controlsDrawerParamCount() == 19);

    // 3 equal band cards
    const auto card0 = view.bandCardBoundsPixels (0);
    const auto card1 = view.bandCardBoundsPixels (1);
    const auto card2 = view.bandCardBoundsPixels (2);
    CHECK (card0.getWidth() == card1.getWidth());
    CHECK (card1.getWidth() == card2.getWidth());
    CHECK (card0.getHeight() == card1.getHeight());
    CHECK_FALSE (card0.intersects (card1));
    CHECK_FALSE (card1.intersects (card2));

    // Face diameter hierarchy: Time/Feedback = 40 px, Band Gain = 56 px (+40%), Side bottom = 50 px, Overall Gain = 90 px centered at x = 480
    for (int b = 0; b < 3; ++b)
    {
        CHECK (view.knobFaceDiameterLogical (b * 3 + 0) == Approx (40.0f));
        CHECK (view.knobFaceDiameterLogical (b * 3 + 1) == Approx (40.0f));
        CHECK (view.knobFaceDiameterLogical (b * 3 + 2) == Approx (56.0f));
    }
    CHECK (view.knobFaceDiameterLogical (9)  == Approx (50.0f));  // Low / Mid
    CHECK (view.knobFaceDiameterLogical (10) == Approx (50.0f));  // Mid / High
    CHECK (view.knobFaceDiameterLogical (11) == Approx (90.0f));  // Overall Gain
    CHECK (view.knobFaceDiameterLogical (12) == Approx (50.0f));  // Glide
    CHECK (view.knobFaceDiameterLogical (13) == Approx (50.0f));  // Mix
    CHECK (view.knobCenterLogical (11).x == Approx (480.0f));

    // No collisions between any readout pills or between readout pills and non-owner cards
    for (int i = 0; i < MrSpectralDelayView::numVisibleKnobs; ++i)
    {
        const auto ri = view.readoutBoundsPixels (i);
        CHECK (ri.getWidth() >= 70);
        CHECK (ri.getHeight() >= 18);
        for (int j = i + 1; j < MrSpectralDelayView::numVisibleKnobs; ++j)
            CHECK_FALSE (ri.intersects (view.readoutBoundsPixels (j)));
    }

    // 5. Gain independence acceptance test (guide section QA & Acceptance):
    //    Drag handle 2 (Mid) to -6 dB -> Mid follows, Low & High stay 0 dB.
    //    Set Overall Gain to -6 dB and double-click it -> Mid remains -6 dB and Overall Gain returns to 0 dB.
    {
        view.beginBandGainDrag (1);
        view.updateBandGainDragLogicalY (1, MrSpectralDelayView::gainDbToLogicalY (-6.0));
        view.endBandGainDrag (false);

        const auto* fx = song.findEffect (fxId);
        REQUIRE (fx != nullptr);
        CHECK (fx->params.at ("midGain") == Approx (-6.0f).margin (0.15f));
        CHECK ((fx->params.count ("lowGain") == 0 || fx->params.at ("lowGain") == Approx (0.0f)));
        CHECK ((fx->params.count ("highGain") == 0 || fx->params.at ("highGain") == Approx (0.0f)));

        REQUIRE (view.commitValueText (sd::pOutputGainDb, "-6.0 dB"));
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (-6.0f).margin (0.05f));

        view.doubleClickKnobForTest (11); // Master Overall Gain knob
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (0.0f).margin (0.01f));
        CHECK (song.findEffect (fxId)->params.at ("midGain") == Approx (-6.0f).margin (0.15f));
    }

    // 6. Factory preset selection preserves Overall Gain; explicit Init resets unity (0.0 dB)
    {
        REQUIRE (view.commitValueText (sd::pOutputGainDb, "-3.5 dB"));
        REQUIRE (view.applyFactoryPresetById ("mrSpectralDelayCascadingTails"));
        CHECK (song.findEffect (fxId)->params.at ("highGain") == Approx (1.5f));
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (-3.5f).margin (0.05f));

        REQUIRE (view.applyFactoryPresetById ("mrSpectralDelayVocalAirHalo"));
        CHECK (song.findEffect (fxId)->params.at ("lowGain") == Approx (-24.0f));
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (-3.5f).margin (0.05f));

        // Master stays centered at x = 480 across preset and sync switches
        CHECK (view.knobCenterLogical (11).x == Approx (480.0f));

        // Explicit Init restores unity
        view.resetBankToInit();
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (0.0f).margin (0.01f));
        CHECK (song.findEffect (fxId)->params.at ("lowMs") == Approx (320.0f));
    }

    // 7. Tempo sync preserves both free ms and sync division values independently + crossover 120 Hz spacing guard
    {
        REQUIRE (view.commitValueText (sd::pLowMs, "415 ms"));
        view.setTempoSyncEnabled (true);
        CHECK (view.isTempoSyncEnabled());
        CHECK (view.activeParamForKnobSlot (0) == sd::pLowSync);
        REQUIRE (view.commitValueText (sd::pLowSync, "1/8D"));
        CHECK (song.findEffect (fxId)->params.at ("lowSync") == Approx (3.0f));
        CHECK (song.findEffect (fxId)->params.at ("lowMs") == Approx (415.0f));

        view.setTempoSyncEnabled (false);
        CHECK (view.activeParamForKnobSlot (0) == sd::pLowMs);
        CHECK (song.findEffect (fxId)->params.at ("lowMs") == Approx (415.0f));
        CHECK (song.findEffect (fxId)->params.at ("lowSync") == Approx (3.0f));

        // Crossover 120 Hz minimum spacing guard
        view.beginCrossoverDrag (0);
        view.updateCrossoverDragLogicalX (0, MrSpectralDelayView::freqToLogicalX (1200.0));
        view.endCrossoverDrag (false);
        CHECK (song.findEffect (fxId)->params.at ("lowMidHz") == Approx (1200.0f).margin (5.0f));
        view.beginCrossoverDrag (1);
        view.updateCrossoverDragLogicalX (1, MrSpectralDelayView::freqToLogicalX (1000.0));
        view.endCrossoverDrag (false);
        CHECK (song.findEffect (fxId)->params.at ("midHighHz") >= song.findEffect (fxId)->params.at ("lowMidHz") + 120.0f - 1.0f);
    }

    // 8. A/B bank independence, copy, undo/redo, user preset save/load/delete, and legacy song reload
    {
        view.resetBankToInit();
        REQUIRE (view.commitValueText (sd::pOutputGainDb, "+2.5 dB"));
        REQUIRE (view.commitValueText (sd::pMix, "72%"));

        view.selectBank (1);
        REQUIRE (view.commitValueText (sd::pOutputGainDb, "-4.0 dB"));
        REQUIRE (view.commitValueText (sd::pMix, "28%"));

        view.selectBank (0);
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (2.5f));
        CHECK (song.findEffect (fxId)->params.at ("mix") == Approx (72.0f));

        view.copyActiveBankToOther();
        view.selectBank (1);
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (2.5f));
        CHECK (song.findEffect (fxId)->params.at ("mix") == Approx (72.0f));

        // Project save/reload preserves outputGainDb, and legacy song without outputGainDb loads cleanly at 0.0 dB
        const auto json = projectToJson (song);
        model::Project loaded;
        REQUIRE (projectFromJson (json, loaded).ok());
        REQUIRE_FALSE (loaded.mixer.empty());
        REQUIRE_FALSE (loaded.mixer[0].effects.empty());
        const auto& reloadedFx = loaded.mixer[0].effects.back();
        CHECK (reloadedFx.type == "mrSpectralDelay");
        CHECK (reloadedFx.params.at ("outputGainDb") == Approx (2.5f));

        const auto legacyJson = json.replace ("\"outputGainDb\"", "\"legacyUnusedKey\"");
        model::Project legacyLoaded;
        REQUIRE (projectFromJson (legacyJson, legacyLoaded).ok());
        REQUIRE_FALSE (legacyLoaded.mixer.empty());
        REQUIRE_FALSE (legacyLoaded.mixer[0].effects.empty());
        const auto& legacyFx = legacyLoaded.mixer[0].effects.back();
        CHECK (legacyFx.type == "mrSpectralDelay");
        CHECK (legacyFx.params.count ("outputGainDb") == 0u);

        // User preset round-trip + factory protection
        CHECK_FALSE (view.canDeleteCurrentPreset());
        const juce::String userName = "QA Spectral Test";
        REQUIRE (view.saveUserPresetDirect (userName));
        CHECK (view.canDeleteCurrentPreset());
        view.resetBankToInit();
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (0.0f));
        REQUIRE (view.applyFactoryPresetById ("user:" + userName.toStdString()));
        CHECK (song.findEffect (fxId)->params.at ("outputGainDb") == Approx (2.5f));
        REQUIRE (view.deleteCurrentUserPresetDirect());
        CHECK_FALSE (view.canDeleteCurrentPreset());
    }

    // 9. Owner-contained overlays (Controls - 19, Help, Preset, Look) stay strictly inside editor bounds
    {
        for (const auto kind : { MrSpectralDelayView::OverlayKind::controlsDrawer,
                                 MrSpectralDelayView::OverlayKind::presetPicker,
                                 MrSpectralDelayView::OverlayKind::helpGuide,
                                 MrSpectralDelayView::OverlayKind::lookPicker })
        {
            view.openOverlay (kind);
            CHECK (view.currentOverlay() == kind);
            const auto b = view.activeOverlayBounds();
            CHECK_FALSE (b.isEmpty());
            CHECK (view.getLocalBounds().contains (b));
            view.closeOverlay();
            CHECK (view.currentOverlay() == MrSpectralDelayView::OverlayKind::none);
        }
    }

    // 10. Spectrum analyzer: silence, sine, opposite-polarity stereo, Freeze, and Hover probes
    {
        std::vector<float> zero (sd::analysisFftSize, 0.0f);
        view.feedAnalysisBuffersForTest (zero.data(), zero.data(), zero.data(), zero.data(), sd::analysisFftSize, 48000.0);
        CHECK (view.displayedSpectrum().valid);
        CHECK (view.displayedSpectrum().peakDbL < -100.0f);

        // Opposite-polarity 1 kHz stereo sine must NOT cancel in stereo-power FFT
        std::vector<float> pos (sd::analysisFftSize), neg (sd::analysisFftSize);
        for (int i = 0; i < sd::analysisFftSize; ++i)
        {
            const float s = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * static_cast<double> (i) / 48000.0));
            pos[static_cast<size_t> (i)] = s;
            neg[static_cast<size_t> (i)] = -s;
        }
        view.feedAnalysisBuffersForTest (pos.data(), neg.data(), pos.data(), neg.data(), sd::analysisFftSize, 48000.0);
        const int idx1k = juce::roundToInt ((MrSpectralDelayView::freqToLogicalX (1000.0) - 406.0f));
        CHECK (view.displayedSpectrum().postDb[static_cast<size_t> (idx1k)] > -10.0f);

        // Freeze holds current spectrum when silence arrives
        const float held1k = view.displayedSpectrum().postDb[static_cast<size_t> (idx1k)];
        view.setFreeze (true);
        CHECK (view.isFrozen());
        view.feedAnalysisBuffersForTest (zero.data(), zero.data(), zero.data(), zero.data(), sd::analysisFftSize, 48000.0);
        CHECK (view.displayedSpectrum().postDb[static_cast<size_t> (idx1k)] == Approx (held1k));
        view.setFreeze (false);

        // Hover probes on both ECHOES and SPECTRUM
        view.setHoverLogicalPointForTest (juce::Point<float> (120.0f, 192.0f));
        CHECK (view.isHoverProbeVisible());
        CHECK (view.hoverProbeText().contains ("Repeat"));
        view.setHoverLogicalPointForTest (juce::Point<float> (683.0f, 170.0f));
        CHECK (view.isHoverProbeVisible());
        CHECK (view.hoverProbeText().contains ("In"));
        CHECK (view.hoverProbeText().contains ("Out"));
        view.setHoverLogicalPointForTest (std::nullopt);
        CHECK_FALSE (view.isHoverProbeVisible());
    }

    // 11. All 14 built-in Looks + 50%..200% scaling redraw cleanly
    for (const auto& lk : ui::factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    for (const float sc : { 0.5f, 1.0f, 1.5f, 2.0f })
    {
        view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (680.0f * sc));
        CHECK (view.currentScale() == Approx (sc).margin (0.02f));
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 2000);
    }
    view.setSize (960, 680);

    // 12. Optional QA visual captures & bit-exact legacy audio parity (gated strictly by MS_SPECTRAL_DELAY_CAPTURE_DIR)
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_SPECTRAL_DELAY_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path qaDir (capDirStr.toStdString());
        const std::filesystem::path actualDir = qaDir / "actual";
        const std::filesystem::path baseDir = qaDir / "baseline";
        std::filesystem::create_directories (actualDir);

        struct SvgState
        {
            const char* file;
            const char* presetId;
            const char* lookId;
            double bpm;
            float outputGainDb;
        };
        const std::array<SvgState, 6> states {{
            { "01_cascading_tails_moss_signal.png",     "mrSpectralDelayCascadingTails",   "moss-signal",   120.0,  0.0f },
            { "02_shimmer_sweep_studio_night.png",      "mrSpectralDelayShimmerSweep",     "studio-night",  120.0, -2.0f },
            { "03_synced_polyrhythm_porcelain.png",     "mrSpectralDelaySyncedPolyrhythm", "porcelain",     110.0, -3.5f },
            { "04_dub_sub_anchor_sea_glass.png",        "mrSpectralDelayDubSubAnchor",     "sea-glass",      94.0, -4.0f },
            { "05_vocal_air_halo_afterglow.png",        "mrSpectralDelayVocalAirHalo",     "afterglow",     120.0,  1.0f },
            { "06_guitar_split_space_high_contrast.png","mrSpectralDelayGuitarSplitSpace", "high-contrast", 136.0, -2.0f }
        }};

        view.selectBank (0);
        for (size_t i = 0; i < states.size(); ++i)
        {
            const auto& st = states[i];
            applyLook (st.lookId);
            lnf.applyTokens();
            song.bpm = st.bpm;
            view.setBypassedState (false);
            view.setFreeze (false);
            REQUIRE (view.applyFactoryPresetById (st.presetId));
            REQUIRE (view.commitValueText (sd::pOutputGainDb, juce::String (st.outputGainDb, 1)));
            view.sendLookAndFeelChange();

            std::vector<float> preL, preR, postL, postR;
            std::array<float, 3> bandE {};
            generatePreviewAudio (preL, preR, postL, postR, bandE, view.bankValues (view.activeBankIndex()), st.bpm);
            view.feedAnalysisBuffersForTest (preL.data(), preR.data(), postL.data(), postR.data(),
                                             static_cast<int> (preL.size()), 48000.0, bandE);

            view.setSize (960, 680);
            savePng (view.createComponentSnapshot (view.getLocalBounds(), false), actualDir / st.file);

            if (i == 0)
            {
                // High-res 1920x1360 hero matching Mr-Spectral-Delay-v5.1.png!
                view.setSize (1920, 1360);
                savePng (view.createComponentSnapshot (view.getLocalBounds(), false), actualDir / "00_hero_1920x1360.png");
                view.setSize (960, 680);
            }
        }

        // Extra QA state captures (Moss & Signal, Cascading Tails)
        applyLook ("moss-signal");
        lnf.applyTokens();
        song.bpm = 120.0;
        REQUIRE (view.applyFactoryPresetById ("mrSpectralDelayCascadingTails"));
        REQUIRE (view.commitValueText (sd::pOutputGainDb, "0.0"));
        view.sendLookAndFeelChange();

        view.setSize (480, 340);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), actualDir / "07_compact_50pct.png");
        view.setSize (960, 680);

        view.openOverlay (MrSpectralDelayView::OverlayKind::controlsDrawer);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), actualDir / "08_controls_drawer.png");
        view.openOverlay (MrSpectralDelayView::OverlayKind::helpGuide);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), actualDir / "09_help_overlay.png");
        view.closeOverlay();

        view.setBypassedState (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), actualDir / "10_bypassed.png");
        view.setBypassedState (false);

        // Paint & CPU performance telemetry
        {
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 50; ++k)
                (void) view.createComponentSnapshot (view.getLocalBounds(), false);
            const auto t1 = std::chrono::steady_clock::now();
            const double paintMs = std::chrono::duration<double, std::milli> (t1 - t0).count() / 50.0;

            std::ofstream perf (actualDir / "perf_after.txt", std::ios::trunc);
            perf << std::fixed << std::setprecision (3) << "uiPaintMs=" << paintMs << "\n";
            for (double sr : { 44100.0, 48000.0, 96000.0 })
            {
                auto fx = dsp::createEffect (dsp::EffectType::mrSpectralDelay);
                fx->prepare (sr, 512);
                const auto vals = dsp::valuesFor (dsp::EffectType::mrSpectralDelay,
                                                  dsp::builtInPresets (dsp::EffectType::mrSpectralDelay)[0]);
                for (size_t i = 0; i < vals.size(); ++i)
                    fx->setParam (static_cast<int> (i), vals[i]);
                fx->reset();

                constexpr int block = 256;
                const int blocks = static_cast<int> (sr * 10.0 / block);
                std::vector<float> l (block), r (block);
                for (int i = 0; i < block; ++i)
                {
                    l[static_cast<size_t> (i)] = 0.25f * std::sin (0.07f * static_cast<float> (i));
                    r[static_cast<size_t> (i)] = 0.25f * std::cos (0.09f * static_cast<float> (i));
                }
                for (int b = 0; b < 50; ++b)
                    fx->process (l.data(), r.data(), block, nullptr, nullptr, 120.0);

                const auto d0 = std::chrono::steady_clock::now();
                for (int b = 0; b < blocks; ++b)
                    fx->process (l.data(), r.data(), block, nullptr, nullptr, 120.0);
                const auto d1 = std::chrono::steady_clock::now();
                const double elapsedMs = std::chrono::duration<double, std::milli> (d1 - d0).count();
                const double realMs = static_cast<double> (blocks * block) * 1000.0 / sr;
                perf << "sr=" << sr << " latency=" << fx->latencySamples()
                     << " pctRealtime=" << (elapsedMs / realMs * 100.0) << "% usPer256="
                     << (elapsedMs * 1000.0 / static_cast<double> (blocks)) << "\n";
            }
        }

        // Bit-exact legacy audio parity (maxDiff == 0.0f) against baseline/audio_before.f32
        const auto audioAfter = buildLegacyParitySuite();
        {
            std::ofstream f (actualDir / "audio_after.f32", std::ios::binary | std::ios::trunc);
            REQUIRE (f.good());
            f.write (reinterpret_cast<const char*> (audioAfter.data()),
                     static_cast<std::streamsize> (audioAfter.size() * sizeof (float)));
        }
        if (std::filesystem::exists (baseDir / "audio_before.f32"))
        {
            const auto beforeStr = readWholeFile (baseDir / "audio_before.f32");
            REQUIRE (beforeStr.size() == audioAfter.size() * sizeof (float));
            std::vector<float> audioBefore (audioAfter.size());
            std::memcpy (audioBefore.data(), beforeStr.data(), beforeStr.size());
            float maxDiff = 0.0f;
            for (size_t i = 0; i < audioAfter.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (audioAfter[i] - audioBefore[i]));
            std::ofstream par (actualDir / "audio_parity.txt", std::ios::trunc);
            par << "floats=" << audioAfter.size() << " maxDiff=" << std::setprecision (9) << maxDiff << "\n";
            CHECK (maxDiff == 0.0f);
        }
    }

    view.setLookAndFeel (nullptr);
}
