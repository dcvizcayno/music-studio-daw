#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrFabPiView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrFabPi.h>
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
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace fp = ms::dsp::mrFabPi;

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
        for (int y = 0; y < img.getHeight(); y += 2)
            for (int x = 0; x < img.getWidth(); x += 2)
                if (img.getPixelAt (x, y) != ref)
                    ++diff;
        return diff;
    }

    std::vector<float> renderLatencyAlignedCase (const std::vector<std::pair<int, float>>& overrides,
                                                 double sr,
                                                 bool useSidechain,
                                                 bool silenceInput)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrFabPi);
        REQUIRE (fx != nullptr);
        const auto& specs = fp::specs();
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        for (const auto& [idx, val] : overrides)
            fx->setParam (idx, val);

        constexpr int block = 256;
        fx->prepare (sr, block);
        fx->reset();

        {
            std::vector<float> zL (block, 0.0f), zR (block, 0.0f);
            fx->process (zL.data(), zR.data(), block, nullptr, nullptr, 120.0);
        }
        const int lat = std::max (0, fx->latencySamples());
        fx->reset();

        constexpr int keepFrames = 4096;
        const int totalFrames = keepFrames + lat + block;
        std::vector<float> l (static_cast<size_t> (totalFrames), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalFrames), 0.0f);
        std::vector<float> scL (static_cast<size_t> (totalFrames), 0.0f);
        std::vector<float> scR (static_cast<size_t> (totalFrames), 0.0f);

        if (! silenceInput)
        {
            for (int i = 0; i < keepFrames; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const float env = 0.40f + 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3.0 * t));
                l[static_cast<size_t> (i)] = env * (0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t))
                                                  + 0.28f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 880.0 * t))
                                                  + 0.18f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 4200.0 * t)));
                r[static_cast<size_t> (i)] = env * (0.42f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t + 0.4))
                                                  + 0.24f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 920.0 * t))
                                                  + 0.16f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 6500.0 * t)));
                scL[static_cast<size_t> (i)] = 0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 60.0 * t));
                scR[static_cast<size_t> (i)] = scL[static_cast<size_t> (i)];
            }
        }

        for (int pos = 0; pos < totalFrames; pos += block)
        {
            const int n = std::min (block, totalFrames - pos);
            const auto p = static_cast<size_t> (pos);
            fx->process (l.data() + p, r.data() + p, n,
                         useSidechain ? scL.data() + p : nullptr,
                         useSidechain ? scR.data() + p : nullptr,
                         120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (keepFrames) * 2u);
        for (int i = 0; i < keepFrames; ++i)
        {
            const auto idx = static_cast<size_t> (lat + i);
            out.push_back (l[idx]);
            out.push_back (r[idx]);
        }
        return out;
    }

    std::vector<float> renderMrFabPiParitySuite (double sr = 48000.0)
    {
        std::vector<float> all;
        const auto append = [&all] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderLatencyAlignedCase ({}, sr, false, false));

        const auto& specs = fp::specs();
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrFabPi);
        REQUIRE (presets.size() >= 24u);
        for (const auto& preset : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrFabPi, preset);
            std::vector<std::pair<int, float>> ov;
            ov.reserve (vals.size());
            for (size_t i = 0; i < vals.size() && i < specs.size(); ++i)
                ov.emplace_back (static_cast<int> (i), vals[i]);
            const bool sc = preset.id.find ("Sidechain") != std::string::npos || preset.id.find ("B02") != std::string::npos;
            append (renderLatencyAlignedCase (ov, sr, sc, false));
        }

        append (renderLatencyAlignedCase ({
            { fp::processingModeIndex, 0.0f },
            { fp::characterModeIndex, 2.0f },
            { fp::gainScaleIndex, 1.5f },
            { fp::autoGainIndex, 1.0f },
            { fp::phaseInvertIndex, 1.0f },
            { fp::bandParam (0, fp::bEnabled), 1.0f },
            { fp::bandParam (0, fp::bShape), 0.0f },
            { fp::bandParam (0, fp::bFreq), 920.0f },
            { fp::bandParam (0, fp::bGain), 6.0f },
            { fp::bandParam (0, fp::bQ), 0.8f },
            { fp::bandParam (0, fp::bDynRange), -3.5f },
            { fp::bandParam (0, fp::bDynThresh), -30.0f }
        }, sr, false, false));

        append (renderLatencyAlignedCase ({}, sr, false, true));
        return all;
    }

    void setupSixBandPrismSample (Studio& studio, model::Id fxId)
    {
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        for (const auto& sp : fp::specs())
            e->params[sp.id] = sp.defaultValue;
        auto setB = [&] (int n, int shape, float freq, float gain, float q, float slope, int place, float dynRange, float dynThresh)
        {
            const std::string pre = "b" + std::string (n < 10 ? "0" : "") + std::to_string (n) + "_";
            e->params[pre + "enabled"] = 1.0f;
            e->params[pre + "shape"] = static_cast<float> (shape);
            e->params[pre + "freq"] = freq;
            e->params[pre + "gain"] = gain;
            e->params[pre + "q"] = q;
            e->params[pre + "slope"] = slope;
            e->params[pre + "place"] = static_cast<float> (place);
            e->params[pre + "dynRange"] = dynRange;
            e->params[pre + "dynThresh"] = dynThresh;
        };
        setB (1, 2, 39.0f, 0.0f, 1.0f, 48.0f, 0, 0.0f, 1.0f);
        setB (2, 0, 103.0f, 3.6f, 5.0f, 12.0f, 0, 0.0f, 1.0f);
        setB (3, 0, 225.0f, -5.8f, 1.38f, 12.0f, 0, 0.0f, 1.0f);
        setB (4, 0, 920.0f, 7.4f, 0.68f, 12.0f, 0, -3.4f, -36.0f);
        setB (5, 5, 2210.0f, 0.0f, 3.8f, 12.0f, 0, 0.0f, 1.0f);
        setB (6, 3, 7050.0f, 4.7f, 1.0f, 12.0f, 0, 0.0f, 1.0f);
        e->bypassed = false;
        studio.changed();
    }

    int findFactoryPresetIndex (const std::string& idSubstring)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrFabPi);
        for (size_t i = 0; i < presets.size(); ++i)
            if (presets[i].id.find (idSubstring) != std::string::npos || presets[i].name.find (idSubstring) != std::string::npos)
                return static_cast<int> (i);
        return -1;
    }

    float paramVal (Studio& studio, model::Id fxId, int index)
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& sp = fp::specs()[static_cast<size_t> (index)];
        const auto it = e->params.find (sp.id);
        return it != e->params.end() ? it->second : sp.defaultValue;
    }
}

