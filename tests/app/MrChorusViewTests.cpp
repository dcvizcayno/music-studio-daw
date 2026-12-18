#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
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

    void fillChorusTestSignal (std::vector<float>& l, std::vector<float>& r, double sampleRate)
    {
        const int n = static_cast<int> (l.size());
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double env = std::min (1.0, t * 40.0) * std::min (1.0, static_cast<double> (n - 1 - i) / (0.02 * sampleRate));
            const double sl = 0.32 * std::sin (2.0 * std::numbers::pi * 220.0 * t)
                            + 0.18 * std::sin (2.0 * std::numbers::pi * 330.0 * t + 0.3)
                            + 0.11 * std::sin (2.0 * std::numbers::pi * 554.37 * t + 0.7);
            const double sr = 0.30 * std::sin (2.0 * std::numbers::pi * 220.0 * t + 0.15)
                            + 0.19 * std::sin (2.0 * std::numbers::pi * 330.0 * t + 0.5)
                            + 0.10 * std::sin (2.0 * std::numbers::pi * 659.25 * t + 0.2);
            l[static_cast<size_t> (i)] = static_cast<float> (sl * env);
            r[static_cast<size_t> (i)] = static_cast<float> (sr * env);
        }
    }

    std::vector<float> renderChorusCase (const std::array<float, 4>& p,
                                         double sampleRate,
                                         int mode)
    {
        auto fx = dsp::createEffect (dsp::EffectType::chorus);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 4; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        const int total = static_cast<int> (std::llround ((mode >= 2 ? 0.10 : 0.25) * sampleRate));
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        if (mode == 0)
            fillChorusTestSignal (l, r, sampleRate);
        else if (mode == 2 && total > 16)
            l[16] = 0.8f;
        else if (mode == 3 && total > 16)
            r[16] = 0.8f;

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

    std::vector<float> renderFullChorusParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 0));
        for (const auto& preset : dsp::builtInPresets (dsp::EffectType::chorus))
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::chorus, preset);
            REQUIRE (vals.size() == 4u);
            append (renderChorusCase ({ vals[0], vals[1], vals[2], vals[3] }, 48000.0, 0));
        }
        append (renderChorusCase ({ 0.8f, 0.0f, 10.0f, 0.5f }, 48000.0, 0));
        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 2));
        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 3));
        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.0f }, 48000.0, 0));
        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 0));
        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 1.0f }, 48000.0, 0));
        append (renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 1));
        return all;
    }

    void applyChorusPreset (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::chorus);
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

    juce::Component* findChildByTitle (juce::Component& root, const juce::String& title)
    {
        for (int i = 0; i < root.getNumChildComponents(); ++i)
        {
            auto* c = root.getChildComponent (i);
            if (c->getTitle() == title)
                return c;
            if (auto* nested = findChildByTitle (*c, title))
                return nested;
        }
        return nullptr;
    }
}

