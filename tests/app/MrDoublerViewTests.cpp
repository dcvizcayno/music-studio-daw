#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>
#include <views/MrDoublerView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrDoubler.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrDoubler);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDoubler);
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
        const auto vals = dsp::valuesFor (dsp::EffectType::mrDoubler, *it);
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
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrDoubler))
            if (std::string_view (sp.id) == id)
                return sp.defaultValue;
        FAIL ("Unknown parameter id");
        return 0.0f;
    }

    std::vector<float> renderMrDoublerParitySuite (double sr = 48000.0)
    {
        auto renderCase = [sr] (const std::vector<std::pair<int, float>>& overrides, bool silenceInput)
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrDoubler);
            REQUIRE (fx != nullptr);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDoubler);
            for (size_t i = 0; i < specs.size(); ++i)
                fx->setParam (static_cast<int> (i), specs[i].defaultValue);
            for (const auto& [idx, val] : overrides)
                fx->setParam (idx, val);
            fx->prepare (sr, 256);
            fx->reset();

            constexpr int frames = 12000;
            std::vector<float> l (frames, 0.0f), r (frames, 0.0f);
            if (! silenceInput)
            {
                for (int i = 0; i < frames; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const float env = (i < 9600) ? (0.45f + 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 2.5 * t))) : 0.0f;
                    l[static_cast<size_t> (i)] = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t))
                                                      + 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 520.0 * t))
                                                      + 0.18f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 65.0 * t)));
                    r[static_cast<size_t> (i)] = env * (0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t + 0.35))
                                                      + 0.30f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 440.0 * t))
                                                      + 0.16f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 65.0 * t)));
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

        // 1. Default
        append (renderCase ({}, false));

        // 2. All 5 factory presets
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDoubler);
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrDoubler);
        REQUIRE (presets.size() == 5u);
        for (const auto& preset : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrDoubler, preset);
            std::vector<std::pair<int, float>> ov;
            for (size_t i = 0; i < vals.size() && i < specs.size(); ++i)
                ov.emplace_back (static_cast<int> (i), vals[i]);
            append (renderCase (ov, false));
        }

        // 3. Dry identity (blend = 0, monoCheck = 0)
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 0.0f }, { dsp::mrDoubler::monoCheckIndex, 0.0f } }, false));

        // 4. Wet-only width 0% and 100%
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 1.0f }, { dsp::mrDoubler::widthIndex, 0.0f } }, false));
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 1.0f }, { dsp::mrDoubler::widthIndex, 1.0f } }, false));

        // 5. Mono Check on (partial blend and zero blend)
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 0.42f }, { dsp::mrDoubler::widthIndex, 1.75f }, { dsp::mrDoubler::monoCheckIndex, 1.0f } }, false));
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 0.0f }, { dsp::mrDoubler::monoCheckIndex, 1.0f } }, false));

        // 6. Wet HPF <= 20.5 Hz (off) vs active (240 Hz)
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 1.0f }, { dsp::mrDoubler::wetHpfIndex, 20.0f } }, false));
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 1.0f }, { dsp::mrDoubler::wetHpfIndex, 20.5f } }, false));
        append (renderCase ({ { dsp::mrDoubler::blendIndex, 1.0f }, { dsp::mrDoubler::wetHpfIndex, 240.0f } }, false));

        // 7. Silence input
        append (renderCase ({}, true));
        return all;
    }
}

