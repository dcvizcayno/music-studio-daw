#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrPoorManTecView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrPoorManTec.h>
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

    std::vector<float> renderPoorManTecDeterministic (const std::array<float, 8>& p, double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrPoorManTec);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800; // 100 ms
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            l[static_cast<size_t> (i)] = static_cast<float> (
                0.10 * std::sin (2.0 * std::numbers::pi * 55.0 * t)
              + 0.08 * std::sin (2.0 * std::numbers::pi * 125.0 * t)
              + 0.06 * std::sin (2.0 * std::numbers::pi * 1000.0 * t)
              + 0.05 * std::sin (2.0 * std::numbers::pi * 8000.0 * t));
            r[static_cast<size_t> (i)] = static_cast<float> (
                0.09 * std::cos (2.0 * std::numbers::pi * 60.0 * t)
              + 0.07 * std::sin (2.0 * std::numbers::pi * 150.0 * t)
              + 0.05 * std::cos (2.0 * std::numbers::pi * 2400.0 * t)
              + 0.05 * std::sin (2.0 * std::numbers::pi * 10000.0 * t));
        }

        for (int pos = 0; pos < total; pos += 256)
        {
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

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrPoorManTec);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        for (const auto& [k, v] : it->params)
            e->params[k] = v;
        studio.changed();
    }
}