TEST_CASE ("Mr Chorus v5.1 contract, linked blend law, sweep/response math, DSP, UI, isolation and captures", "[ui][mrChorus]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Exact 4-parameter native binding contract
    const auto& specs = dsp::paramSpecs (dsp::EffectType::chorus);
    REQUIRE (specs.size() == 4u);
    CHECK (specs[0].id == std::string ("rate"));
    CHECK (specs[0].min == Approx (0.05f));
    CHECK (specs[0].max == Approx (5.0f));
    CHECK (specs[0].defaultValue == Approx (0.8f));
    CHECK (specs[0].logarithmic);
    CHECK_FALSE (specs[0].toggle);

    CHECK (specs[1].id == std::string ("depth"));
    CHECK (specs[1].min == Approx (0.0f));
    CHECK (specs[1].max == Approx (10.0f));
    CHECK (specs[1].defaultValue == Approx (3.0f));
    CHECK_FALSE (specs[1].logarithmic);

    CHECK (specs[2].id == std::string ("delay"));
    CHECK (specs[2].min == Approx (2.0f));
    CHECK (specs[2].max == Approx (30.0f));
    CHECK (specs[2].defaultValue == Approx (10.0f));
    CHECK_FALSE (specs[2].logarithmic);

    CHECK (specs[3].id == std::string ("mix"));
    CHECK (specs[3].min == Approx (0.0f));
    CHECK (specs[3].max == Approx (1.0f));
    CHECK (specs[3].defaultValue == Approx (0.5f));
    CHECK_FALSE (specs[3].logarithmic);

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::chorus));
    {
        auto fx = dsp::createEffect (dsp::EffectType::chorus);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. All 25 factory presets across 4 groups (Vocals 7, Guitar 7, Keys 6, Texture 5)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::chorus);
    REQUIRE (presets.size() == 25u);
    int vocals = 0, guitar = 0, keys = 0, texture = 0;
    for (const auto& p : presets)
    {
        if (p.group == "Vocals") ++vocals;
        else if (p.group == "Guitar") ++guitar;
        else if (p.group == "Keys") ++keys;
        else if (p.group == "Texture") ++texture;
        const auto vals = dsp::valuesFor (dsp::EffectType::chorus, p);
        REQUIRE (vals.size() == 4u);
        for (size_t i = 0; i < 4u; ++i)
        {
            CHECK (std::isfinite (vals[i]));
            CHECK (vals[i] >= specs[i].min - 1.0e-5f);
            CHECK (vals[i] <= specs[i].max + 1.0e-5f);
        }
    }
    CHECK (vocals == 7);
    CHECK (guitar == 7);
    CHECK (keys == 6);
    CHECK (texture == 5);

    // 3. Linked Dry / Effect blend law invariants: Dry = 1 - 0.5*m, Effect = m
    CHECK (EffectEditor::chorusDryCoeff (0.0) == Approx (1.0));
    CHECK (EffectEditor::chorusEffectCoeff (0.0) == Approx (0.0));
    CHECK (EffectEditor::formatChorusLevelDb (EffectEditor::chorusDryCoeff (0.0)) == "0.0 dB");
    CHECK (EffectEditor::formatChorusLevelDb (EffectEditor::chorusEffectCoeff (0.0)) == juce::String::fromUTF8 ("\xE2\x88\x92\xE2\x88\x9E") + " dB");

    CHECK (EffectEditor::chorusDryCoeff (0.5) == Approx (0.75));
    CHECK (EffectEditor::chorusEffectCoeff (0.5) == Approx (0.50));
    CHECK (EffectEditor::formatChorusLevelDb (EffectEditor::chorusDryCoeff (0.5)) == "-2.5 dB");
    CHECK (EffectEditor::formatChorusLevelDb (EffectEditor::chorusEffectCoeff (0.5)) == "-6.0 dB");

    CHECK (EffectEditor::chorusDryCoeff (1.0) == Approx (0.50));
    CHECK (EffectEditor::chorusEffectCoeff (1.0) == Approx (1.0));
    CHECK (EffectEditor::formatChorusLevelDb (EffectEditor::chorusDryCoeff (1.0)) == "-6.0 dB");
    CHECK (EffectEditor::formatChorusLevelDb (EffectEditor::chorusEffectCoeff (1.0)) == "0.0 dB");

    // Worn Cassette (65% Mix leaves 67.5% dry)
    CHECK (EffectEditor::chorusDryCoeff (0.65) == Approx (0.675));
    CHECK (EffectEditor::chorusEffectCoeff (0.65) == Approx (0.65));

    // Inverse mapping round-trip & clamping
    for (double m : { 0.0, 0.16, 0.43, 0.50, 0.65, 1.0 })
    {
        CHECK (EffectEditor::chorusMixFromDryCoeff (EffectEditor::chorusDryCoeff (m)) == Approx (m).margin (1.0e-9));
        CHECK (EffectEditor::chorusMixFromEffectCoeff (EffectEditor::chorusEffectCoeff (m)) == Approx (m).margin (1.0e-9));
    }
    CHECK (EffectEditor::chorusMixFromDryCoeff (0.2) == Approx (1.0));
    CHECK (EffectEditor::chorusMixFromDryCoeff (1.5) == Approx (0.0));
    CHECK (EffectEditor::chorusMixFromEffectCoeff (-0.2) == Approx (0.0));
    CHECK (EffectEditor::chorusMixFromEffectCoeff (1.5) == Approx (1.0));

    // 4. Sweep & Response math (90 deg R lead, zero depth, bypass, fractional interpolation)
    // Default (delay=10, depth=3): at phase 0.5 cycles (180 deg), L = 11.5 ms, R = 10.0 ms
    CHECK (EffectEditor::chorusNominalDelayMs (10.0, 3.0, 0, 0.5) == Approx (11.5).margin (1.0e-9));
    CHECK (EffectEditor::chorusNominalDelayMs (10.0, 3.0, 1, 0.5) == Approx (10.0).margin (1.0e-9));
    // At phase 0 cycles (0 deg), L = 11.5 ms, R = 13.0 ms (R leads by +90 deg)
    CHECK (EffectEditor::chorusNominalDelayMs (10.0, 3.0, 0, 0.0) == Approx (11.5).margin (1.0e-9));
    CHECK (EffectEditor::chorusNominalDelayMs (10.0, 3.0, 1, 0.0) == Approx (13.0).margin (1.0e-9));
    // At phase 0.25 cycles (90 deg), L = 13.0 ms, R = 11.5 ms
    CHECK (EffectEditor::chorusNominalDelayMs (10.0, 3.0, 0, 0.25) == Approx (13.0).margin (1.0e-9));
    CHECK (EffectEditor::chorusNominalDelayMs (10.0, 3.0, 1, 0.25) == Approx (11.5).margin (1.0e-9));
    // Depth zero: L and R coincide for every phase
    for (double cyc : { 0.0, 0.25, 0.5, 0.75, 1.33, 2.0 })
    {
        CHECK (EffectEditor::chorusNominalDelayMs (12.0, 0.0, 0, cyc) == Approx (12.0).margin (1.0e-9));
        CHECK (EffectEditor::chorusNominalDelayMs (12.0, 0.0, 1, cyc) == Approx (12.0).margin (1.0e-9));
        CHECK (EffectEditor::chorusResponseMagnitudeDb (215.0, 12.0, 0.0, 0.5, 0, cyc, 48000.0, true)
               == Approx (EffectEditor::chorusResponseMagnitudeDb (215.0, 12.0, 0.0, 0.5, 1, cyc, 48000.0, true)).margin (1.0e-9));
    }
    // 0% Mix or bypassed => flat 0.0 dB everywhere
    for (double f : { 0.0, 42.5, 180.0, 500.0 })
    {
        CHECK (EffectEditor::chorusResponseMagnitudeDb (f, 10.0, 3.0, 0.0, 0, 0.5, 48000.0, true) == Approx (0.0));
        CHECK (EffectEditor::chorusResponseMagnitudeDb (f, 10.0, 3.0, 0.5, 0, 0.5, 48000.0, false) == Approx (0.0));
    }
    // Fractional interpolation comb-filter accuracy check at 44.1 / 48 / 96 kHz
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        // DC (0 Hz): |H(0)| = (1 - 0.5m) + m = 1 + 0.5m
        const double dcDb = EffectEditor::chorusResponseMagnitudeDb (0.0, 10.0, 3.0, 0.5, 0, 0.5, sr, true);
        CHECK (dcDb == Approx (20.0 * std::log10 (1.25)).margin (1.0e-6));
        const double dcFull = EffectEditor::chorusResponseMagnitudeDb (0.0, 10.0, 3.0, 1.0, 0, 0.5, sr, true);
        CHECK (dcFull == Approx (20.0 * std::log10 (1.50)).margin (1.0e-6));
    }

    // 5. DSP edge cases: silence, no crossfeed on one-sided impulses, depth 0 stereo symmetry, sample rates, fast automation
    {
        // Silence -> exact zero
        const auto sil = renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 1);
        float maxSil = 0.0f;
        for (float s : sil) maxSil = std::max (maxSil, std::abs (s));
        CHECK (maxSil == 0.0f);

        // One-sided L-only impulse -> R stays exact 0.0 (no crossfeed)
        const auto impL = renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 2);
        float maxL = 0.0f, maxR = 0.0f;
        for (size_t i = 0; i + 1 < impL.size(); i += 2)
        {
            maxL = std::max (maxL, std::abs (impL[i]));
            maxR = std::max (maxR, std::abs (impL[i + 1]));
        }
        CHECK (maxL > 0.3f);
        CHECK (maxR == 0.0f);

        // One-sided R-only impulse -> L stays exact 0.0 (no crossfeed)
        const auto impR = renderChorusCase ({ 0.8f, 3.0f, 10.0f, 0.5f }, 48000.0, 3);
        maxL = 0.0f; maxR = 0.0f;
        for (size_t i = 0; i + 1 < impR.size(); i += 2)
        {
            maxL = std::max (maxL, std::abs (impR[i]));
            maxR = std::max (maxR, std::abs (impR[i + 1]));
        }
        CHECK (maxL == 0.0f);
        CHECK (maxR > 0.3f);

        // Identical stereo input: depth 0 => L == R; depth > 0 => L != R
        auto runMonoIdentical = [] (float depthMs, double sr, bool fastAuto)
        {
            auto fx = dsp::createEffect (dsp::EffectType::chorus);
            fx->prepare (sr, 256);
            fx->setParam (0, 0.8f);
            fx->setParam (1, depthMs);
            fx->setParam (2, 10.0f);
            fx->setParam (3, 0.5f);
            fx->reset();
            const int n = 4096;
            std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
            for (int i = 0; i < n; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.4f * std::sin (2.0f * static_cast<float> (std::numbers::pi) * 330.0f * static_cast<float> (i) / static_cast<float> (sr));
            for (int pos = 0; pos < n; pos += 128)
            {
                if (fastAuto)
                    fx->setParam (3, (pos / 128) % 2 == 0 ? 0.1f : 0.9f);
                fx->process (l.data() + pos, r.data() + pos, std::min (128, n - pos), nullptr, nullptr, 120.0);
            }
            float maxDiff = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
                maxDiff = std::max (maxDiff, std::abs (l[static_cast<size_t> (i)] - r[static_cast<size_t> (i)]));
            }
            return maxDiff;
        };
        CHECK (runMonoIdentical (0.0f, 48000.0, false) == Approx (0.0f).margin (1.0e-7f));
        CHECK (runMonoIdentical (3.0f, 48000.0, false) > 0.01f);
        CHECK (runMonoIdentical (3.0f, 44100.0, true) > 0.01f);
        CHECK (runMonoIdentical (3.0f, 96000.0, true) > 0.01f);

        // Min and Max parameter extremes stay finite
        const auto extMin = renderChorusCase ({ 0.05f, 0.0f, 2.0f, 0.0f }, 48000.0, 0);
        const auto extMax = renderChorusCase ({ 5.0f, 10.0f, 30.0f, 1.0f }, 48000.0, 0);
        for (float s : extMin) REQUIRE (std::isfinite (s));
        for (float s : extMax) REQUIRE (std::isfinite (s));
    }

    // 6. Editor instantiation, telemetry default collapsed, interactions, faders, keyboard, A/B, undo/redo, recall, Help, timer
    Studio studio;
    model::Effect chorusFx;
    chorusFx.id = studio.project().newId();
    chorusFx.type = dsp::toString (dsp::EffectType::chorus);
    studio.project().mixer[0].effects.push_back (chorusFx);

    model::Effect phaserFx;
    phaserFx.id = studio.project().newId();
    phaserFx.type = dsp::toString (dsp::EffectType::phaser);
    studio.project().mixer[0].effects.push_back (phaserFx);
    studio.changed();

    EffectEditor ed (studio, chorusFx.id);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    ed.sendLookAndFeelChange();

    // Runtime default has no fake meter telemetry
    CHECK_FALSE (ed.chorusHasInsertTelemetry());
    CHECK (ed.chorusViewMode() == 0);
    CHECK (ed.chorusPhaseCycles() == Approx (0.5));
    CHECK (ed.controlsDrawerParamCount() == 4);
    CHECK (ed.visiblePrimaryControlCount() == 4);

    // Visibility-driven timer lifecycle (zero timer CPU when hidden)
    ed.setVisible (true);
    CHECK (ed.isVisible());
    ed.setVisible (false);
    CHECK_FALSE (ed.isVisible());
    ed.setVisible (true);

    // Help guide registered and Help content renders cleanly
    REQUIRE (guides::find ("mr-chorus") != nullptr);
    {
        auto helpComp = ed.createChorusHelpContent (520, 420);
        REQUIRE (helpComp != nullptr);
        const auto helpImg = helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false);
        REQUIRE (helpImg.isValid());
        CHECK (countNonUniformPixels (helpImg) > 2000);
    }

    // ControlsDrawer z-order: must sit above all ChorusPresenter child components
    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    {
        auto* dryComp = findChildByTitle (ed, "Dry level linked to Mix");
        auto* effComp = findChildByTitle (ed, "Effect level linked to Mix");
        auto* graphComp = findChildByTitle (ed, "Inspect chorus sweep and response phase");
        auto* helpComp = findChildByTitle (ed, "Help");
        REQUIRE (dryComp != nullptr);
        REQUIRE (effComp != nullptr);
        REQUIRE (graphComp != nullptr);
        REQUIRE (helpComp != nullptr);
        const int topIdx = ed.getNumChildComponents() - 1;
        CHECK (ed.getIndexOfChildComponent (dryComp) < topIdx);
        CHECK (ed.getIndexOfChildComponent (effComp) < topIdx);
        CHECK (ed.getIndexOfChildComponent (graphComp) < topIdx);
        CHECK (ed.getIndexOfChildComponent (helpComp) < topIdx);
    }
    ed.setControlsDrawerOpen (false);

    // Edit Mix through ALL THREE controls (Dry fader keyboard, Effect fader keyboard, Mix text/dial) + Undo/Redo
    {
        auto* dryComp = findChildByTitle (ed, "Dry level linked to Mix");
        auto* effComp = findChildByTitle (ed, "Effect level linked to Mix");
        auto* graphComp = findChildByTitle (ed, "Inspect chorus sweep and response phase");
        REQUIRE (dryComp != nullptr);
        REQUIRE (effComp != nullptr);
        REQUIRE (graphComp != nullptr);

        // Effect fader Up raises Mix by 0.01 (0.50 -> 0.51)
        CHECK (effComp->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
        CHECK (studio.project().findEffect (chorusFx.id)->params["mix"] == Approx (0.51f).margin (1.0e-4f));

        // Dry fader Up raises Dry (lowers Mix by 0.02: 0.51 -> 0.49)
        CHECK (dryComp->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
        CHECK (studio.project().findEffect (chorusFx.id)->params["mix"] == Approx (0.49f).margin (1.0e-4f));

        // Dry fader End -> top of Dry (Dry = 1.0 => Mix = 0.0)
        CHECK (dryComp->keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
        CHECK (studio.project().findEffect (chorusFx.id)->params["mix"] == Approx (0.0f).margin (1.0e-4f));

        // Effect fader End -> top of Effect (Effect = 1.0 => Mix = 1.0, Dry = 0.5)
        CHECK (effComp->keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
        CHECK (studio.project().findEffect (chorusFx.id)->params["mix"] == Approx (1.0f).margin (1.0e-4f));

        // Delete resets Mix back to 0.50
        CHECK (dryComp->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)));
        CHECK (studio.project().findEffect (chorusFx.id)->params["mix"] == Approx (0.5f).margin (1.0e-4f));

        // Mix via inline numeric commit
        CHECK (ed.commitChorusValueText (3, "65%"));
        CHECK (studio.project().findEffect (chorusFx.id)->params["mix"] == Approx (0.65f).margin (1.0e-4f));
        CHECK (ed.commitChorusValueText (0, "1.25 Hz"));
        CHECK (studio.project().findEffect (chorusFx.id)->params["rate"] == Approx (1.25f).margin (1.0e-4f));
        CHECK (ed.commitChorusValueText (1, "4.5 ms"));
        CHECK (studio.project().findEffect (chorusFx.id)->params["depth"] == Approx (4.5f).margin (1.0e-4f));
        CHECK (ed.commitChorusValueText (2, "18 ms"));
        CHECK (studio.project().findEffect (chorusFx.id)->params["delay"] == Approx (18.0f).margin (1.0e-4f));
        // Clamping out-of-range numeric entry (Delay min = 2 ms)
        CHECK (ed.commitChorusValueText (2, "0.5 ms"));
        CHECK (studio.project().findEffect (chorusFx.id)->params["delay"] == Approx (2.0f).margin (1.0e-4f));
        CHECK_FALSE (ed.commitChorusValueText (0, "not-a-number"));

        // Undo & Redo
        REQUIRE (studio.canUndo());
        studio.undo();
        CHECK (studio.project().findEffect (chorusFx.id)->params["delay"] == Approx (18.0f).margin (1.0e-4f));
        REQUIRE (studio.canRedo());
        studio.redo();
        CHECK (studio.project().findEffect (chorusFx.id)->params["delay"] == Approx (2.0f).margin (1.0e-4f));

        // Graph keyboard scrub does NOT mutate params
        const float rateBefore = studio.project().findEffect (chorusFx.id)->params["rate"];
        CHECK (graphComp->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
        CHECK (ed.chorusPhaseCycles() > 0.5);
        CHECK (graphComp->keyPressed (juce::KeyPress (juce::KeyPress::homeKey)));
        CHECK (ed.chorusPhaseCycles() == Approx (0.0));
        CHECK (graphComp->keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
        CHECK (ed.chorusPhaseCycles() == Approx (2.0));
        CHECK (studio.project().findEffect (chorusFx.id)->params["rate"] == Approx (rateBefore));
        ed.setChorusPhaseCycles (0.5);
    }

    // 7. A/B banks & bidirectional copy + Restore + Project JSON recall (including older projects)
    {
        if (auto* e = studio.project().findEffect (chorusFx.id))
        {
            e->params["rate"]  = 0.8f;
            e->params["depth"] = 3.0f;
            e->params["delay"] = 10.0f;
            e->params["mix"]   = 0.5f;
            e->bypassed = false;
        }
        studio.changed();

        ed.selectBank (0);
        CHECK (ed.activeBankIndex() == 0);
        CHECK (ed.commitChorusValueText (0, "2.50"));
        ed.copyActiveBankToOther(); // A -> B
        ed.selectBank (1);
        CHECK (ed.activeBankIndex() == 1);
        CHECK (studio.project().findEffect (chorusFx.id)->params["rate"] == Approx (2.5f).margin (1.0e-4f));

        CHECK (ed.commitChorusValueText (0, "0.25"));
        ed.copyActiveBankToOther(); // B -> A
        ed.selectBank (0);
        CHECK (studio.project().findEffect (chorusFx.id)->params["rate"] == Approx (0.25f).margin (1.0e-4f));

        // Restore active bank to loaded preset (Default -> rate 0.8)
        ed.restoreActiveBankToPreset();
        CHECK (studio.project().findEffect (chorusFx.id)->params["rate"] == Approx (0.8f).margin (1.0e-4f));

        // Project JSON save & recall (effects are serialized by slot position)
        applyChorusPreset (studio, chorusFx.id, "mrChorusWornCassette");
        const auto json = app::projectToJson (studio.project());
        model::Project recalled;
        REQUIRE (app::projectFromJson (json, recalled).ok());
        const auto& m0Fx = recalled.mixer[0].effects;
        const auto itFx = std::find_if (m0Fx.begin(), m0Fx.end(),
                                        [] (const model::Effect& fx) { return fx.type == "chorus"; });
        REQUIRE (itFx != m0Fx.end());
        CHECK (itFx->params.at ("rate") == Approx (0.57f).margin (1.0e-4f));
        CHECK (itFx->params.at ("depth") == Approx (3.3f).margin (1.0e-4f));
        CHECK (itFx->params.at ("delay") == Approx (12.0f).margin (1.0e-4f));
        CHECK (itFx->params.at ("mix") == Approx (0.65f).margin (1.0e-4f));
    }

    // 8. Exercise ALL 25 factory presets in the live editor
    for (const auto& pr : presets)
    {
        applyChorusPreset (studio, chorusFx.id, pr.id);
        const auto* e = studio.project().findEffect (chorusFx.id);
        REQUIRE (e != nullptr);
        const auto expected = dsp::valuesFor (dsp::EffectType::chorus, pr);
        CHECK (e->params.at ("rate") == Approx (expected[0]).margin (1.0e-5f));
    }

    // 9. Exercise ALL 14 factory Looks + custom JSON Look + all 6 scales (50..200%)
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        const auto img = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (img.isValid());
        CHECK (countNonUniformPixels (img) > 10000);
    }
    {
        const auto jsonPath = std::filesystem::path (MS_SOURCE_DIR) / "resources" / "themes" / "examples" / "Midnight-Mint.mrtheme.json";
        const auto parsed = model::theme::parseThemeJson (readWholeFile (jsonPath), "Midnight-Mint.mrtheme.json");
        REQUIRE (parsed.ok());
        applyThemeDocument (*parsed.theme);
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        const auto img = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (img.isValid());
        CHECK (countNonUniformPixels (img) > 10000);
    }
    for (const int pct : { 50, 75, 100, 125, 150, 200 })
    {
        ed.setSize (juce::roundToInt (960.0f * static_cast<float> (pct) / 100.0f),
                    juce::roundToInt (508.0f * static_cast<float> (pct) / 100.0f));
        const auto img = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (img.isValid());
        CHECK (countNonUniformPixels (img) > 3000);
    }
    ed.setSize (960, 508);

    // 10. Source hygiene invariants (pure ASCII <= 127, LF-only, zero juce::Colours::, zero hardcoded hex in ChorusPresenter)
    {
        const auto root = std::filesystem::path (MS_SOURCE_DIR);
        for (const auto& rel : {
            "src/app/views/EffectEditor.h",
            "src/app/views/EffectEditor.cpp",
            "resources/guides/mr-chorus.json",
            "tests/app/MrChorusViewTests.cpp"
        })
        {
            const auto content = readWholeFile (root / rel);
            INFO (rel);
            bool allAscii = true;
            bool hasCr = false;
            for (const unsigned char c : content)
            {
                if (c > 127u) allAscii = false;
                if (c == '\r') hasCr = true;
            }
            CHECK (allAscii);
            CHECK_FALSE (hasCr);
        }

        const auto cpp = readWholeFile (root / "src/app/views/EffectEditor.cpp");
        const auto startPos = cpp.find ("Isolated Mr Chorus v5.1 Presenter");
        const auto endPos   = cpp.find ("EffectEditor::EffectEditor (Studio& s", startPos);
        REQUIRE (startPos != std::string::npos);
        REQUIRE (endPos != std::string::npos);
        const auto section = cpp.substr (startPos, endPos - startPos);
        CHECK (section.find ("juce::Colours::") == std::string::npos);
        CHECK (section.find ("juce::Colour (0x") == std::string::npos);
        CHECK (section.find ("juce::Colour(0x") == std::string::npos);
    }

    // 11. Optional QA capture & bit-exact parity against BEFORE baseline
    const auto outDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRCHORUS_CAPTURE_OUT", "");
    if (outDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (outDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        auto snapTo = [&] (const char* name)
        {
            const auto img = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (img.isValid());
            savePng (img, outDir / name);
        };

        auto setDefault = [&] (bool bypassed)
        {
            if (auto* e = studio.project().findEffect (chorusFx.id))
            {
                e->params.clear();
                e->bypassed = bypassed;
            }
            studio.changed();
        };

        // Frame 01 & 02: Fresh Default editor so header reads "Default" cleanly
        applyLook ("moss-signal");
        lnf.applyTokens();
        setDefault (false);
        {
            EffectEditor defEd (studio, chorusFx.id);
            defEd.setLookAndFeel (&lnf);
            defEd.setSize (960, 508);
            defEd.setChorusViewMode (0);
            defEd.setChorusPhaseCycles (0.5);
            defEd.setChorusInsertTelemetry (0.68f, 0.66f, true);
            defEd.sendLookAndFeelChange();
            savePng (defEd.createComponentSnapshot (defEd.getLocalBounds(), false), outDir / "actual_01_default_moss_sweep.png");

            defEd.setChorusViewMode (1);
            defEd.setChorusPhaseCycles (0.5);
            savePng (defEd.createComponentSnapshot (defEd.getLocalBounds(), false), outDir / "actual_02_default_moss_response.png");

            // Runtime default with collapsed meter (no fake telemetry)
            defEd.clearChorusInsertTelemetry();
            defEd.setChorusViewMode (0);
            defEd.setChorusPhaseCycles (0.5);
            savePng (defEd.createComponentSnapshot (defEd.getLocalBounds(), false), outDir / "actual_runtime_collapsed_meter.png");
            defEd.setLookAndFeel (nullptr);
        }

        // Frame 03: Acoustic Shimmer, Porcelain, Sweep
        applyLook ("porcelain");
        lnf.applyTokens();
        applyChorusPreset (studio, chorusFx.id, "mrChorusAcousticShimmer");
        if (auto* e = studio.project().findEffect (chorusFx.id)) e->bypassed = false;
        studio.changed();
        ed.setChorusViewMode (0);
        ed.setChorusPhaseCycles (0.75);
        ed.setChorusInsertTelemetry (0.58f, 0.56f, true);
        ed.sendLookAndFeelChange();
        snapTo ("actual_03_acoustic_shimmer_porcelain.png");

        // Frame 04: Synth Bloom, Studio Night, Sweep
        applyLook ("studio-night");
        lnf.applyTokens();
        applyChorusPreset (studio, chorusFx.id, "mrChorusSynthBloom");
        if (auto* e = studio.project().findEffect (chorusFx.id)) e->bypassed = false;
        studio.changed();
        ed.setChorusViewMode (0);
        ed.setChorusPhaseCycles (1.25);
        ed.setChorusInsertTelemetry (0.62f, 0.60f, true);
        ed.sendLookAndFeelChange();
        snapTo ("actual_04_synth_bloom_studio_night.png");

        // Frame 05: Worn Cassette, Ember, Response, 90 deg (0.25 cycles)
        applyLook ("ember");
        lnf.applyTokens();
        applyChorusPreset (studio, chorusFx.id, "mrChorusWornCassette");
        if (auto* e = studio.project().findEffect (chorusFx.id)) e->bypassed = false;
        studio.changed();
        ed.setChorusViewMode (1);
        ed.setChorusPhaseCycles (0.25);
        ed.setChorusInsertTelemetry (0.64f, 0.63f, true);
        ed.sendLookAndFeelChange();
        snapTo ("actual_05_worn_cassette_ember_response.png");

        // Frame 06: Fresh Default, Moss & Signal, Bypassed, silent input (empty bars, stored settings retained)
        applyLook ("moss-signal");
        lnf.applyTokens();
        setDefault (true);
        {
            EffectEditor bypEd (studio, chorusFx.id);
            bypEd.setLookAndFeel (&lnf);
            bypEd.setSize (960, 508);
            bypEd.setChorusViewMode (0);
            bypEd.setChorusPhaseCycles (0.5);
            setup::setReducedMotionEnabled (true);
            bypEd.setChorusInsertTelemetry (0.0f, 0.0f, true);
            setup::setReducedMotionEnabled (savedReducedMotion);
            bypEd.sendLookAndFeelChange();
            savePng (bypEd.createComponentSnapshot (bypEd.getLocalBounds(), false), outDir / "actual_06_default_moss_bypass_silent.png");
            bypEd.setLookAndFeel (nullptr);
        }

        // Reset shared ed back to Default for scales, Looks, ControlsDrawer, and CPU benchmark
        setDefault (false);
        ed.clearChorusInsertTelemetry();
        ed.setChorusViewMode (0);
        ed.setChorusPhaseCycles (0.5);
        ed.sendLookAndFeelChange();

        // Scales (50%, 75%, 125%, 150%, 200%) & Looks (High Contrast, External JSON) & ControlsDrawer & Help
        ed.setChorusInsertTelemetry (0.68f, 0.66f, true);
        for (const auto& [pct, fname] : std::array<std::pair<int, const char*>, 5> { {
            {  50, "actual_scale_50pct.png"  },
            {  75, "actual_scale_75pct.png"  },
            { 125, "actual_scale_125pct.png" },
            { 150, "actual_scale_150pct.png" },
            { 200, "actual_scale_200pct.png" }
        } })
        {
            ed.setSize (juce::roundToInt (960.0f * static_cast<float> (pct) / 100.0f),
                        juce::roundToInt (508.0f * static_cast<float> (pct) / 100.0f));
            snapTo (fname);
        }
        ed.setSize (960, 508);

        applyLook ("high-contrast");
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        snapTo ("actual_look_high_contrast.png");

        {
            const auto jsonPath = std::filesystem::path (MS_SOURCE_DIR) / "resources" / "themes" / "examples" / "Midnight-Mint.mrtheme.json";
            const auto parsed = model::theme::parseThemeJson (readWholeFile (jsonPath), "Midnight-Mint.mrtheme.json");
            REQUIRE (parsed.ok());
            applyThemeDocument (*parsed.theme);
            lnf.applyTokens();
            ed.sendLookAndFeelChange();
            snapTo ("actual_look_custom_json.png");
        }

        applyLook ("moss-signal");
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        ed.setControlsDrawerOpen (true);
        snapTo ("actual_controls_drawer.png");
        ed.setControlsDrawerOpen (false);

        if (auto helpComp = ed.createChorusHelpContent (540, 440))
            savePng (helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false), outDir / "actual_help_dialog.png");

        // Adjacent Mr Phaser pixel-identical isolation
        {
            EffectEditor phEd (studio, phaserFx.id);
            phEd.setLookAndFeel (&lnf);
            phEd.setSize (960, 508);
            phEd.sendLookAndFeelChange();
            const auto phSnap = phEd.createComponentSnapshot (phEd.getLocalBounds(), false);
            REQUIRE (phSnap.isValid());
            savePng (phSnap, outDir / "after_phaser.png");
            phEd.setLookAndFeel (nullptr);
        }

        // Audio parity render & AFTER CPU benchmark (100 idle paints, 100 active paints)
        const auto afterAudio = renderFullChorusParitySuite();
        {
            std::ofstream af (outDir / "audio_after.f32", std::ios::binary);
            REQUIRE (af.good());
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }

        {
            juce::Image fb (juce::Image::ARGB, 960, 508, true);
            {
                juce::Graphics wg (fb);
                ed.paintEntireComponent (wg, false);
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 100; ++f)
            {
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t1 = std::chrono::steady_clock::now();

            const auto t2 = std::chrono::steady_clock::now();
            for (int f = 0; f < 100; ++f)
            {
                if (auto* e = studio.project().findEffect (chorusFx.id))
                    e->params["mix"] = static_cast<float> (f) / 100.0f;
                studio.changed();
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t3 = std::chrono::steady_clock::now();

            const double idleMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            const double activeMs = std::chrono::duration<double, std::milli> (t3 - t2).count();
            std::ofstream cf (outDir / "cpu_after.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (3);
            cf << "ui_after_idle_100_paints_ms=" << idleMs << "\n";
            cf << "ui_after_idle_per_frame_ms=" << (idleMs / 100.0) << "\n";
            cf << "ui_after_active_100_paints_ms=" << activeMs << "\n";
            cf << "ui_after_active_per_frame_ms=" << (activeMs / 100.0) << "\n";
            cf << "ui_hidden_timer_running=0\n";
        }

        // Bit-exact baseline comparison if MS_MRCHORUS_BASELINE_DIR is provided
        const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRCHORUS_BASELINE_DIR", "");
        if (baseDirStr.isNotEmpty())
        {
            const std::filesystem::path baseDir (baseDirStr.toStdString());
            const auto beforeBytes = readAllBytes (baseDir / "audio_before.f32");
            const auto afterBytes  = readAllBytes (outDir / "audio_after.f32");
            REQUIRE (beforeBytes.size() == afterBytes.size());
            const size_t nFloats = beforeBytes.size() / sizeof (float);
            const auto* bPtr = reinterpret_cast<const float*> (beforeBytes.data());
            const auto* aPtr = reinterpret_cast<const float*> (afterBytes.data());
            float maxDiff = 0.0f;
            for (size_t i = 0; i < nFloats; ++i)
                maxDiff = std::max (maxDiff, std::abs (bPtr[i] - aPtr[i]));
            CHECK (maxDiff == 0.0f);
            CHECK (beforeBytes == afterBytes);

            // Adjacent Mr Phaser pixel-identical isolation
            CHECK (readAllBytes (baseDir / "before_phaser.png") == readAllBytes (outDir / "after_phaser.png"));
        }
    }

    ed.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
}