TEST_CASE ("Mr Doubler parameter contract, factory presets, math and DSP edge invariants", "[ui][mrDoubler]")
{
    // 1. Exact 9-parameter contract (indices, IDs, ranges, defaults, log, toggle)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDoubler);
    REQUIRE (specs.size() == 9u);

    const std::array<const char*, 9> expectedIds {{
        "timeL", "detuneL", "timeR", "detuneR", "drift", "wetHpf", "width", "blend", "monoCheck"
    }};
    const std::array<float, 9> expectedMin {{  5.0f, -35.0f,  5.0f, -35.0f, 0.0f,  20.0f, 0.0f, 0.0f, 0.0f }};
    const std::array<float, 9> expectedMax {{ 40.0f,  35.0f, 40.0f,  35.0f, 1.0f, 600.0f, 2.0f, 1.0f, 1.0f }};
    const std::array<float, 9> expectedDef {{ 14.0f,  -9.0f, 22.0f,  11.0f, 0.35f, 180.0f, 1.50f, 0.35f, 0.0f }};
    for (size_t i = 0; i < 9u; ++i)
    {
        CHECK (specs[i].id == std::string (expectedIds[i]));
        CHECK (specs[i].min == Approx (expectedMin[i]));
        CHECK (specs[i].max == Approx (expectedMax[i]));
        CHECK (specs[i].defaultValue == Approx (expectedDef[i]));
    }
    CHECK (specs[dsp::mrDoubler::wetHpfIndex].logarithmic);
    CHECK (specs[dsp::mrDoubler::monoCheckIndex].toggle);

    // 2. All 5 factory presets + Backing Vocal Return -14 dB send metadata + omitted monoCheck defaults to 0
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrDoubler);
    REQUIRE (presets.size() == 5u);
    bool sawReturn = false;
    for (const auto& p : presets)
    {
        const bool hasMono = std::any_of (p.params.begin(), p.params.end(),
                                          [] (const auto& kv) { return kv.first == "monoCheck"; });
        CHECK_FALSE (hasMono);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrDoubler, p);
        REQUIRE (vals.size() == 9u);
        CHECK (vals[dsp::mrDoubler::monoCheckIndex] == Approx (0.0f));
        if (p.id == "mrDoublerReturnWet")
        {
            sawReturn = true;
            REQUIRE (p.sendDb.has_value());
            CHECK (*p.sendDb == Approx (-14.0f));
            CHECK (vals[dsp::mrDoubler::blendIndex] == Approx (1.0f));
        }
    }
    CHECK (sawReturn);

    // 3. Coordinate math & formatting invariants
    const auto pL = MrDoublerView::voiceLogicalPosition (14.0f, -9.0f);
    CHECK (pL.x == Approx (337.0f + 270.0f * (14.0f - 5.0f) / 35.0f).margin (1e-3f));
    CHECK (pL.y == Approx (179.0f - 47.0f * (-9.0f) / 35.0f).margin (1e-3f));
    const auto pR = MrDoublerView::voiceLogicalPosition (22.0f, 11.0f);
    CHECK (pR.y < pL.y); // increasing cents goes UP

    CHECK (MrDoublerView::stereoHalfAngleDeg (0.0f, false) == Approx (0.0f));
    CHECK (MrDoublerView::stereoHalfAngleDeg (2.0f, false) == Approx (75.0f));
    CHECK (MrDoublerView::stereoHalfAngleDeg (1.75f, true) == Approx (0.0f)); // Mono Check collapses display

    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::detuneLIndex, -9.0) == "-9 ct");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::detuneRIndex, 11.0) == "+11 ct");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::detuneRIndex, 0.0) == "0 ct");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::timeLIndex, 14.0) == "14.0 ms");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::timeLIndex, 14.25) == "14.25 ms");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::wetHpfIndex, 20.0) == "Off");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::wetHpfIndex, 20.5) == "Off");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::wetHpfIndex, 180.0) == "180 Hz");
    CHECK (MrDoublerView::formatParamValue (dsp::mrDoubler::widthIndex, 1.50) == "150%");

    // 4. Native 2nd-order Butterworth Wet HPF math: off <= 20.5 Hz, -3.01 dB at cutoff when active
    CHECK (MrDoublerView::computeWetHpfMagnitudeDb (40.0, 20.0f, 48000.0) == Approx (0.0));
    CHECK (MrDoublerView::computeWetHpfMagnitudeDb (40.0, 20.5f, 48000.0) == Approx (0.0));
    CHECK (MrDoublerView::computeWetHpfMagnitudeDb (180.0, 180.0f, 48000.0) == Approx (-3.0103).margin (0.02));
    CHECK (MrDoublerView::computeWetHpfMagnitudeDb (240.0, 240.0f, 96000.0) == Approx (-3.0103).margin (0.02));
    CHECK (MrDoublerView::computeWetHpfMagnitudeDb (1800.0, 180.0f, 48000.0) == Approx (0.0).margin (0.05));

    // 5. DSP Mono Check folds even at Blend = 0%, and wet-only Width = 0% folds wet pair
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrDoubler);
        fx->prepare (48000.0, 256);
        fx->setParam (dsp::mrDoubler::blendIndex, 0.0f);
        fx->setParam (dsp::mrDoubler::monoCheckIndex, 1.0f);
        fx->reset();

        std::vector<float> l (4096), r (4096);
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = 0.6f * std::sin (2.0f * std::numbers::pi_v<float> * 300.0f * static_cast<float> (i) / 48000.0f);
            r[i] = -0.3f * std::cos (2.0f * std::numbers::pi_v<float> * 500.0f * static_cast<float> (i) / 48000.0f);
        }
        fx->process (l.data(), r.data(), static_cast<int> (l.size()), nullptr, nullptr, 120.0);
        float maxDiff = 0.0f;
        for (size_t i = 1024; i < l.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (l[i] - r[i]));
        CHECK (maxDiff < 1.0e-5f);
    }
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrDoubler);
        fx->prepare (48000.0, 256);
        fx->setParam (dsp::mrDoubler::blendIndex, 1.0f);
        fx->setParam (dsp::mrDoubler::widthIndex, 0.0f);
        fx->setParam (dsp::mrDoubler::monoCheckIndex, 0.0f);
        fx->reset();

        std::vector<float> l (4096), r (4096);
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 330.0f * static_cast<float> (i) / 48000.0f);
            r[i] = 0.4f * std::cos (2.0f * std::numbers::pi_v<float> * 490.0f * static_cast<float> (i) / 48000.0f);
        }
        fx->process (l.data(), r.data(), static_cast<int> (l.size()), nullptr, nullptr, 120.0);
        float maxDiff = 0.0f;
        for (size_t i = 1024; i < l.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (l[i] - r[i]));
        CHECK (maxDiff < 1.0e-5f);
    }
}