TEST_CASE ("Mr PoorMan Tec v5.1 contract, passive response math, 42 pairs, interactive UI, Looks and captures", "[ui][mrPoorManTec]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrPoorManTecView::loadDefaultScale();
    StudioLookAndFeel lnf;
    applyLook ("high-contrast");
    lnf.applyTokens();

    // 1. Eight-parameter contract in exact storage order
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrPoorManTec);
    REQUIRE (specs.size() == 8u);
    CHECK (specs[0].id == std::string ("lfBoost"));
    CHECK (specs[1].id == std::string ("lfAtten"));
    CHECK (specs[2].id == std::string ("lfHz"));
    CHECK (specs[3].id == std::string ("hfBoost"));
    CHECK (specs[4].id == std::string ("hfAtten"));
    CHECK (specs[5].id == std::string ("hfKHz"));
    CHECK (specs[6].id == std::string ("tpDriveDb"));
    CHECK (specs[7].id == std::string ("outputDb"));

    CHECK (dsp::choiceCount (specs[2]) == 6);
    CHECK (dsp::choiceCount (specs[5]) == 7);
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrPoorManTec);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // Formatting contract: unitless tone dials (never dB), CAL at 0 TP Drive, signed Output dB
    CHECK (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::lfBoostIndex, 4.0) == "4.0");
    CHECK_FALSE (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::lfAttenIndex, 2.0).contains ("dB"));
    CHECK (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::hfBoostIndex, 1.5) == "1.5");
    CHECK_FALSE (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::hfAttenIndex, 0.4).contains ("dB"));
    CHECK (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::tpDriveIndex, 0.0) == "CAL");
    CHECK (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::tpDriveIndex, 3.0) == "+3.0 dB");
    CHECK (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::outputIndex, 0.0) == "0.0 dB");
    CHECK (MrPoorManTecView::formatParamValue (dsp::mrPoorManTec::outputIndex, -1.0) == juce::String::fromUTF8 ("\xE2\x88\x92") + "1.0 dB");

    // 2. Passive EQ pre-amp response model verification
    {
        // Factory CAL: strictly 0 dB across the audio band
        for (const double f : { 20.0, 60.0, 125.0, 1000.0, 10000.0, 18000.0 })
        {
            const auto cal = MrPoorManTecView::evaluatePassiveResponse (f, 48000.0, 0.0f, 0.0f, 3, 0.0f, 0.0f, 4);
            CHECK (cal.sumDb == Approx (0.0).margin (1.0e-5));
            CHECK (cal.boostDb == Approx (0.0).margin (1.0e-5));
            CHECK (cal.attenDb == Approx (0.0).margin (1.0e-5));
        }

        // Drums 60 Hz Pocket at 48 kHz (LF Boost 4.0, LF Atten 2.0 at 60 Hz):
        // Guide reference values: ~+2.39 dB at 20 Hz and ~-0.98 dB at 125 Hz
        const auto at20  = MrPoorManTecView::evaluatePassiveResponse (20.0,  48000.0, 4.0f, 2.0f, 3, 0.0f, 0.0f, 3);
        const auto at125 = MrPoorManTecView::evaluatePassiveResponse (125.0, 48000.0, 4.0f, 2.0f, 3, 0.0f, 0.0f, 3);
        CHECK (at20.sumDb == Approx (2.39).margin (0.05));
        CHECK (at125.sumDb == Approx (-0.98).margin (0.05));
        CHECK (at20.boostDb > 0.0);
        CHECK (at20.attenDb < 0.0);
        CHECK (at20.sumDb == Approx (at20.boostDb + at20.attenDb).margin (1.0e-6));

        // Sample-rate consistency at 44.1, 48, 96 kHz
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const auto hf = MrPoorManTecView::evaluatePassiveResponse (16000.0, sr, 0.0f, 0.0f, 3, 5.0f, 3.0f, 6);
            CHECK (std::isfinite (hf.sumDb));
            CHECK (hf.sumDb == Approx (hf.boostDb + hf.attenDb).margin (1.0e-6));
        }
    }

    // 3. All 42 LF x HF selector pairs & all 10 factory presets execute cleanly
    int pairs = 0;
    for (int lf = 0; lf < 6; ++lf)
        for (int hf = 0; hf < 7; ++hf)
        {
            const auto out = renderPoorManTecDeterministic ({ 3.0f, 1.5f, static_cast<float> (lf),
                                                              2.0f, 1.0f, static_cast<float> (hf),
                                                              1.5f, -1.0f });
            REQUIRE (std::isfinite (out.back()));
            ++pairs;
        }
    CHECK (pairs == 42);

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrPoorManTec);
    REQUIRE (presets.size() == 10u);
    for (const auto& p : presets)
    {
        const auto vals = dsp::valuesFor (dsp::EffectType::mrPoorManTec, p);
        REQUIRE (vals.size() == 8u);
        std::array<float, 8> arr {};
        for (size_t i = 0; i < 8u; ++i)
            arr[i] = vals[i];
        const auto out = renderPoorManTecDeterministic (arr);
        REQUIRE (std::isfinite (out.back()));
    }

    // 4. Native MrPoorManTecView interaction, bypass sync, mode invariance, markers, Escape, undo/redo, A/B, Looks & zoom
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[1].name = "Kick";
    const auto fxId = song.addEffect (1, "mrPoorManTec");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrPoorManTecView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    CHECK (view.controlsDrawerParamCount() == 8);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // Graph mode switching (Sum <-> Boost + Atten) MUST NOT change params or preset dirty state
    const auto paramsBeforeMode = studio.project().findEffect (fxId)->params;
    const auto presetBeforeMode = view.currentPresetLabel();
    view.setGraphMode (1);
    CHECK (view.graphMode() == 1);
    view.setGraphMode (0);
    CHECK (view.graphMode() == 0);
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeMode);
    CHECK (view.currentPresetLabel() == presetBeforeMode);

    // Shared hardware bypass synchronizes with single effect.bypassed flag + undo/redo
    CHECK_FALSE (view.isBypassed());
    view.toggleSharedBypass();
    CHECK (view.isBypassed());
    CHECK (studio.project().findEffect (fxId)->bypassed);
    studio.undo();
    CHECK_FALSE (view.isBypassed());
    CHECK_FALSE (studio.project().findEffect (fxId)->bypassed);
    studio.redo();
    CHECK (view.isBypassed());
    view.toggleSharedBypass();
    CHECK_FALSE (view.isBypassed());

    // Direct entry for all 8 parameters (including CAL, unitless dials, stepped frequencies, invalid rejection)
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::lfBoostIndex, "4.0"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::lfAttenIndex, "2.0"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::lfHzIndex,    "100 Hz"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::hfBoostIndex, "1.5"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::hfAttenIndex, "0.4"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::hfKHzIndex,   "5 kHz"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::tpDriveIndex, "+3.0 dB"));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::outputIndex,  "-4.0 dB"));
    CHECK_FALSE (view.commitValueText (dsp::mrPoorManTec::lfBoostIndex, "not-a-number"));

    CHECK (paramOrDef ("lfBoost", 0.0f)   == Approx (4.0f));
    CHECK (paramOrDef ("lfAtten", 0.0f)   == Approx (2.0f));
    CHECK (paramOrDef ("lfHz", 3.0f)      == Approx (5.0f)); // 100 Hz
    CHECK (paramOrDef ("hfBoost", 0.0f)   == Approx (1.5f));
    CHECK (paramOrDef ("hfAtten", 0.0f)   == Approx (0.4f));
    CHECK (paramOrDef ("hfKHz", 4.0f)     == Approx (2.0f)); // 5 kHz
    CHECK (paramOrDef ("tpDriveDb", 0.0f) == Approx (3.0f));
    CHECK (paramOrDef ("outputDb", 0.0f)  == Approx (-4.0f));

    // CAL entry resets tpDriveDb to 0.0
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::tpDriveIndex, "CAL"));
    CHECK (paramOrDef ("tpDriveDb", 0.0f) == Approx (0.0f));
    studio.undo();
    CHECK (paramOrDef ("tpDriveDb", 0.0f) == Approx (3.0f));
    studio.redo();
    CHECK (paramOrDef ("tpDriveDb", 0.0f) == Approx (0.0f));

    // Graph LF & HF marker drag: snaps to nearest detent, leaves other 7 params untouched, supports Escape cancel & undo/redo
    view.beginMarkerDrag (dsp::mrPoorManTec::lfHzIndex);
    CHECK (view.isMarkerDragging());
    view.updateMarkerDrag (0.0f); // 20 Hz -> index 0
    CHECK (paramOrDef ("lfHz", 3.0f) == Approx (0.0f));
    CHECK (paramOrDef ("lfBoost", 0.0f) == Approx (4.0f)); // other params untouched
    view.endMarkerDrag (true); // Escape restores 100 Hz (index 5)
    CHECK_FALSE (view.isMarkerDragging());
    CHECK (paramOrDef ("lfHz", 3.0f) == Approx (5.0f));

    view.beginMarkerDrag (dsp::mrPoorManTec::lfHzIndex);
    view.updateMarkerDrag (0.0f); // 20 Hz -> index 0
    view.endMarkerDrag (false);
    CHECK (paramOrDef ("lfHz", 3.0f) == Approx (0.0f));
    studio.undo();
    CHECK (paramOrDef ("lfHz", 3.0f) == Approx (5.0f));

    view.beginMarkerDrag (dsp::mrPoorManTec::hfKHzIndex);
    view.updateMarkerDrag (1.0f); // 16 kHz -> index 6
    CHECK (paramOrDef ("hfKHz", 4.0f) == Approx (6.0f));
    view.endMarkerDrag (true); // Escape restores 5 kHz (index 2)
    CHECK (paramOrDef ("hfKHz", 4.0f) == Approx (2.0f));

    // A/B banks, copy A->B and B->A, and restore
    view.selectBank (1);
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::lfBoostIndex, "7.0"));
    view.selectBank (0);
    CHECK (paramOrDef ("lfBoost", 0.0f) == Approx (4.0f));
    view.copyActiveBankToOther(); // A -> B
    view.selectBank (1);
    CHECK (paramOrDef ("lfBoost", 0.0f) == Approx (4.0f));
    REQUIRE (view.commitValueText (dsp::mrPoorManTec::lfBoostIndex, "8.0"));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (paramOrDef ("lfBoost", 0.0f) == Approx (8.0f));
    view.restoreActiveBankToPreset();
    CHECK (paramOrDef ("lfBoost", 0.0f) == Approx (0.0f));

    // Cycling all 14 Looks & Zoom 50%..200% must NEVER mutate any parameter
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
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeLooks);
    view.setSize (960, 508);

    // Default scale save/reset persistence
    MrPoorManTecView::saveDefaultScale (1.25f);
    CHECK (MrPoorManTecView::loadDefaultScale() == Approx (1.25f));
    MrPoorManTecView::resetDefaultScale();
    CHECK (MrPoorManTecView::loadDefaultScale() == Approx (1.0f));
    MrPoorManTecView::saveDefaultScale (savedScaleBefore);

    // 5. Optional capture of contract, deterministic audio, all 3 SVG panel targets & extra states
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRPOORMANTEC_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=mrPoorManTec\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::mrPoorManTec) ? 1 : 0) << "\n";
            auto fx = dsp::createEffect (dsp::EffectType::mrPoorManTec);
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].choices != nullptr ? specs[i].choices : "") << "\n";
            }
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::mrPoorManTec, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals)
                    cf << "|" << v;
                cf << "\n";
            }
        }

        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };
        for (const auto& p : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrPoorManTec, p);
            std::array<float, 8> arr {};
            for (size_t i = 0; i < 8u; ++i)
                arr[i] = vals[i];
            append (renderPoorManTecDeterministic (arr, 48000.0));
        }
        append (renderPoorManTecDeterministic ({ 10.0f, 10.0f, 0.0f, 10.0f, 10.0f, 6.0f, 12.0f, 12.0f }, 48000.0));
        append (renderPoorManTecDeterministic ({ 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f, -24.0f }, 48000.0));
        {
            std::ofstream af (outDir / "audio_mrpoormantec.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (allAudio.data()),
                      static_cast<std::streamsize> (allAudio.size() * sizeof (float)));
        }

        view.setPreviewSampleRate (48000.0);

        // Target Panel 1: High Contrast + Factory CAL + Sum
        applyPresetToEffect (studio, fxId, "mrPoorManTecFactoryCal");
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.setGraphMode (0);
        view.setSize (960, 508);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "panel1-high-contrast-factory-cal.png");

        // Target Panel 2: Dusk Rose + Drums 60 Hz Pocket + Boost + Atten
        applyPresetToEffect (studio, fxId, "mrPoorManTecDrums60");
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.setGraphMode (1);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "panel2-dusk-rose-drums-60hz.png");

        // Target Panel 3: Paper Atelier + Snare Driven Edge + Boost + Atten
        applyPresetToEffect (studio, fxId, "mrPoorManTecSnareDriven");
        applyLook ("paper-atelier");
        lnf.applyTokens();
        view.setGraphMode (1);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "panel3-paper-atelier-snare-edge.png");

        // Extra QA state: Bypassed (Dusk Rose + Drums 60 Hz Pocket -> red Dry · Bypass, flat 0 dB dry line, preserved dials)
        applyPresetToEffect (studio, fxId, "mrPoorManTecDrums60");
        if (auto* e = studio.project().findEffect (fxId))
            e->bypassed = true;
        studio.changed();
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.setGraphMode (1);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-bypassed-dusk-rose.png");

        // Extra QA state: 50% Compact scale (480 x 254)
        if (auto* e = studio.project().findEffect (fxId))
            e->bypassed = false;
        studio.changed();
        view.setSize (480, 254);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-50pct-compact.png");
        view.setSize (960, 508);

        // Extra QA state: Afterglow + heavy simultaneous Boost & Atten showing wider auto-ranged vertical dB grid
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["lfBoost"] = 8.0f;
            e->params["lfAtten"] = 5.0f;
            e->params["lfHz"]    = 3.0f;
            e->params["hfBoost"] = 7.0f;
            e->params["hfAtten"] = 4.0f;
            e->params["hfKHz"]   = 3.0f;
            e->params["tpDriveDb"] = 4.5f;
            e->params["outputDb"]  = 3.0f;
        }
        studio.changed();
        applyLook ("afterglow");
        lnf.applyTokens();
        view.setGraphMode (1);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-afterglow-wide-range.png");
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
