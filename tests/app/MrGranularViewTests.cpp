#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrGranularView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrGranular.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace gr = ms::dsp::granular;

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

    float paramOrDef (Studio& studio, model::Id fxId, const char* id, float defVal)
    {
        if (const auto* e = studio.project().findEffect (fxId))
            if (auto it = e->params.find (id); it != e->params.end())
                return it->second;
        return defVal;
    }

    gr::Telemetry makeFixtureTelemetry (bool holding, int activeVoices, float capturedSec = 2.0f)
    {
        gr::Telemetry t {};
        t.holding = holding;
        t.hasCapture = capturedSec > 0.0f;
        t.captureMissing = holding && ! t.hasCapture;
        t.activeVoices = activeVoices;
        t.capturedSeconds = capturedSec;
        t.bufferSeconds = 2.0f;
        if (t.hasCapture)
        {
            for (int i = 0; i < gr::waveformBins; ++i)
            {
                const float u = static_cast<float> (i) / static_cast<float> (gr::waveformBins - 1);
                const float env = 0.28f
                    + 0.42f * std::pow (std::max (0.0f, std::sin (u * 3.14159f * 4.5f + 0.35f)), 2.0f)
                    + 0.24f * std::abs (std::sin (u * 3.14159f * 13.0f + 0.8f));
                t.envelope[static_cast<size_t> (i)] = std::clamp (env * (0.35f + 0.65f * std::sin (u * 3.14159f * 0.92f + 0.15f)), 0.08f, 0.96f);
            }
        }
        return t;
    }

    // Freeze a deterministic vowel take, mute input, serialize state, reopen twice & export bit-identically
    std::vector<float> renderGranularHeldExport (double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrGranular);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        fx->setParam (gr::pHold, 0.0f);
        fx->setParam (gr::pGrainMs, 185.0f);
        fx->setParam (gr::pDensity, 21.0f);
        fx->setParam (gr::pPitch, -7.0f);
        fx->setParam (gr::pPosition, 64.0f);
        fx->setParam (gr::pSpread, 72.0f);
        fx->setParam (gr::pMix, 75.0f);
        fx->setParam (gr::pSeed, 2779.0f);
        fx->reset();

        constexpr int feedN = 48000; // 1.0 s
        std::vector<float> l (feedN), r (feedN);
        for (int i = 0; i < feedN; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float v = static_cast<float> (0.40 * std::sin (2.0 * std::numbers::pi * 220.0 * t)
                                              + 0.22 * std::sin (2.0 * std::numbers::pi * 660.0 * t)
                                              + 0.12 * std::sin (2.0 * std::numbers::pi * 1100.0 * t));
            l[static_cast<size_t> (i)] = v;
            r[static_cast<size_t> (i)] = v * 0.92f;
        }
        for (int pos = 0; pos < feedN; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, std::min (256, feedN - pos), nullptr, nullptr, 120.0);

        // Freeze & process one muted block to latch snapshot
        fx->setParam (gr::pHold, 1.0f);
        std::vector<float> muteL (2048, 0.0f), muteR (2048, 0.0f);
        for (int pos = 0; pos < 2048; pos += 256)
            fx->process (muteL.data() + pos, muteR.data() + pos, 256, nullptr, nullptr, 120.0);

        const std::string saved = fx->saveState();
        REQUIRE (! saved.empty());

        auto exportOnce = [&saved, sr] ()
        {
            auto inst = dsp::createEffect (dsp::EffectType::mrGranular);
            inst->prepare (sr, 256);
            inst->setParam (gr::pHold, 1.0f);
            inst->setParam (gr::pGrainMs, 185.0f);
            inst->setParam (gr::pDensity, 21.0f);
            inst->setParam (gr::pPitch, -7.0f);
            inst->setParam (gr::pPosition, 64.0f);
            inst->setParam (gr::pSpread, 72.0f);
            inst->setParam (gr::pMix, 75.0f);
            inst->setParam (gr::pSeed, 2779.0f);
            inst->loadState (saved);
            inst->reset();

            constexpr int outN = 24000; // 0.5 s muted live input
            std::vector<float> oL (outN, 0.0f), oR (outN, 0.0f);
            for (int pos = 0; pos < outN; pos += 256)
                inst->process (oL.data() + pos, oR.data() + pos, std::min (256, outN - pos), nullptr, nullptr, 120.0);

            std::vector<float> interleaved;
            interleaved.reserve (outN * 2);
            for (int i = 0; i < outN; ++i)
            {
                interleaved.push_back (oL[static_cast<size_t> (i)]);
                interleaved.push_back (oR[static_cast<size_t> (i)]);
            }
            return interleaved;
        };

        const auto run1 = exportOnce();
        const auto run2 = exportOnce();
        REQUIRE (run1 == run2); // Bit-identical repeated export
        return run1;
    }
}