TEST_CASE ("Mr Doubler v5.1 UI interactions, undo, A/B, project recall, Looks, scaling, Help, parity and QA capture", "[ui][mrDoubler]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Source invariants: pure ASCII, LF-only, zero juce::Colours::, zero hardcoded hex juce::Colour(0x...)
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const auto& rel : { "src/app/views/MrDoublerView.h",
                                 "src/app/views/MrDoublerView.cpp",
                                 "resources/guides/mr-doubler.json" })
        {
            const std::string content = readWholeFile (srcRoot / rel);
            INFO (rel);
            CHECK (content.find ('\r') == std::string::npos);
            for (const unsigned char c : content)
                CHECK (c <= 127);
            if (std::string (rel).find (".json") == std::string::npos)
            {
                CHECK (content.find ("juce::Colours::") == std::string::npos);
                CHECK (content.find ("Colours::") == std::string::npos);
                CHECK (content.find ("Colour (0x") == std::string::npos);
                CHECK (content.find ("Colour(0x") == std::string::npos);
            }
        }
    }

    // 2. Interactive UI workflows
    {
        Studio studio;
        studio.project().mixer[0].name = "Master";
        const auto fxId = studio.project().addEffect (0, "mrDoubler");
        REQUIRE (fxId != model::invalidId);

        MrDoublerView view (studio, fxId);
        view.setVisible (true);
        view.setSize (960, 508);
        view.resized();

        // Runtime defaults to honest omitted meter (expanded Wet HPF plot)
        CHECK_FALSE (view.hasInsertTelemetry());
        CHECK (view.controlsDrawerParamCount() == 9);
        CHECK (view.selectedVoice() == 0);

        // Selecting L/R voices never mutates project or creates undo step
        CHECK_FALSE (studio.canUndo());
        view.setSelectedVoice (1);
        CHECK (view.selectedVoice() == 1);
        CHECK_FALSE (studio.canUndo());
        CHECK (paramVal (studio, fxId, "timeL") == Approx (14.0f));
        CHECK (paramVal (studio, fxId, "timeR") == Approx (22.0f));

        // 2D graph drag edits BOTH timeR and detuneR in ONE undo checkpoint, leaving L untouched
        view.beginGraphDrag (1);
        view.updateGraphDragDelta (4.0f, 3.0f);
        CHECK (view.isGraphGestureActive());
        CHECK (paramVal (studio, fxId, "timeR") == Approx (26.0f));
        CHECK (paramVal (studio, fxId, "detuneR") == Approx (14.0f));
        CHECK (paramVal (studio, fxId, "timeL") == Approx (14.0f));
        CHECK (paramVal (studio, fxId, "detuneL") == Approx (-9.0f));

        // Timer tick during active drag must not fight or cancel the drag
        view.triggerTimerTickForTest();
        CHECK (paramVal (studio, fxId, "timeR") == Approx (26.0f));
        CHECK (paramVal (studio, fxId, "detuneR") == Approx (14.0f));

        view.endGraphDrag();
        CHECK_FALSE (view.isGraphGestureActive());

        // Single undo restores BOTH timeR AND detuneR together; redo brings both back
        REQUIRE (studio.canUndo());
        REQUIRE (studio.undo());
        CHECK (paramVal (studio, fxId, "timeR") == Approx (22.0f));
        CHECK (paramVal (studio, fxId, "detuneR") == Approx (11.0f));
        REQUIRE (studio.canRedo());
        REQUIRE (studio.redo());
        CHECK (paramVal (studio, fxId, "timeR") == Approx (26.0f));
        CHECK (paramVal (studio, fxId, "detuneR") == Approx (14.0f));

        // Overlapping points: set R == L, verify selector buttons switch cleanly and edit only chosen voice
        CHECK (view.commitValueText (dsp::mrDoubler::timeRIndex, "14.0 ms"));
        CHECK (view.commitValueText (dsp::mrDoubler::detuneRIndex, "-9 ct"));
        CHECK (paramVal (studio, fxId, "timeR") == Approx (14.0f));
        CHECK (paramVal (studio, fxId, "detuneR") == Approx (-9.0f));
        view.setSelectedVoice (0);
        view.beginGraphDrag (0);
        view.updateGraphDragDelta (2.5f, -4.0f);
        view.endGraphDrag();
        CHECK (paramVal (studio, fxId, "timeL") == Approx (16.5f));
        CHECK (paramVal (studio, fxId, "detuneL") == Approx (-13.0f));
        CHECK (paramVal (studio, fxId, "timeR") == Approx (14.0f));
        CHECK (paramVal (studio, fxId, "detuneR") == Approx (-9.0f));

        // Fractional value preservation & Wet HPF "Off" direct text entry
        CHECK (view.commitValueText (dsp::mrDoubler::timeLIndex, "14.25"));
        CHECK (paramVal (studio, fxId, "timeL") == Approx (14.25f));
        CHECK (view.commitValueText (dsp::mrDoubler::wetHpfIndex, "Off"));
        CHECK (paramVal (studio, fxId, "wetHpf") == Approx (20.0f));
        CHECK (view.commitValueText (dsp::mrDoubler::wetHpfIndex, "220 Hz"));
        CHECK (paramVal (studio, fxId, "wetHpf") == Approx (220.0f));

        // Mono Check folds output WITHOUT mutating Width
        CHECK (view.commitValueText (dsp::mrDoubler::widthIndex, "175%"));
        CHECK (paramVal (studio, fxId, "width") == Approx (1.75f));
        CHECK (paramVal (studio, fxId, "monoCheck") == Approx (0.0f));
        view.toggleMonoCheck();
        CHECK (paramVal (studio, fxId, "monoCheck") == Approx (1.0f));
        CHECK (paramVal (studio, fxId, "width") == Approx (1.75f));
        view.toggleMonoCheck();
        CHECK (paramVal (studio, fxId, "monoCheck") == Approx (0.0f));
        CHECK (paramVal (studio, fxId, "width") == Approx (1.75f));

        // A/B bank isolation and directional copy both ways (A->B and B->A)
        view.selectBank (0);
        CHECK (view.commitValueText (dsp::mrDoubler::blendIndex, "42%"));
        view.copyActiveBankToOther(); // A -> B
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        CHECK (paramVal (studio, fxId, "blend") == Approx (0.42f));
        CHECK (view.commitValueText (dsp::mrDoubler::blendIndex, "80%"));
        view.selectBank (0);
        CHECK (paramVal (studio, fxId, "blend") == Approx (0.42f));
        view.selectBank (1);
        view.copyActiveBankToOther(); // B -> A
        view.selectBank (0);
        CHECK (paramVal (studio, fxId, "blend") == Approx (0.80f));

        // ControlsDrawer renders cleanly on top of body controls
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        const auto drawerSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (drawerSnap) > 25000);
        view.setControlsDrawerOpen (false);

        // Hidden view stops timer & cancels any active drag gesture cleanly
        view.beginGraphDrag (0);
        view.updateGraphDragDelta (1.0f, 1.0f);
        CHECK (view.isGraphGestureActive());
        view.setVisible (false);
        CHECK_FALSE (view.isTimerRunningForTest());
        CHECK_FALSE (view.isGraphGestureActive());
        view.setVisible (true);
        CHECK (view.isTimerRunningForTest());

        // Help guide presence & HelpContent component creation
        const auto* guide = guides::find ("mr-doubler");
        REQUIRE (guide != nullptr);
        CHECK (guide->steps.size() == 6u);
        auto helpComp = MrDoublerView::createHelpContent (560, 480);
        REQUIRE (helpComp != nullptr);
        const auto helpSnap = helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false);
        CHECK (countNonUniformPixels (helpSnap) > 5000);

        // Project save/recall round-trip, including legacy project JSON with omitted monoCheck
        const auto savedJson = projectToJson (studio.project());
        model::Project loaded;
        REQUIRE (projectFromJson (savedJson, loaded).ok());
        REQUIRE_FALSE (loaded.mixer[0].effects.empty());
        const auto& loadedFx = loaded.mixer[0].effects.back();
        CHECK (loadedFx.type == "mrDoubler");
        CHECK (loadedFx.params.at ("width") == Approx (1.75f));
        CHECK (loadedFx.params.at ("wetHpf") == Approx (220.0f));

        // Remove monoCheck from serialized JSON to verify old project recall defaults cleanly to Off
        auto legacyJson = savedJson;
        const auto mcPos = legacyJson.indexOf ("\"monoCheck\"");
        if (mcPos >= 0)
        {
            const auto lineEnd = legacyJson.indexOf (mcPos, "\n");
            if (lineEnd > mcPos)
            {
                auto stripped = legacyJson.substring (0, mcPos) + legacyJson.substring (lineEnd + 1);
                stripped = stripped.replace (",\n        }", "\n        }");
                model::Project legacyLoaded;
                if (projectFromJson (stripped, legacyLoaded).ok())
                {
                    REQUIRE_FALSE (legacyLoaded.mixer[0].effects.empty());
                    const auto& lfx = legacyLoaded.mixer[0].effects.back();
                    CHECK (lfx.type == "mrDoubler");
                    CHECK (lfx.params.find ("monoCheck") == lfx.params.end());
                }
            }
        }
    }

    // 3. Scale ladder (50/75/100/125/150/200%) + all 14 factory Looks + custom JSON ThemeDocument
    {
        Studio studio;
        studio.project().mixer[0].name = "Master";
        const auto fxId = studio.project().addEffect (0, "mrDoubler");
        MrDoublerView view (studio, fxId);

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

        // Custom portable JSON ThemeDocument Look
        auto customDoc = factoryThemeDocuments().front();
        customDoc.id = "custom-qa-doubler";
        customDoc.name = "Custom QA Copper";
        customDoc.colours["accent"]  = 0xffe87a3du;
        customDoc.colours["warning"] = 0xfff0c24bu;
        customDoc.colours["band4"]   = 0xff45d1c8u;
        applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto customSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (customSnap) > 40000);

        applyLook ("moss-signal");
        lnf.applyTokens();
    }

    // 4. Bit-exact audio parity against untouched BEFORE baseline
    float measuredParityMaxDiff = -1.0f;
    if (const char* beforeEnv = std::getenv ("MS_MRDOUBLER_BEFORE_DIR"); beforeEnv != nullptr && *beforeEnv != '\0')
    {
        const auto refPath = std::filesystem::path (beforeEnv) / "audio_before.f32";
        if (std::filesystem::exists (refPath))
        {
            std::ifstream in (refPath, std::ios::binary);
            REQUIRE (in.good());
            in.seekg (0, std::ios::end);
            const auto bytes = static_cast<size_t> (in.tellg());
            in.seekg (0, std::ios::beg);
            std::vector<float> baseline (bytes / sizeof (float));
            in.read (reinterpret_cast<char*> (baseline.data()), static_cast<std::streamsize> (bytes));

            const auto current = renderMrDoublerParitySuite (48000.0);
            REQUIRE (current.size() == baseline.size());
            measuredParityMaxDiff = 0.0f;
            for (size_t i = 0; i < current.size(); ++i)
                measuredParityMaxDiff = std::max (measuredParityMaxDiff, std::abs (current[i] - baseline[i]));
            CHECK (measuredParityMaxDiff == 0.0f);
        }
    }

    // 5. Full visual QA screenshot capture & AFTER CPU timing
    if (const char* afterEnv = std::getenv ("MS_MRDOUBLER_AFTER_DIR"); afterEnv != nullptr && *afterEnv != '\0')
    {
        const std::filesystem::path outDir (afterEnv);
        std::filesystem::create_directories (outDir);

        Studio capStudio;
        capStudio.project().mixer[0].name = "Master";
        const auto fxId = capStudio.project().addEffect (0, "mrDoubler");
        REQUIRE (fxId != model::invalidId);

        MrDoublerView view (capStudio, fxId);
        view.setReducedMotionOverride (true);
        view.setSize (960, 508);
        view.resized();

        auto snapTo = [&] (const std::string& filename)
        {
            const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
            savePng (img, outDir / filename);
        };

        // Runtime default (expanded Wet HPF plot, no synthetic meter)
        applyLook ("moss-signal");
        lnf.applyTokens();
        applyPresetToEffect (capStudio, fxId, "default");
        view.clearInsertTelemetry();
        view.setSelectedVoice (0);
        snapTo ("runtime_no_telemetry_moss.png");

        // SVG Frame 01: Default, Moss & Signal (with injected QA telemetry)
        view.setInsertTelemetry (0.50f, 0.53f);
        snapTo ("frame_01_default_moss.png");

        // SVG Frame 02: Wide Chorus Hook, R selected, Width 175%
        applyPresetToEffect (capStudio, fxId, "mrDoublerWideChorus");
        view.setSelectedVoice (1);
        view.setInsertTelemetry (0.56f, 0.58f);
        snapTo ("frame_02_wide_chorus_r_selected.png");

        // SVG Frame 03: Wide Chorus Hook with Mono Check on (equal L/R peaks, unchanged Width)
        view.toggleMonoCheck();
        view.setInsertTelemetry (0.54f, 0.54f);
        snapTo ("frame_03_mono_check_on.png");

        // SVG Frame 04: Acoustic Guitar Double, Porcelain (light theme)
        applyLook ("porcelain");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        applyPresetToEffect (capStudio, fxId, "mrDoublerAcousticGtr");
        view.setSelectedVoice (0);
        view.setInsertTelemetry (0.52f, 0.52f);
        snapTo ("frame_04_acoustic_guitar_porcelain.png");

        // SVG Frame 05: Backing Vocal Return (100% Wet), Studio Night (dry marker absent)
        applyLook ("studio-night");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        applyPresetToEffect (capStudio, fxId, "mrDoublerReturnWet");
        view.setSelectedVoice (0);
        view.setInsertTelemetry (0.64f, 0.66f);
        snapTo ("frame_05_backing_return_studio_night.png");

        // SVG Frame 06: Tight Micro-Double, Moss & Signal, silent input and Bypassed
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        applyPresetToEffect (capStudio, fxId, "mrDoublerTightMicro");
        if (auto* e = capStudio.project().findEffect (fxId))
            e->bypassed = true;
        capStudio.changed();
        view.setSelectedVoice (0);
        view.setInsertTelemetry (0.0f, 0.0f);
        snapTo ("frame_06_tight_micro_bypassed.png");

        // Extra QA captures: Controls Drawer open, Scale 50% & 150%, High Contrast, Help dialog
        applyPresetToEffect (capStudio, fxId, "default");
        view.clearInsertTelemetry();
        view.setControlsDrawerOpen (true);
        snapTo ("controls_drawer_open.png");
        view.setControlsDrawerOpen (false);

        view.setSize (480, 254);
        view.resized();
        snapTo ("scale_50_moss.png");

        view.setSize (1440, 762);
        view.resized();
        snapTo ("scale_150_moss.png");

        view.setSize (960, 508);
        view.resized();
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        snapTo ("high_contrast_moss_check.png");

        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        if (auto help = MrDoublerView::createHelpContent (620, 520))
            savePng (help->createComponentSnapshot (help->getLocalBounds(), false), outDir / "help_dialog.png");

        // AFTER UI paint CPU timing (100 full paints at 960x508)
        juce::Image scratch (juce::Image::ARGB, 960, 508, true);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (scratch);
            view.paintEntireComponent (g, false);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalMs = std::chrono::duration<double, std::milli> (t1 - t0).count();

        // Idle timer tick timing (1000 ticks with drift=0 / reduced motion)
        const auto it0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i)
            view.triggerTimerTickForTest();
        const auto it1 = std::chrono::steady_clock::now();
        const double idleTicksMs = std::chrono::duration<double, std::milli> (it1 - it0).count();

        // Hidden timer check
        view.setVisible (false);
        const bool hiddenTimerRunning = view.isTimerRunningForTest();
        view.setVisible (true);

        std::ofstream mf (outDir / "after_metrics.txt", std::ios::trunc);
        mf << std::fixed << std::setprecision (3)
           << "after_paint_100_total_ms=" << totalMs << "\n"
           << "after_paint_avg_ms=" << (totalMs / 100.0) << "\n"
           << "idle_1000_ticks_ms=" << idleTicksMs << "\n"
           << "hidden_timer_running=" << (hiddenTimerRunning ? 1 : 0) << "\n"
           << "audio_parity_max_diff=" << std::setprecision (9) << measuredParityMaxDiff << "\n";
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