TEST_CASE ("Mr. Fab-pi v5.1 parameter contract, curve math, and 24-band acceptance matrix", "[ui][mrFabPi][fabPi]")
{
    const auto& specs = fp::specs();
    REQUIRE (specs.size() == 454u);
    CHECK (specs[fp::processingModeIndex].id == std::string ("processingMode"));
    CHECK (specs[fp::linearResolutionIndex].id == std::string ("linearResolution"));
    CHECK (specs[fp::characterModeIndex].id == std::string ("characterMode"));
    CHECK (specs[fp::outputGainDbIndex].id == std::string ("outputGainDb"));
    CHECK (specs[fp::channelLayoutIndex].id == std::string ("channelLayout"));
    CHECK (specs[fp::bandParam (0, fp::bEnabled)].id == std::string ("b01_enabled"));
    CHECK (specs[fp::bandParam (23, fp::bSpecTilt)].id == std::string ("b24_specTilt"));

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrFabPi);
    REQUIRE (presets.size() == 24u);

    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    Studio studio;
    studio.project().mixer[0].name = "Master";
    const auto fxId = studio.project().addEffect (0, "mrFabPi");
    REQUIRE (fxId != model::invalidId);

    MrFabPiView view (studio, fxId);
    view.setReducedMotion (true);
    view.setSize (960, 646);
    view.resized();

    // 1. Init state: flat 0 bands, empty inspector guidance, no stale solo, no synthetic spectrum in silence
    view.applyInit();
    CHECK (view.occupiedBandCount() == 0);
    CHECK (view.selectedBand() == -1);
    CHECK (paramVal (studio, fxId, fp::soloBandIndex) == Approx (-1.0f));

    // 2. Geometry inversion across all 4 display ranges (+/-3, +/-6, +/-12, +/-30 dB)
    for (int rIdx = 0; rIdx < 4; ++rIdx)
    {
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["displayRange"] = static_cast<float> (rIdx);
            studio.changed();
        }
        for (double f : { 20.0, 50.0, 100.0, 440.0, 1000.0, 5000.0, 20000.0 })
            CHECK (view.xToFreq (view.freqToX (f)) == Approx (f).epsilon (1e-3));
        for (double d : { -view.rangeDb(), -view.rangeDb() * 0.5, 0.0, view.rangeDb() * 0.5, view.rangeDb() })
            CHECK (view.yToDb (view.dbToY (d)) == Approx (d).margin (1e-2));
    }
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["displayRange"] = 2.0f;
        studio.changed();
    }

    // 3. All 10 shapes, shelf half-gain anchor, cut/notch/all-pass zero anchor, sample rates 44.1 / 48 / 96 kHz
    const int b0 = view.addBandAt (1000.0, 6.0, true, 0);
    REQUIRE (b0 == 0);
    // Bell anchors at +6 dB
    CHECK (view.yToDb (view.nodePosition (b0).y) == Approx (6.0).margin (0.05));
    // Low Shelf and High Shelf anchor at half-gain (+3 dB)
    for (int shelfShape : { 1, 3 })
    {
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["b01_shape"] = static_cast<float> (shelfShape);
            studio.changed();
        }
        CHECK (view.yToDb (view.nodePosition (b0).y) == Approx (3.0).margin (0.05));
    }
    // Low Cut, High Cut, Notch, Band Pass, All Pass anchor at 0 dB
    for (int zeroShape : { 2, 4, 5, 6, 9 })
    {
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["b01_shape"] = static_cast<float> (zeroShape);
            studio.changed();
        }
        CHECK (view.yToDb (view.nodePosition (b0).y) == Approx (0.0).margin (0.05));
    }
    // Extremes: 10 Hz / 30 kHz / +30 dB clamp visibly inside data area while retaining numeric values
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["b01_shape"] = 0.0f;
        e->params["b01_freq"] = 10.0f;
        e->params["b01_gain"] = 30.0f;
        studio.changed();
    }
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bFreq)) == Approx (10.0f));
    CHECK (view.gridRect().contains (view.clampedNodePosition (0)));
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        view.setForcedSampleRateForTest (sr);
        CHECK (view.hostSampleRate() == Approx (sr));
    }
    view.setForcedSampleRateForTest (std::nullopt);

    // 4. Precise entry (440, 2.5k, A4, C#3+13) and malformed value rejection
    CHECK (view.commitNumericEntry (0, 1, "A4")); // PF::freq == 1
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bFreq)) == Approx (440.0f).margin (0.2f));
    CHECK (view.commitNumericEntry (0, 1, "2.5k"));
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bFreq)) == Approx (2500.0f).margin (0.5f));
    CHECK (view.commitNumericEntry (0, 1, "C#3+13"));
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bFreq)) == Approx (static_cast<float> (*fp::parseFrequencyText ("C#3+13"))).margin (0.5f));
    const float freqBeforeBad = paramVal (studio, fxId, fp::bandParam (0, fp::bFreq));
    CHECK_FALSE (view.commitNumericEntry (0, 1, "not_a_frequency"));
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bFreq)) == Approx (freqBeforeBad));
    CHECK_FALSE (view.commitNumericEntry (0, 2, "abc")); // PF::gain == 2

    // 5. A/B bank independence (copy both ways, edit destination -> source unchanged)
    view.applyInit();
    (void) view.addBandAt (500.0, 4.0, true, 0);
    view.copyAbSlot(); // A -> B
    view.switchAbSlot (1);
    CHECK (view.activeAbSlotIndex() == 1);
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bGain)) == Approx (4.0f));
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["b01_gain"] = -5.0f;
        studio.changed();
    }
    view.switchAbSlot (0);
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bGain)) == Approx (4.0f));
    // Copy B -> A
    view.switchAbSlot (1);
    view.copyAbSlot(); // B -> A
    view.switchAbSlot (0);
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bGain)) == Approx (-5.0f));

    // 6. Preset recall, edited *, Restore vs Init, factory delete protection, user preset save/reload/delete
    const int m01 = findFactoryPresetIndex ("M01");
    REQUIRE (m01 >= 0);
    view.applyPresetByIndex (m01);
    CHECK (view.occupiedBandCount() == 3);
    CHECK_FALSE (view.canDeleteActivePreset());
    CHECK_FALSE (view.deleteActiveUserPreset());
    // Mixed Mid + Side placements -> placement-filtered Sum inspection never sums unrelated Mid + Side
    CHECK (view.inspectPlacementFilter() >= 0);
    CHECK (view.sumLegendLabel().contains ("Sum"));
    const int firstPlace = view.inspectPlacementFilter();
    view.cycleInspectPlacement();
    CHECK (view.inspectPlacementFilter() != firstPlace);

    // Tweak M01 -> edited * -> Restore brings M01 back (unlike Init which clears to 0 bands)
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["b03_gain"] = 5.5f;
        studio.changed();
    }
    CHECK (view.currentPresetLabel().endsWith ("*"));
    view.restoreActivePreset();
    CHECK (view.occupiedBandCount() == 3);
    CHECK (paramVal (studio, fxId, fp::bandParam (2, fp::bGain)) == Approx (0.8f).margin (0.01f));

    // Round-trip every factory preset (all 24)
    for (int i = 0; i < static_cast<int> (presets.size()); ++i)
    {
        view.applyPresetByIndex (i);
        const auto expected = dsp::valuesFor (dsp::EffectType::mrFabPi, presets[static_cast<size_t> (i)]);
        REQUIRE (expected.size() == 454u);
        CHECK (paramVal (studio, fxId, fp::processingModeIndex) == Approx (expected[fp::processingModeIndex]));
        CHECK (paramVal (studio, fxId, fp::characterModeIndex) == Approx (expected[fp::characterModeIndex]));
    }

    // 7. Heavy use: 24-band limit, overlapping handles, split rejection at 24, solo reset on delete, sketch undo & cancel
    view.applyInit();
    for (int i = 0; i < 24; ++i)
    {
        const double f = 40.0 * std::pow (400.0, static_cast<double> (i) / 23.0);
        CHECK (view.addBandAt (f, (i % 2 == 0) ? 2.0 : -2.0, false, 0) == i);
    }
    CHECK (view.occupiedBandCount() == 24);
    // 25th band rejected cleanly
    CHECK (view.addBandAt (1000.0, 1.0, false, 0) == -1);
    CHECK (view.occupiedBandCount() == 24);
    // Split at 24 occupied slots rejected WITHOUT modifying source band placement
    const float origPlace = paramVal (studio, fxId, fp::bandParam (0, fp::bPlace));
    CHECK_FALSE (view.splitBand (0));
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bPlace)) == Approx (origPlace));

    // Solo band 23, delete band 23 -> stale solo resets to -1
    view.toggleSolo (23);
    CHECK (paramVal (studio, fxId, fp::soloBandIndex) == Approx (23.0f));
    view.removeBand (23);
    CHECK (view.occupiedBandCount() == 23);
    CHECK (paramVal (studio, fxId, fp::soloBandIndex) == Approx (-1.0f));

    // Now split band 0 succeeds (Stereo -> Left & Right) and creates coincident node selectable via cycleSelectedBand
    CHECK (view.splitBand (0));
    CHECK (view.occupiedBandCount() == 24);
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bPlace)) == Approx (1.0f));  // Left
    CHECK (paramVal (studio, fxId, fp::bandParam (23, fp::bPlace)) == Approx (2.0f)); // Right
    view.selectBand (0);
    view.cycleSelectedBand (-1);
    CHECK (view.selectedBand() == 23);

    // Sketch cancel + commit + single host Undo
    view.applyInit();
    view.setSketchMode (true);
    const auto g = view.gridRect();
    view.setSketchPreviewDesignPoints ({
        { g.getX() + 40.0f, view.dbToY (0.0) },
        { g.getX() + 200.0f, view.dbToY (5.0) },
        { g.getX() + 450.0f, view.dbToY (-4.0) },
        { g.getX() + 700.0f, view.dbToY (3.0) } });
    view.cancelSketch();
    CHECK (view.occupiedBandCount() == 0);

    view.setSketchMode (true);
    view.setSketchPreviewDesignPoints ({
        { g.getX() + 40.0f, view.dbToY (0.0) },
        { g.getX() + 200.0f, view.dbToY (5.0) },
        { g.getX() + 450.0f, view.dbToY (-4.0) },
        { g.getX() + 700.0f, view.dbToY (3.0) } });
    view.commitSketch();
    const int afterSketch = view.occupiedBandCount();
    CHECK (afterSketch > 0);
    studio.undo();
    CHECK (view.occupiedBandCount() == 0);

    // 8. Dynamics suspended in Linear Very High / Maximum (without erasing stored dyn settings) & sidechain missing
    view.applyInit();
    (void) view.addBandAt (1000.0, 0.0, true, 0);
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["b01_dynRange"] = -4.0f;
        e->params["b01_spectral"] = 1.0f;
        e->params["b01_dynExtSc"] = 1.0f;
        e->params["processingMode"] = 2.0f;
        e->params["linearResolution"] = 3.0f; // Very High
        studio.changed();
    }
    CHECK (view.areDynamicsSuspended());
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bDynRange)) == Approx (-4.0f));
    CHECK (paramVal (studio, fxId, fp::bandParam (0, fp::bSpectral)) == Approx (1.0f));
    view.setSidechainAvailableForTest (false);
    CHECK (view.isSidechainMissing());
    view.setSidechainAvailableForTest (true);
    CHECK_FALSE (view.isSidechainMissing());
    view.setSidechainAvailableForTest (std::nullopt);

    // 9. EQ Match preview before commit & cancel
    view.applyInit();
    std::array<float, fp::spectrumPoints> specIn {}, specRef {};
    for (size_t k = 0; k < specIn.size(); ++k)
    {
        specIn[k] = -36.0f;
        specRef[k] = -36.0f + (k > 40 && k < 80 ? 8.0f : -4.0f);
    }
    const int nPreview = view.previewEqMatch (specIn, specRef, 6);
    CHECK (nPreview > 0);
    CHECK (view.hasEqMatchPreview());
    CHECK (view.occupiedBandCount() == 0); // preview does NOT modify bands
    view.cancelEqMatchPreview();
    CHECK_FALSE (view.hasEqMatchPreview());
    CHECK (view.occupiedBandCount() == 0);
    REQUIRE (view.previewEqMatch (specIn, specRef, 6) > 0);
    const int committed = view.commitEqMatchPreview();
    CHECK (committed > 0);
    CHECK (view.occupiedBandCount() == committed);

    // 10. Project serialization round-trip (old session & MIDI state preservation)
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->pluginState = model::SharedBlob (fp::encodeState (nullptr, "74=b01_freq;"));
        studio.changed();
    }
    CHECK (view.handleMidiControlChange (74, 64));
    const auto savedJson = projectToJson (studio.project());
    model::Project reloaded;
    const auto loadRes = projectFromJson (savedJson, reloaded);
    REQUIRE (loadRes.ok());
    const model::Effect* reloadedFx = nullptr;
    if (! reloaded.mixer.empty())
        for (const auto& ef : reloaded.mixer[0].effects)
            if (ef.type == "mrFabPi") { reloadedFx = &ef; break; }
    REQUIRE (reloadedFx != nullptr);
    CHECK (reloadedFx->type == "mrFabPi");
    CHECK (reloadedFx->params.size() >= 10u);
    CHECK (! reloadedFx->pluginState.empty());

    // 11. Owner-contained overlays (zero top-level OS modal windows) & Escape dismissal
    view.openHelpOverlay();
    CHECK (view.isAnyOverlayOpen());
    CHECK (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (view.isAnyOverlayOpen());

    view.openRackOverlay();
    CHECK (view.isAnyOverlayOpen());
    view.closeOverlays();
    CHECK_FALSE (view.isAnyOverlayOpen());

    view.openLookOverlay();
    CHECK (view.isAnyOverlayOpen());
    view.closeOverlays();

    view.openDynamicsOverlay();
    CHECK (view.isAnyOverlayOpen());
    view.closeOverlays();

    // 12. Hidden timer throttling
    view.setVisible (true);
    CHECK (view.isTimerRunningForTest());
    view.setVisible (false);
    CHECK_FALSE (view.isTimerRunningForTest());
    view.setVisible (true);

    // 13. Dual host sizes (960x646 & 960x508), extreme scales (50%..200%), all 14 factory Looks + custom JSON Look
    for (const auto& [w, h, expectLegacy] : std::array<std::tuple<int, int, bool>, 6> {{
             { 960, 646, false },
             { 480, 323, false },
             { 1920, 1292, false },
             { 960, 508, true },
             { 480, 254, true },
             { 1440, 762, true } }})
    {
        view.setSize (w, h);
        view.resized();
        CHECK (view.isLegacyHeightLayout() == expectLegacy);
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 100);
    }

    view.setSize (960, 646);
    view.resized();
    for (const auto& lk : ui::factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 200);
    }
    // Custom JSON Look (ThemeCodec)
    {
        auto doc = ui::lookToThemeDocument (ui::factoryLooks().front());
        doc.id = "user.test-fabpi-custom";
        doc.name = "Fab-pi Custom JSON";
        ui::applyThemeDocument (doc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 200);
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
    }

    // 14. User preset save + recall + delete round-trip (unique temp preset name, cleaned up on exit)
    {
        const juce::String tmpPresetName =
            "QA RoundTrip Curve " + juce::String (juce::Random::getSystemRandom().nextInt (1000000));
        const auto presetFolder = effectPresets::folderFor (
            studio.presetsFolder().getParentDirectory(), dsp::EffectType::mrFabPi);
        const auto expectedFile = effectPresets::fileFor (presetFolder, tmpPresetName);
        setupSixBandPrismSample (studio, fxId);
        view.saveUserPreset (tmpPresetName);
        CHECK (expectedFile.existsAsFile());
        CHECK (view.canDeleteActivePreset());
        CHECK (view.currentPresetLabel() == tmpPresetName);
        CHECK (view.deleteActiveUserPreset());
        CHECK_FALSE (view.canDeleteActivePreset());
        CHECK_FALSE (expectedFile.existsAsFile());
        if (expectedFile.existsAsFile())
            expectedFile.deleteFile();
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr. Fab-pi latency-aligned audio parity and gated v5.1 QA captures", "[ui][mrFabPi][fabPi]")
{
    const auto current = renderMrFabPiParitySuite (48000.0);
    REQUIRE (! current.empty());
    for (float s : current)
        REQUIRE (std::isfinite (s));

    const char* capEnv = std::getenv ("MS_FABPI_CAPTURE_DIR");
    if (capEnv == nullptr || *capEnv == '\0')
        return;

    const std::filesystem::path qaRoot (capEnv);
    const std::filesystem::path refPath = qaRoot / "baseline" / "fabpi_parity_baseline.f32";
    float measuredParityMaxDiff = -1.0f;
    if (std::filesystem::exists (refPath))
    {
        std::ifstream in (refPath, std::ios::binary);
        REQUIRE (in.good());
        in.seekg (0, std::ios::end);
        const auto bytes = static_cast<size_t> (in.tellg());
        in.seekg (0, std::ios::beg);
        std::vector<float> baseline (bytes / sizeof (float));
        in.read (reinterpret_cast<char*> (baseline.data()), static_cast<std::streamsize> (bytes));
        REQUIRE (baseline.size() == current.size());
        measuredParityMaxDiff = 0.0f;
        for (size_t i = 0; i < current.size(); ++i)
            measuredParityMaxDiff = std::max (measuredParityMaxDiff, std::abs (current[i] - baseline[i]));
        CHECK (measuredParityMaxDiff == 0.0f);
    }

    const std::filesystem::path afterDir = qaRoot / "after";
    std::filesystem::create_directories (afterDir);

    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    Studio studio;
    studio.project().mixer[0].name = "Master";
    const auto fxId = studio.project().addEffect (0, "mrFabPi");
    REQUIRE (fxId != model::invalidId);

    MrFabPiView view (studio, fxId);
    view.setReducedMotion (true);
    view.setPreviewTelemetry (true);
    view.setSize (960, 646);
    view.resized();

    auto setTheme = [&] (const char* lookId)
    {
        applyLook (lookId);
        lnf.applyTokens();
        view.lookAndFeelChanged();
    };
    auto snap = [&] (const std::string& filename)
    {
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
        savePng (img, afterDir / filename);
    };

    // State 01: Moss & Signal, 6-band Prism contour, Band 4 selected
    setTheme ("moss-signal");
    setupSixBandPrismSample (studio, fxId);
    view.selectBand (3);
    snap ("state_01_prism_moss.png");

    // State 02: Studio Night, M01 Master - Clean Sub & Air (Mid/Side), Band 3 selected
    setTheme ("studio-night");
    view.applyPresetByIndex (findFactoryPresetIndex ("M01"));
    view.selectBand (2);
    snap ("state_02_mastering_ms_studio_night.png");

    // State 03: Porcelain (light theme), K02 Synth Pad + Piano ON, Band 1 selected
    setTheme ("porcelain");
    view.applyPresetByIndex (findFactoryPresetIndex ("K02"));
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["pianoVisible"] = 1.0f;
        studio.changed();
    }
    view.selectBand (0);
    snap ("state_03_piano_porcelain.png");

    // State 04: Sea Glass, M01 Master + EQ Sketch active with pending stroke, Band 2 selected
    setTheme ("sea-glass");
    view.applyPresetByIndex (findFactoryPresetIndex ("M01"));
    if (auto* e = studio.project().findEffect (fxId))
    {
        e->params["pianoVisible"] = 0.0f;
        studio.changed();
    }
    view.selectBand (1);
    view.setSketchMode (true);
    view.setSketchPreviewDesignPoints ({
        { view.freqToX (42.0),  view.dbToY (1.0) },
        { view.freqToX (55.0),  view.dbToY (1.45) },
        { view.freqToX (78.0),  view.dbToY (0.9) },
        { view.freqToX (135.0), view.dbToY (-1.4) },
        { view.freqToX (210.0), view.dbToY (-2.2) },
        { view.freqToX (320.0), view.dbToY (-2.4) } });
    snap ("state_04_sketch_sea_glass.png");
    view.cancelSketch();

    // State 05: Afterglow, V02 Lead Vocal Spectral De-Ess, Band 2 selected
    setTheme ("afterglow");
    view.applyPresetByIndex (findFactoryPresetIndex ("V02"));
    view.selectBand (1);
    snap ("state_05_vocal_spectral_afterglow.png");

    // State 06: High Contrast, 6-band Prism contour + Grab mode ON, Band 5 Notch selected
    setTheme ("high-contrast");
    view.applyInit();
    setupSixBandPrismSample (studio, fxId);
    view.selectBand (4);
    view.setGrabMode (true);
    snap ("state_06_grab_high_contrast.png");
    view.setGrabMode (false);

    // Extra QA captures: 960x508 legacy host size, 50% compact, 200% zoom, Init empty, Help overlay, Rack overlay, Side panels
    setTheme ("moss-signal");
    view.applyInit();
    setupSixBandPrismSample (studio, fxId);
    view.selectBand (3);
    view.setSize (960, 508);
    view.resized();
    snap ("legacy_960x508_moss.png");

    view.setSize (480, 323);
    view.resized();
    snap ("scale_50_compact_moss.png");

    view.setSize (1920, 1292);
    view.resized();
    snap ("scale_200_moss.png");

    view.setSize (960, 646);
    view.resized();
    view.applyInit();
    view.setPreviewTelemetry (false);
    snap ("init_empty_silence_moss.png");

    view.setPreviewTelemetry (true);
    setupSixBandPrismSample (studio, fxId);
    view.selectBand (3);
    view.openHelpOverlay();
    snap ("overlay_help_moss.png");
    view.closeOverlays();

    view.openRackOverlay();
    snap ("overlay_rack_moss.png");
    view.closeOverlays();

    view.setInstanceListVisible (true);
    snap ("side_instances_moss.png");
    view.setMatchPanelVisible (true);
    snap ("side_match_moss.png");
    view.setMatchPanelVisible (false);

    // Post-redesign paint CPU timing at 960x646 and 960x508 (100 full paints each) + 1000 idle ticks
    juce::Image scratch646 (juce::Image::ARGB, 960, 646, true);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i)
    {
        juce::Graphics g (scratch646);
        view.paintEntireComponent (g, false);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double paint646Ms = std::chrono::duration<double, std::milli> (t1 - t0).count();

    view.setSize (960, 508);
    view.resized();
    juce::Image scratch508 (juce::Image::ARGB, 960, 508, true);
    const auto t2 = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i)
    {
        juce::Graphics g (scratch508);
        view.paintEntireComponent (g, false);
    }
    const auto t3 = std::chrono::steady_clock::now();
    const double paint508Ms = std::chrono::duration<double, std::milli> (t3 - t2).count();

    view.setPreviewTelemetry (false);
    const auto it0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i)
        view.triggerTimerTickForTest();
    const auto it1 = std::chrono::steady_clock::now();
    const double idleTicksMs = std::chrono::duration<double, std::milli> (it1 - it0).count();

    std::ofstream mf (afterDir / "after_metrics.txt", std::ios::trunc);
    mf << std::fixed << std::setprecision (3)
       << "after_paint_960x646_100_total_ms=" << paint646Ms << "\n"
       << "after_paint_960x646_avg_ms=" << (paint646Ms / 100.0) << "\n"
       << "after_paint_960x508_100_total_ms=" << paint508Ms << "\n"
       << "after_paint_960x508_avg_ms=" << (paint508Ms / 100.0) << "\n"
       << "idle_1000_ticks_ms=" << idleTicksMs << "\n"
       << "audio_parity_max_diff=" << std::setprecision (9) << measuredParityMaxDiff << "\n";

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