TEST_CASE ("Mr Granular v5.1 contract, pure geometry helpers and DSP boundary telemetry", "[ui][mrGranular]")
{
    // 1. Exact 8-parameter contract in stored order
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrGranular);
    REQUIRE (specs.size() == 8u);
    CHECK (specs[0].id == std::string ("hold"));
    CHECK (specs[1].id == std::string ("grainMs"));
    CHECK (specs[2].id == std::string ("density"));
    CHECK (specs[3].id == std::string ("pitch"));
    CHECK (specs[4].id == std::string ("position"));
    CHECK (specs[5].id == std::string ("spread"));
    CHECK (specs[6].id == std::string ("mix"));
    CHECK (specs[7].id == std::string ("seed"));
    CHECK (specs[0].toggle);
    CHECK (specs[1].min == Approx (15.0f));
    CHECK (specs[1].max == Approx (400.0f));
    CHECK (specs[1].defaultValue == Approx (90.0f));
    CHECK (specs[2].min == Approx (1.0f));
    CHECK (specs[2].max == Approx (40.0f));
    CHECK (specs[2].defaultValue == Approx (12.0f));
    CHECK (specs[3].min == Approx (-24.0f));
    CHECK (specs[3].max == Approx (24.0f));
    CHECK (specs[3].defaultValue == Approx (0.0f));
    CHECK (specs[4].defaultValue == Approx (35.0f));
    CHECK (specs[5].defaultValue == Approx (45.0f));
    CHECK (specs[6].defaultValue == Approx (50.0f));
    CHECK (specs[7].min == Approx (1.0f));
    CHECK (specs[7].max == Approx (9999.0f));
    CHECK (specs[7].defaultValue == Approx (1337.0f));

    // 2. Scan selection math
    {
        const auto defSel = MrGranularView::computeScanSelection (35.0f, 45.0f);
        CHECK (defSel.centerNorm == Approx (0.65f).margin (1e-5f));
        CHECK (defSel.leftNorm   == Approx (0.5375f).margin (1e-5f));
        CHECK (defSel.rightNorm  == Approx (0.7625f).margin (1e-5f));

        const auto rightSel = MrGranularView::computeScanSelection (0.0f, 45.0f);
        CHECK (rightSel.centerNorm == Approx (1.0f).margin (1e-5f));
        CHECK (rightSel.rightNorm  == Approx (1.0f).margin (1e-5f));

        const auto leftSel = MrGranularView::computeScanSelection (100.0f, 45.0f);
        CHECK (leftSel.centerNorm == Approx (0.0f).margin (1e-5f));
        CHECK (leftSel.leftNorm   == Approx (0.0f).margin (1e-5f));

        const auto zeroSpread = MrGranularView::computeScanSelection (35.0f, 0.0f);
        CHECK (zeroSpread.leftNorm  == Approx (0.65f).margin (1e-5f));
        CHECK (zeroSpread.rightNorm == Approx (0.65f).margin (1e-5f));

        const auto frozenSel = MrGranularView::computeScanSelection (64.0f, 72.0f);
        CHECK (frozenSel.centerNorm == Approx (0.36f).margin (1e-5f));
        CHECK (frozenSel.leftNorm   == Approx (0.18f).margin (1e-5f));
        CHECK (frozenSel.rightNorm  == Approx (0.54f).margin (1e-5f));
    }

    // 3. Deterministic New Seed formula & value formatting
    CHECK (MrGranularView::nextDeterministicSeed (1337) == 2779);
    CHECK (MrGranularView::nextDeterministicSeed (9999) >= 1);
    CHECK (MrGranularView::nextDeterministicSeed (9999) <= 9999);
    CHECK (MrGranularView::formatParamValue (gr::pGrainMs, 90.0) == "90 ms");
    CHECK (MrGranularView::formatParamValue (gr::pDensity, 12.0) == "12.0 Hz");
    CHECK (MrGranularView::formatParamValue (gr::pPitch, 0.0) == "0.0 st");
    CHECK (MrGranularView::formatParamValue (gr::pPitch, 5.5) == "+5.5 st");
    CHECK (MrGranularView::formatParamValue (gr::pPitch, -7.0).endsWith ("7.0 st"));
    CHECK (MrGranularView::formatParamValue (gr::pPosition, 35.0) == "35%");
    CHECK (MrGranularView::formatParamValue (gr::pSpread, 45.0) == "45%");
    CHECK (MrGranularView::formatParamValue (gr::pMix, 50.0) == "50%");
    CHECK (MrGranularView::formatParamValue (gr::pSeed, 1337.0) == "1337");

    // 4. DSP boundaries: partial capture, ring wrap, reset, missing capture, silent capture
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrGranular);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
        fx->prepare (48000.0, 256);

        // Missing capture when held before any audio
        fx->setParam (gr::pHold, 1.0f);
        std::vector<float> zL (256, 0.0f), zR (256, 0.0f);
        fx->process (zL.data(), zR.data(), 256, nullptr, nullptr, 120.0);
        auto telMissing = gr::telemetry (*fx);
        CHECK (telMissing.holding);
        CHECK (! telMissing.hasCapture);
        CHECK (telMissing.captureMissing);

        // Release and feed 0.6 s partial capture
        fx->setParam (gr::pHold, 0.0f);
        constexpr int partialN = 28800; // 0.6 s @ 48 kHz
        std::vector<float> pL (partialN), pR (partialN);
        for (int i = 0; i < partialN; ++i)
        {
            const float s = 0.4f * std::sin (2.0f * 3.14159265f * 330.0f * static_cast<float> (i) / 48000.0f);
            pL[static_cast<size_t> (i)] = s;
            pR[static_cast<size_t> (i)] = s;
        }
        for (int pos = 0; pos < partialN; pos += 256)
            fx->process (pL.data() + pos, pR.data() + pos, std::min (256, partialN - pos), nullptr, nullptr, 120.0);
        auto telPartial = gr::telemetry (*fx);
        CHECK (! telPartial.holding);
        CHECK (telPartial.hasCapture);
        CHECK (telPartial.capturedSeconds == Approx (0.6f).margin (0.05f));

        // Feed > 2.5 s to verify ring wrap clamps at 2.0 s
        constexpr int wrapN = 120000;
        std::vector<float> wL (wrapN, 0.25f), wR (wrapN, 0.25f);
        for (int pos = 0; pos < wrapN; pos += 256)
            fx->process (wL.data() + pos, wR.data() + pos, std::min (256, wrapN - pos), nullptr, nullptr, 120.0);
        auto telWrap = gr::telemetry (*fx);
        CHECK (telWrap.hasCapture);
        CHECK (telWrap.capturedSeconds == Approx (2.0f).margin (0.02f));

        // Transport restart clears unheld ring
        fx->reset();
        auto telReset = gr::telemetry (*fx);
        CHECK (! telReset.hasCapture);
        CHECK (telReset.capturedSeconds == Approx (0.0f).margin (1e-4f));

        // Silent capture produces finite zeros and does not NaN
        std::vector<float> sL (4096, 0.0f), sR (4096, 0.0f);
        for (int pos = 0; pos < 4096; pos += 256)
            fx->process (sL.data() + pos, sR.data() + pos, 256, nullptr, nullptr, 120.0);
        for (float v : sL) CHECK (std::isfinite (v));
    }
}

TEST_CASE ("Mr Granular v5.1 first-open layout, interactions, undo, presets, themes and captures", "[ui][mrGranular]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[1].name = "Kick";
    const auto fxId = song.addEffect (1, "mrGranular");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    // 1. FIRST-OPEN INVARIANT BEFORE ANY RESIZE (exact EffectEditor::open sequence)
    MrGranularView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (MrGranularView::defaultWidth, MrGranularView::defaultHeight); // no-op if ctor already set 960x508

    const auto contentArea = view.contentAreaBounds();
    const auto captureCard = view.captureCardBounds();
    const auto holdBounds  = view.holdButtonBounds();
    REQUIRE (contentArea.getY() >= 70); // PluginChrome header is laid out BEFORE any resize!
    REQUIRE (captureCard.getY() >= contentArea.getY());
    REQUIRE (holdBounds.getY() >= captureCard.getY());
    REQUIRE (holdBounds.getY() >= 76);  // ZERO overlap with PluginChrome title/header!
    REQUIRE (holdBounds.getWidth() > 40);
    REQUIRE (holdBounds.getHeight() > 16);

    view.setPreviewTelemetry (makeFixtureTelemetry (false, 1, 2.0f));

    // Capture first-open live screenshot BEFORE any resize or state edits
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRGRANULAR_CAPTURE_DIR", "");
    const bool doCapture = capDirStr.isNotEmpty();
    const std::filesystem::path outDir (capDirStr.toStdString());
    if (doCapture)
    {
        std::filesystem::create_directories (outDir);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "actual-first-open-live.png");
    }

    // 2. Restored instance with Hold on opens cleanly with zero header overlap before any resize
    {
        const auto restoredId = song.addEffect (1, "mrGranular");
        REQUIRE (restoredId != model::invalidId);
        if (auto* re = song.findEffect (restoredId))
        {
            re->params["hold"]     = 1.0f;
            re->params["grainMs"]  = 185.0f;
            re->params["density"]  = 21.0f;
            re->params["pitch"]    = -7.0f;
            re->params["position"] = 64.0f;
            re->params["spread"]   = 72.0f;
            re->params["mix"]      = 75.0f;
            re->params["seed"]     = 2779.0f;
        }
        studio.changed();
        MrGranularView restoredView (studio, restoredId);
        restoredView.setLookAndFeel (&lnf);
        restoredView.setSize (MrGranularView::defaultWidth, MrGranularView::defaultHeight);
        CHECK (restoredView.contentAreaBounds().getY() >= 70);
        CHECK (restoredView.captureCardBounds().getY() >= restoredView.contentAreaBounds().getY());
        CHECK (restoredView.holdButtonBounds().getY() >= 76);
        restoredView.setLookAndFeel (nullptr);
    }

    // 3. New Seed (1337 -> 2779) + single undo/redo
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (1337.0f));
    view.rollNewSeed();
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (2779.0f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (1337.0f));
    studio.redo();
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (2779.0f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (1337.0f));

    // 4. Toggle Hold + undo/redo
    CHECK (paramOrDef (studio, fxId, "hold", 0.0f) == Approx (0.0f));
    view.toggleHold();
    CHECK (paramOrDef (studio, fxId, "hold", 0.0f) == Approx (1.0f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "hold", 0.0f) == Approx (0.0f));

    // 5. Direct numeric editing across all 7 numeric parameters + invalid rejection + undo/redo
    CHECK (view.commitValueText (gr::pGrainMs,  "185 ms"));
    CHECK (paramOrDef (studio, fxId, "grainMs", 90.0f) == Approx (185.0f));
    CHECK (view.commitValueText (gr::pDensity,  "21.5 Hz"));
    CHECK (paramOrDef (studio, fxId, "density", 12.0f) == Approx (21.5f));
    CHECK (view.commitValueText (gr::pPitch,    "-7.5 st"));
    CHECK (paramOrDef (studio, fxId, "pitch", 0.0f) == Approx (-7.5f));
    CHECK (view.commitValueText (gr::pPosition, "64%"));
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (64.0f));
    CHECK (view.commitValueText (gr::pSpread,   "72%"));
    CHECK (paramOrDef (studio, fxId, "spread", 45.0f) == Approx (72.0f));
    CHECK (view.commitValueText (gr::pMix,      "75%"));
    CHECK (paramOrDef (studio, fxId, "mix", 50.0f) == Approx (75.0f));
    CHECK (view.commitValueText (gr::pSeed,     "4242"));
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (4242.0f));

    CHECK (! view.commitValueText (gr::pGrainMs, "not-a-number"));
    CHECK (! view.commitValueText (gr::pSeed, ""));
    CHECK (paramOrDef (studio, fxId, "grainMs", 90.0f) == Approx (185.0f));
    CHECK (paramOrDef (studio, fxId, "seed", 1337.0f) == Approx (4242.0f));

    // Min/max clamping on numeric commit
    CHECK (view.commitValueText (gr::pGrainMs, "5"));
    CHECK (paramOrDef (studio, fxId, "grainMs", 90.0f) == Approx (15.0f));
    CHECK (view.commitValueText (gr::pGrainMs, "999"));
    CHECK (paramOrDef (studio, fxId, "grainMs", 90.0f) == Approx (400.0f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "grainMs", 90.0f) == Approx (15.0f));

    // 6. Waveform direct drag (Position + Shift-drag Spread + Escape cancel + undo)
    CHECK (view.commitValueText (gr::pPosition, "35"));
    CHECK (view.commitValueText (gr::pSpread, "45"));
    view.beginWaveDrag (false);
    REQUIRE (view.isWaveDragging());
    view.updateWaveDrag (0.36f); // 1 - 0.36 = 0.64 -> 64%
    view.endWaveDrag (false);
    CHECK (! view.isWaveDragging());
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (64.0f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (35.0f));

    // Shift-drag adjusts Spread around center (center=0.65, normX=0.83 -> |0.18|*400 = 72%)
    view.beginWaveDrag (true);
    REQUIRE (view.isWaveDragging());
    view.updateWaveDrag (0.83f);
    view.endWaveDrag (false);
    CHECK (paramOrDef (studio, fxId, "spread", 45.0f) == Approx (72.0f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "spread", 45.0f) == Approx (45.0f));

    // Escape cancellation restores starting value
    view.beginWaveDrag (false);
    view.updateWaveDrag (0.10f);
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (90.0f));
    view.endWaveDrag (true);
    CHECK (! view.isWaveDragging());
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (35.0f));

    // Waveform drag disabled when capture is empty, while numeric editing still works
    view.setPreviewTelemetry (makeFixtureTelemetry (false, 0, 0.0f));
    view.beginWaveDrag (false);
    CHECK (! view.isWaveDragging());
    view.updateWaveDrag (0.10f);
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (35.0f));
    CHECK (view.commitValueText (gr::pPosition, "52"));
    CHECK (paramOrDef (studio, fxId, "position", 35.0f) == Approx (52.0f));

    // 7. Controls drawer & A/B compare
    CHECK (view.controlsDrawerParamCount() == 8);
    CHECK (! view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK (! view.isControlsDrawerOpen());

    CHECK (view.activeBankIndex() == 0);
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (view.commitValueText (gr::pMix, "88"));
    CHECK (paramOrDef (studio, fxId, "mix", 50.0f) == Approx (88.0f));
    view.selectBank (0);
    CHECK (view.activeBankIndex() == 0);
    CHECK (paramOrDef (studio, fxId, "mix", 50.0f) == Approx (75.0f));
    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (paramOrDef (studio, fxId, "mix", 50.0f) == Approx (75.0f));
    view.selectBank (0);

    // 8. Scaling & all built-in Looks leave parameters untouched and keep layout intact
    view.setPreviewTelemetry (makeFixtureTelemetry (false, 1, 2.0f));
    const float mixBefore = paramOrDef (studio, fxId, "mix", 50.0f);
    const std::array<std::pair<int, int>, 6> testSizes {{
        { 540, 320 }, { 720, 381 }, { 960, 508 }, { 1200, 635 }, { 1440, 762 }, { 1920, 1016 }
    }};
    for (const auto& [w, h] : testSizes)
    {
        view.setSize (w, h);
        CHECK (view.captureCardBounds().getY() >= view.contentAreaBounds().getY());
        CHECK (view.holdButtonBounds().getY() >= view.captureCardBounds().getY());
        CHECK (paramOrDef (studio, fxId, "mix", 50.0f) == Approx (mixBefore));
    }
    view.setSize (MrGranularView::defaultWidth, MrGranularView::defaultHeight);

    const auto& looks = factoryLooks();
    REQUIRE (looks.size() >= 14u);
    for (const auto& look : looks)
    {
        applyLook (look.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        CHECK (paramOrDef (studio, fxId, "mix", 50.0f) == Approx (mixBefore));
    }

    // 9. Contract export, audio determinism & full visual QA screenshot matrix
    if (doCapture)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrGranular);
        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=mrGranular\n";
            auto fx = dsp::createEffect (dsp::EffectType::mrGranular);
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0) << "|" << (specs[i].toggle ? 1 : 0) << "\n";
            }
            const auto& presets = dsp::builtInPresets (dsp::EffectType::mrGranular);
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::mrGranular, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals) cf << "|" << v;
                cf << "\n";
            }
        }

        const auto audio = renderGranularHeldExport (48000.0);
        {
            std::ofstream af (outDir / "audio_mrgranular.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (audio.data()),
                      static_cast<std::streamsize> (audio.size() * sizeof (float)));
        }

        // Panel 2 Target Match: Frozen capture (Dusk Rose)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setSize (960, 508);
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->bypassed = false;
            e->params["hold"]     = 1.0f;
            e->params["grainMs"]  = 185.0f;
            e->params["density"]  = 21.0f;
            e->params["pitch"]    = -7.0f;
            e->params["position"] = 64.0f;
            e->params["spread"]   = 72.0f;
            e->params["mix"]      = 75.0f;
            e->params["seed"]     = 2779.0f;
        }
        studio.changed();
        view.setPreviewTelemetry (makeFixtureTelemetry (true, 4, 2.0f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "actual-frozen.png");

        // Extra QA 1: Compact 540x320
        view.setSize (540, 320);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-compact-540x320.png");
        view.setSize (960, 508);

        // Extra QA 2: Capture missing (Hold on, empty buffer)
        view.setPreviewTelemetry (makeFixtureTelemetry (true, 0, 0.0f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-missing-capture.png");

        // Extra QA 3: Waiting for input (Live, empty buffer)
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["hold"]     = 0.0f;
            e->params["grainMs"]  = 90.0f;
            e->params["density"]  = 12.0f;
            e->params["pitch"]    = 0.0f;
            e->params["position"] = 35.0f;
            e->params["spread"]   = 45.0f;
            e->params["mix"]      = 50.0f;
            e->params["seed"]     = 1337.0f;
        }
        studio.changed();
        view.setPreviewTelemetry (makeFixtureTelemetry (false, 0, 0.0f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-waiting-empty.png");

        // Extra QA 4: Partial capture (0.6 s)
        view.setPreviewTelemetry (makeFixtureTelemetry (false, 2, 0.6f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-partial-capture.png");

        // Extra QA 5: Bypassed state
        if (auto* e = studio.project().findEffect (fxId))
            e->bypassed = true;
        studio.changed();
        view.setPreviewTelemetry (makeFixtureTelemetry (false, 0, 2.0f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-bypassed.png");
        if (auto* e = studio.project().findEffect (fxId))
            e->bypassed = false;
        studio.changed();

        // Extra QA 6: Paper Atelier light theme
        applyLook ("paper-atelier");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setPreviewTelemetry (makeFixtureTelemetry (false, 3, 2.0f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-paper-atelier-light.png");

        // Extra QA 7: High Contrast theme
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        if (auto* e = studio.project().findEffect (fxId))
            e->params["hold"] = 1.0f;
        studio.changed();
        view.setPreviewTelemetry (makeFixtureTelemetry (true, 4, 2.0f));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-high-contrast.png");
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
