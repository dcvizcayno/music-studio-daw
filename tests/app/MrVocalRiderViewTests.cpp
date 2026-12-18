#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <VocalRiderOffline.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrVocalRiderView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/VocalRider.h>
#include <ms/model/Project.h>
#include <ms/model/Routing.h>
#include <ms/model/ThemeCodec.h>
#include <ms/model/VocalRiderModel.h>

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

namespace
{
    [[nodiscard]] float dbToLinLocal (float db) noexcept
    {
        return std::pow (10.0f, db * 0.05f);
    }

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

    void addVoicedSpan (std::vector<float>& buf, double sr, double startSec, double endSec, float rmsDbfs, double f0)
    {
        const int i0 = std::max (0, static_cast<int> (std::lround (startSec * sr)));
        const int i1 = std::min (static_cast<int> (buf.size()), static_cast<int> (std::lround (endSec * sr)));
        const float targetRms = dbToLinLocal (rmsDbfs);
        const float scale = targetRms / 0.7882f;
        const int fade = static_cast<int> (std::lround (0.015 * sr));
        for (int i = i0; i < i1; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            float env = 1.0f;
            if (i - i0 < fade) env = static_cast<float> (i - i0) / static_cast<float> (std::max (1, fade));
            if (i1 - i < fade) env = std::min (env, static_cast<float> (i1 - i) / static_cast<float> (std::max (1, fade)));
            const float s = static_cast<float> (std::sin (2.0 * std::numbers::pi * f0 * t)
                                                + 0.45 * std::sin (2.0 * std::numbers::pi * 2.0 * f0 * t)
                                                + 0.20 * std::sin (2.0 * std::numbers::pi * 3.0 * f0 * t));
            buf[static_cast<size_t> (i)] += env * scale * s;
        }
    }

    void addBreathSpan (std::vector<float>& buf, double sr, double startSec, double endSec, float rmsDbfs)
    {
        const int i0 = std::max (0, static_cast<int> (std::lround (startSec * sr)));
        const int i1 = std::min (static_cast<int> (buf.size()), static_cast<int> (std::lround (endSec * sr)));
        const float scale = dbToLinLocal (rmsDbfs) * 2.2f;
        std::uint32_t rng = 0x13579bdfu;
        float prev = 0.0f;
        for (int i = i0; i < i1; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float white = (static_cast<float> ((rng >> 8) & 0xffffffu) / 8388608.0f) - 1.0f;
            const float hf = white - 0.92f * prev;
            prev = white;
            buf[static_cast<size_t> (i)] += scale * hf;
        }
    }

    /** Deterministic 6-phrase vocal + backing analysis matching the 8-second visual structure
        of the Mr Vocal Rider v5.1 reference artwork (used for deterministic QA screenshot states). */
    dsp::vocalRider::AnalysisResult buildSixPhraseReferenceAnalysis (const dsp::vocalRider::Settings& s, bool withBacking)
    {
        constexpr double sr = 48000.0;
        constexpr double dur = 8.0;
        constexpr int total = static_cast<int> (sr * dur);
        std::vector<float> vocal (static_cast<size_t> (total), 0.0f);
        std::vector<float> music (static_cast<size_t> (total), 0.0f);

        // 6 distinct phrases with alternating quiet/loud phrasing + breaths in gaps
        const std::array<float, 6> phraseLevels {{ -28.0f, -15.5f, -23.5f, -13.5f, -26.5f, -17.0f }};
        for (int p = 0; p < 6; ++p)
        {
            const double p0 = static_cast<double> (p) * (dur / 6.0) + 0.08;
            const double p1 = static_cast<double> (p) * (dur / 6.0) + 1.08;
            addVoicedSpan (vocal, sr, p0, p1, phraseLevels[static_cast<size_t> (p)], 210.0 + 18.0 * static_cast<double> (p % 3));
            addBreathSpan (vocal, sr, p1 + 0.06, p1 + 0.17, -36.0f);
        }
        if (withBacking)
        {
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const float db = -22.0f + 2.0f * static_cast<float> (std::sin (t * 1.7)) + 1.0f * static_cast<float> (std::cos (t * 3.1));
                music[static_cast<size_t> (i)] = dbToLinLocal (db) * static_cast<float> (std::sin (2.0 * std::numbers::pi * 130.0 * t));
            }
        }
        return dsp::vocalRider::analyzeOffline (vocal.data(), vocal.data(), total,
                                                withBacking ? music.data() : nullptr,
                                                withBacking ? music.data() : nullptr,
                                                withBacking ? total : 0, sr, s);
    }

    /** Exact same legacy DSP parity render suite used to capture baseline/audio_before.f32. */
    std::vector<float> renderMrVocalRiderLegacyParitySuite (double sr = 48000.0)
    {
        const int frames = static_cast<int> (sr * 1.5);
        std::vector<float> baseVocalL (static_cast<size_t> (frames), 0.0f);
        std::vector<float> baseVocalR (static_cast<size_t> (frames), 0.0f);
        std::vector<float> baseMusicL (static_cast<size_t> (frames), 0.0f);
        std::vector<float> baseMusicR (static_cast<size_t> (frames), 0.0f);

        addVoicedSpan (baseVocalL, sr, 0.05, 0.50, -24.0f, 250.0);
        addBreathSpan (baseVocalL, sr, 0.75, 0.90, -28.0f);
        addVoicedSpan (baseVocalL, sr, 0.95, 1.45, -12.0f, 330.0);
        for (int i = 0; i < frames; ++i)
            baseVocalR[static_cast<size_t> (i)] = 0.96f * baseVocalL[static_cast<size_t> (i)];

        addVoicedSpan (baseMusicL, sr, 0.00, 0.75, -20.0f, 130.0);
        addVoicedSpan (baseMusicL, sr, 0.75, 1.50, -14.0f, 130.0);
        baseMusicR = baseMusicL;

        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames) * 24u);

        auto runCase = [&] (const std::vector<std::pair<int, float>>& overrides, bool withSidechain, bool silentInput)
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrVocalRider);
            REQUIRE (fx != nullptr);
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrVocalRider);
            for (size_t i = 0; i < sp.size(); ++i)
                fx->setParam (static_cast<int> (i), sp[i].defaultValue);
            for (const auto& [idx, val] : overrides)
                fx->setParam (idx, val);
            fx->prepare (sr, 256);
            fx->reset();

            std::vector<float> l = silentInput ? std::vector<float> (static_cast<size_t> (frames), 0.0f) : baseVocalL;
            std::vector<float> r = silentInput ? std::vector<float> (static_cast<size_t> (frames), 0.0f) : baseVocalR;

            for (int pos = 0; pos < frames; pos += 256)
            {
                const int n = std::min (256, frames - pos);
                const float* scL = withSidechain ? (baseMusicL.data() + pos) : nullptr;
                const float* scR = withSidechain ? (baseMusicR.data() + pos) : nullptr;
                fx->process (l.data() + pos, r.data() + pos, n, scL, scR, 120.0);
            }
            for (int i = 0; i < frames; i += 8)
            {
                out.push_back (l[static_cast<size_t> (i)]);
                out.push_back (r[static_cast<size_t> (i)]);
            }
        };

        runCase ({}, false, false);
        runCase ({ { dsp::vocalRider::rideGainIndex, 2.5f }, { dsp::vocalRider::modeIndex, 0.0f } }, false, false);
        runCase ({ { dsp::vocalRider::rideGainIndex, -2.0f }, { dsp::vocalRider::modeIndex, 0.0f } }, false, false);
        for (const auto& preset : dsp::builtInPresets (dsp::EffectType::mrVocalRider))
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrVocalRider, preset);
            std::vector<std::pair<int, float>> ov;
            for (size_t i = 0; i < vals.size(); ++i)
                ov.emplace_back (static_cast<int> (i), vals[i]);
            runCase (ov, true, false);
        }
        runCase ({ { dsp::vocalRider::modeIndex, 1.0f }, { dsp::vocalRider::sensitivityIndex, 80.0f }, { dsp::vocalRider::smoothingIndex, 80.0f } }, false, false);
        runCase ({ { dsp::vocalRider::modeIndex, 0.0f } }, true, true);
        runCase ({ { dsp::vocalRider::modeIndex, 1.0f } }, true, true);

        dsp::vocalRider::Settings s;
        s.targetDb = 0.0f;
        s.maxUpDb = 3.0f;
        s.maxDownDb = 3.0f;
        s.sensitivity = 0.80f;
        s.smoothingMs = 120.0f;
        s.pauseThresholdDb = -42.0f;
        s.breathProtect = true;
        s.edgeFadeMs = 60.0f;
        for (bool useMusic : { false, true })
        {
            const auto res = dsp::vocalRider::analyzeOffline (
                baseVocalL.data(), baseVocalR.data(), frames,
                useMusic ? baseMusicL.data() : nullptr,
                useMusic ? baseMusicR.data() : nullptr,
                useMusic ? frames : 0, sr, s);
            REQUIRE (res.valid);
            const auto curve = dsp::vocalRider::buildCurve (res);
            std::vector<float> pvL (static_cast<size_t> (frames), 0.0f);
            std::vector<float> pvR (static_cast<size_t> (frames), 0.0f);
            dsp::vocalRider::renderPreview (baseVocalL.data(), baseVocalR.data(), pvL.data(), pvR.data(), frames, sr, 0.0, curve);
            for (int i = 0; i < frames; i += 8)
            {
                out.push_back (pvL[static_cast<size_t> (i)]);
                out.push_back (pvR[static_cast<size_t> (i)]);
            }
        }
        return out;
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrVocalRider);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrVocalRider);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = std::find_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        const auto vals = dsp::valuesFor (dsp::EffectType::mrVocalRider, *it);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        e->bypassed = false;
        e->pluginState = {};
        studio.changed();
    }

    std::filesystem::path captureDirFromEnv()
    {
        if (const char* env = std::getenv ("MS_MRVOCALRIDER_CAPTURE_DIR"))
            if (*env != '\0')
                return std::filesystem::path (env);
        return {};
    }
}

TEST_CASE ("MrVocalRider v5.1: legacy DSP render parity (maxDiff == 0.0) and zero latency", "[ui][v51][mrVocalRider][parity]")
{
    auto fx = dsp::createEffect (dsp::EffectType::mrVocalRider);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 256);
    CHECK (fx->latencySamples() == 0);

    const auto runA = renderMrVocalRiderLegacyParitySuite (48000.0);
    const auto runB = renderMrVocalRiderLegacyParitySuite (48000.0);
    REQUIRE (runA.size() == runB.size());
    float detDiff = 0.0f;
    for (size_t i = 0; i < runA.size(); ++i)
        detDiff = std::max (detDiff, std::abs (runA[i] - runB[i]));
    REQUIRE (detDiff == 0.0f);

    const auto capDir = captureDirFromEnv();
    if (! capDir.empty())
    {
        const auto baselineFile = capDir / "baseline" / "audio_before.f32";
        if (std::filesystem::exists (baselineFile))
        {
            std::ifstream in (baselineFile, std::ios::binary);
            REQUIRE (in.good());
            std::vector<float> baseline (runA.size(), 0.0f);
            in.read (reinterpret_cast<char*> (baseline.data()),
                     static_cast<std::streamsize> (baseline.size() * sizeof (float)));
            REQUIRE (in.gcount() == static_cast<std::streamsize> (baseline.size() * sizeof (float)));

            float maxDiff = 0.0f;
            for (size_t i = 0; i < runA.size(); ++i)
                maxDiff = std::max (maxDiff, std::abs (runA[i] - baseline[i]));

            const auto actualDir = capDir / "actual";
            std::filesystem::create_directories (actualDir);
            std::ofstream report (actualDir / "parity_summary.txt", std::ios::binary);
            report << "sampleCount=" << runA.size() << "\n"
                   << "maxDiff=" << std::scientific << std::setprecision (9) << maxDiff << "\n"
                   << "latencySamples=" << fx->latencySamples() << "\n";
            REQUIRE (maxDiff == 0.0f);
        }
    }
}

TEST_CASE ("MrVocalRider v5.1: UI controls, workflows, commit destinations, undo, never-double-apply, overlays and Looks", "[ui][v51][mrVocalRider]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("studio-night");
    lnf.applyTokens();

    Studio studio;
    auto& proj = studio.project();
    while (proj.mixer.size() < 4)
        proj.mixer.push_back (model::MixerChannel {});
    proj.mixer[1].name = "Lead Vocal";
    proj.mixer[2].name = "Instrumental";
    proj.mixer[3].name = "Vocal Bus";
    REQUIRE (model::routing::setOutput (proj, 1, 3));
    const auto fxId = proj.addEffect (1, "mrVocalRider");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrVocalRiderView view (studio, fxId);
    view.setVisible (true);
    view.setSize (960, 508);
    view.resized();

    // 1. Controls drawer exposes all 11 parameters; 0..8 preserved identically
    CHECK (view.controlsDrawerParamCount() == 11);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);

    // 2. Non-modal in-editor Help overlay reads mr-vocal-rider guide (zero native DialogWindow)
    CHECK_FALSE (view.isHelpOverlayOpen());
    view.showHelp();
    CHECK (view.isHelpOverlayOpen());
    view.setHelpOverlayOpen (false);
    CHECK_FALSE (view.isHelpOverlayOpen());

    // 3. Lead-fed bus rejected by setBackingSelection
    view.setBackingSelection (3);
    CHECK (view.backingSelection() != 3);
    view.setBackingSelection (2);
    CHECK (view.backingSelection() == 2);

    // 4. Link range mirrors Max up -> Max down in 1 Undo step & restores asymmetric preset
    CHECK_FALSE (view.isLinkRangeEnabled());
    REQUIRE (view.commitValueText (dsp::vocalRider::maxUpIndex, "4.5"));
    REQUIRE (view.commitValueText (dsp::vocalRider::maxDownIndex, "-2.5"));
    CHECK (studio.project().findEffect (fxId)->params["maxUp"] == Approx (4.5f));
    CHECK (studio.project().findEffect (fxId)->params["maxDown"] == Approx (2.5f));
    view.setLinkRange (true);
    CHECK (view.isLinkRangeEnabled());
    CHECK (studio.project().findEffect (fxId)->params["maxDown"] == Approx (4.5f));
    REQUIRE (view.commitValueText (dsp::vocalRider::maxUpIndex, "6.0"));
    CHECK (studio.project().findEffect (fxId)->params["maxUp"] == Approx (6.0f));
    CHECK (studio.project().findEffect (fxId)->params["maxDown"] == Approx (6.0f));
    REQUIRE (studio.undo());
    CHECK (studio.project().findEffect (fxId)->params["maxUp"] == Approx (4.5f));
    CHECK (studio.project().findEffect (fxId)->params["maxDown"] == Approx (4.5f));

    // 5. Speed shortcuts edit continuous smoothing parameter; direct numeric entry handles outputDb & musicSense
    view.setMode (true);
    CHECK (view.isRealTimeMode());
    view.setSpeedShortcut (0);
    CHECK (studio.project().findEffect (fxId)->params["smoothing"] == Approx (70.0f));
    view.setSpeedShortcut (2);
    CHECK (studio.project().findEffect (fxId)->params["smoothing"] == Approx (240.0f));
    view.setSpeedShortcut (1);
    CHECK (studio.project().findEffect (fxId)->params["smoothing"] == Approx (140.0f));

    REQUIRE (view.commitValueText (dsp::vocalRider::outputDbIndex, "+2.5 dB"));
    CHECK (studio.project().findEffect (fxId)->params["outputDb"] == Approx (2.5f));
    REQUIRE (view.commitValueText (dsp::vocalRider::musicSenseIndex, "55%"));
    CHECK (studio.project().findEffect (fxId)->params["musicSense"] == Approx (55.0f));
    REQUIRE (view.commitValueText (dsp::vocalRider::outputDbIndex, "0"));
    REQUIRE (view.commitValueText (dsp::vocalRider::musicSenseIndex, "100"));

    // 6. Ride / Idle monitor toggle
    CHECK (view.isMonitorEnabled());
    view.setMonitorEnabled (false);
    CHECK_FALSE (view.isMonitorEnabled());
    CHECK (studio.project().findEffect (fxId)->pluginState.str() == "monitor=0");
    view.setMonitorEnabled (true);
    CHECK (view.isMonitorEnabled());

    // 7. Write-to-curve capture arms cleanly, disarms on mode switch, never mutates automation directly
    CHECK_FALSE (view.isWriteCapturing());
    view.toggleWriteCapture();
    CHECK (view.isWriteCapturing());
    view.setMode (false);
    CHECK_FALSE (view.isWriteCapturing());

    // 8. Inject 6-phrase draft -> test reversible phrase trim, rejection, PhraseListOverlay, Auto Target,
    //    AND both commit destinations + conflict policies + 1-step Undo + never-double-apply!
    dsp::vocalRider::Settings s;
    s.maxUpDb = 3.0f;
    s.maxDownDb = 3.0f;
    auto sixRes = buildSixPhraseReferenceAnalysis (s, true);
    REQUIRE (sixRes.valid);
    REQUIRE (sixRes.phrases.size() >= 6);
    view.injectAnalysisForPreview (sixRes, 2.36, true, true);
    CHECK (view.phraseCount() >= 6);
    CHECK (view.isPreviewOn());

    view.setPhraseListOpen (true);
    CHECK (view.isPhraseListOpen());
    view.setPhraseTrimDb (2, 1.5f);
    CHECK (view.currentAnalysis().phrases[2].trimDb == Approx (1.5f));
    view.setPhraseAccepted (2, false);
    CHECK_FALSE (view.currentAnalysis().phrases[2].accepted);
    view.setPhraseAccepted (2, true);
    CHECK (view.currentAnalysis().phrases[2].trimDb == Approx (1.5f)); // Reversible restore!
    view.resetPhraseTrim (2);
    CHECK (view.currentAnalysis().phrases[2].trimDb == Approx (0.0f));
    view.setPhraseListOpen (false);

    // Auto target returns valid voiced estimate
    CHECK (view.triggerAutoTarget());

    // Commit Destination A: Rider gain lane (1-step Undo verified!)
    view.setDestination (0);
    view.applyAcceptedPhrases (model::vocalRider::CommitConflictPolicy::replaceRange);
    const auto* riderLane = studio.project().findLaneFor (model::AutomationTarget::effectParam, 1, fxId, "rideGain");
    REQUIRE (riderLane != nullptr);
    REQUIRE (riderLane->enabled);
    REQUIRE (! riderLane->points.empty());
    CHECK (studio.project().findEffect (fxId)->params["mode"] == Approx (0.0f));
    CHECK_FALSE (view.isPreviewOn());

    // Undo restores pre-commit state in 1 step
    REQUIRE (studio.undo());
    const auto* undoneLane = studio.project().findLaneFor (model::AutomationTarget::effectParam, 1, fxId, "rideGain");
    CHECK ((undoneLane == nullptr || undoneLane->points.empty()));

    // Commit to Rider gain lane again, then switch to Channel volume -> MUST disable previous rideGain lane & zero rideGain!
    view.injectAnalysisForPreview (sixRes, 2.36, true, true);
    view.setDestination (0);
    view.applyAcceptedPhrases (model::vocalRider::CommitConflictPolicy::replaceRange);
    REQUIRE (studio.project().findLaneFor (model::AutomationTarget::effectParam, 1, fxId, "rideGain")->enabled);

    view.injectAnalysisForPreview (sixRes, 2.36, true, true);
    view.setDestination (1);
    view.applyAcceptedPhrases (model::vocalRider::CommitConflictPolicy::replaceRange);
    const auto* volLane = studio.project().findLaneFor (model::AutomationTarget::volume, 1, model::invalidId, "");
    REQUIRE (volLane != nullptr);
    REQUIRE (volLane->enabled);
    REQUIRE (! volLane->points.empty());
    CHECK (studio.project().findEffect (fxId)->params["mode"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fxId)->params["rideGain"] == Approx (0.0f));
    // CRITICAL SAFETY INVARIANT: previously active rideGain lane disabled so double-application is impossible!
    CHECK_FALSE (studio.project().findLaneFor (model::AutomationTarget::effectParam, 1, fxId, "rideGain")->enabled);

    // 1-step Undo restores previous rideGain lane enabled and removes volume commit
    REQUIRE (studio.undo());
    CHECK (studio.project().findLaneFor (model::AutomationTarget::effectParam, 1, fxId, "rideGain")->enabled);

    // 9. Render across all 14 factory Looks + High Contrast + 50%/100%/150%/200% zoom + custom JSON Look
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (img) > 10000);
    }

    for (const float scale : { 0.5f, 1.0f, 1.5f, 2.0f })
    {
        const int w = juce::roundToInt (960.0f * scale);
        const int h = juce::roundToInt (508.0f * scale);
        view.setSize (w, h);
        view.resized();
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (img) > 1000);
    }

    // Custom JSON Look test
    auto customDoc = lookToThemeDocument (factoryLooks().front());
    customDoc.id = "custom-qa-test";
    customDoc.name = "Custom QA";
    applyThemeDocument (customDoc);
    lnf.applyTokens();
    view.setSize (960, 508);
    view.resized();
    {
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (img) > 10000);
    }

    // 10. Capture all 6 SVG reference states + 100-paint CPU benchmark (gated behind MS_MRVOCALRIDER_CAPTURE_DIR)
    const auto capDir = captureDirFromEnv();
    if (! capDir.empty())
    {
        const auto actualDir = capDir / "actual";
        std::filesystem::create_directories (actualDir);

        // Reset clean project for screenshots
        Studio capStudio;
        auto& cp = capStudio.project();
        while (cp.mixer.size() < 3)
            cp.mixer.push_back (model::MixerChannel {});
        cp.mixer[1].name = "Lead Vocal";
        cp.mixer[2].name = "Instrumental";
        const auto capFxId = cp.addEffect (1, "mrVocalRider");
        capStudio.changed();

        MrVocalRiderView capView (capStudio, capFxId);
        capView.setVisible (true);
        capView.setSize (960, 508);
        capView.resized();
        auto captureState = [&] (const char* filename)
        {
            const auto img = capView.createComponentSnapshot (capView.getLocalBounds(), false);
            CHECK (countNonUniformPixels (img) > 10000);
            savePng (img, actualDir / filename);
        };

        // Frame 01: Written Curve / Gentle +-3 dB Ride (Studio Night)
        applyLook ("studio-night");
        lnf.applyTokens();
        applyPresetToEffect (capStudio, capFxId, "mrVocalRiderGentle3dB");
        capView.setBackingSelection (vocalRiderOffline::backingAutoInstrumental);
        capView.setDestination (0);
        capView.setLinkRange (false);
        {
            dsp::vocalRider::Settings fs;
            fs.targetDb = 0.0f; fs.maxUpDb = 3.0f; fs.maxDownDb = 3.0f; fs.sensitivity = 0.65f; fs.smoothingMs = 140.0f; fs.pauseThresholdDb = -42.0f;
            auto res = buildSixPhraseReferenceAnalysis (fs, true);
            dsp::vocalRider::Telemetry t;
            t.vocalPeakDb = -18.0f; t.outputPeakDb = -20.0f;
            capView.injectTelemetryForPreview (t, {}, 2.36);
            capView.injectAnalysisForPreview (res, 2.36, true, true);
            capView.setSelectedPhrase (-1);
            captureState ("frame_01.png");
        }

        // 100-paint CPU benchmark (matching baseline Studio Night 960x508)
        {
            juce::Image benchImg (juce::Image::ARGB, 960, 508, true);
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i)
            {
                juce::Graphics g (benchImg);
                capView.paintEntireComponent (g, true);
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double totalMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            std::ofstream cpu (actualDir / "cpu_after.txt", std::ios::binary);
            cpu << std::fixed << std::setprecision (3)
                << "paints=100\n"
                << "totalMs=" << totalMs << "\n"
                << "avgMs=" << (totalMs / 100.0) << "\n";
        }

        // Frame 02: Real-Time Ride / Dynamic Chorus Lift (Moss & Signal)
        applyLook ("moss-signal");
        lnf.applyTokens();
        applyPresetToEffect (capStudio, capFxId, "mrVocalRiderChorusLift");
        capStudio.project().findEffect (capFxId)->sidechain = 2;
        capStudio.changed();
        {
            dsp::vocalRider::Settings fs;
            fs.targetDb = 1.0f; fs.maxUpDb = 4.5f; fs.maxDownDb = 3.0f; fs.sensitivity = 0.70f; fs.smoothingMs = 130.0f; fs.pauseThresholdDb = -42.0f;
            auto res = buildSixPhraseReferenceAnalysis (fs, true);
            const auto curve = dsp::vocalRider::buildCurve (res);
            std::vector<dsp::vocalRider::HistoryPoint> hist;
            for (size_t i = 0; i < res.frames.size(); i += 2)
            {
                const auto& fr = res.frames[i];
                dsp::vocalRider::HistoryPoint hp;
                hp.timeSec = fr.timeSec;
                hp.beat = capStudio.project().beatAt (fr.timeSec);
                hp.vocalDb = fr.vocalDb;
                hp.gainDb = dsp::vocalRider::evaluateCurveDb (curve, fr.timeSec);
                hp.outputDb = fr.vocalDb <= -95.0f ? -96.0f : (fr.vocalDb + hp.gainDb);
                hp.musicDb = -24.4f;
                hp.isPause = fr.isPause;
                hp.isBreath = fr.isBreath;
                hp.playing = true;
                hist.push_back (hp);
            }
            dsp::vocalRider::Telemetry t;
            t.appliedGainDb = 3.2f;
            t.vocalLevelDb = -24.0f;
            t.outputLevelDb = -20.8f;
            t.vocalPeakDb = -19.0f;
            t.outputPeakDb = -16.0f;
            t.musicLevelDb = -24.4f;
            t.realTimeActive = true;
            t.hasSidechain = true;
            t.musicActive = true;
            t.holdingPause = false;
            capView.injectTelemetryForPreview (t, hist, 5.76);
            captureState ("frame_02.png");
        }

        // Frame 03: Phrase review / Pop Lead Lock (Afterglow), Phrase 03 skipped, Phrase 04 selected
        applyLook ("afterglow");
        lnf.applyTokens();
        applyPresetToEffect (capStudio, capFxId, "mrVocalRiderPopLead");
        capView.setDestination (1);
        capView.setBackingSelection (vocalRiderOffline::backingAutoInstrumental);
        {
            dsp::vocalRider::Settings fs;
            fs.targetDb = 1.0f; fs.maxUpDb = 4.5f; fs.maxDownDb = 4.5f; fs.sensitivity = 0.80f; fs.smoothingMs = 100.0f; fs.pauseThresholdDb = -40.0f;
            auto res = buildSixPhraseReferenceAnalysis (fs, true);
            if (res.phrases.size() >= 4)
                res.phrases[2].accepted = false;
            dsp::vocalRider::Telemetry t;
            t.vocalPeakDb = -12.0f; t.outputPeakDb = -14.5f;
            capView.injectTelemetryForPreview (t, {}, 4.52);
            capView.injectAnalysisForPreview (res, 4.52, true, true);
            capView.setSelectedPhrase (3);
            captureState ("frame_03.png");
        }

        // Frame 04: Solo / Intimate Acoustic (Porcelain light Look), Linked limits
        applyLook ("porcelain");
        lnf.applyTokens();
        applyPresetToEffect (capStudio, capFxId, "mrVocalRiderIntimateAcoustic");
        capView.setBackingSelection (vocalRiderOffline::backingNone);
        capView.setDestination (1);
        capView.setLinkRange (true);
        {
            dsp::vocalRider::Settings fs;
            fs.targetDb = 0.0f; fs.maxUpDb = 2.5f; fs.maxDownDb = 2.5f; fs.sensitivity = 0.50f; fs.smoothingMs = 240.0f; fs.pauseThresholdDb = -46.0f;
            auto res = buildSixPhraseReferenceAnalysis (fs, false);
            dsp::vocalRider::Telemetry t;
            t.vocalPeakDb = -25.0f; t.outputPeakDb = -23.0f;
            capView.injectTelemetryForPreview (t, {}, 0.61);
            capView.injectAnalysisForPreview (res, 0.61, true, true);
            capView.setSelectedPhrase (-1);
            captureState ("frame_04.png");
        }

        // Frame 05: Read / Rap Consistency (Ember)
        applyLook ("ember");
        lnf.applyTokens();
        applyPresetToEffect (capStudio, capFxId, "mrVocalRiderRapConsistent");
        capView.setLinkRange (false);
        capView.setBackingSelection (vocalRiderOffline::backingAutoInstrumental);
        capView.setDestination (1);
        {
            dsp::vocalRider::Settings fs;
            fs.targetDb = 1.5f; fs.maxUpDb = 4.0f; fs.maxDownDb = 3.5f; fs.sensitivity = 0.75f; fs.smoothingMs = 70.0f; fs.pauseThresholdDb = -38.0f;
            auto res = buildSixPhraseReferenceAnalysis (fs, true);
            const auto curve = dsp::vocalRider::buildCurve (res);
            // Commit a real rideGain lane so READ state is genuine
            const auto laneId = capStudio.project().addAutomationLane (model::AutomationTarget::effectParam, 1, capFxId, "rideGain");
            auto* lane = capStudio.project().findLane (laneId);
            lane->enabled = true;
            lane->points = vocalRiderOffline::curveToAutomationPoints (capStudio.project(), curve);
            capStudio.changed();

            dsp::vocalRider::Telemetry t;
            t.appliedGainDb = 3.2f;
            t.vocalPeakDb = -22.0f;
            t.outputPeakDb = -18.8f;
            capView.injectTelemetryForPreview (t, {}, 5.87);
            capView.injectAnalysisForPreview (res, 5.87, false, false);
            captureState ("frame_05.png");
        }

        // Frame 06: Before analysis / Written Curve (High Contrast)
        applyLook ("high-contrast");
        lnf.applyTokens();
        if (const auto* lane = capStudio.project().findLaneFor (model::AutomationTarget::effectParam, 1, capFxId, "rideGain"))
            if (auto* mutLane = capStudio.project().findLane (lane->id))
                mutLane->enabled = false;
        applyPresetToEffect (capStudio, capFxId, "mrVocalRiderGentle3dB");
        capView.setBackingSelection (vocalRiderOffline::backingAutoInstrumental);
        capView.setDestination (1);
        capView.cancelDraft();
        {
            dsp::vocalRider::Telemetry t;
            t.appliedGainDb = 0.0f;
            t.vocalPeakDb = -28.0f;
            t.outputPeakDb = -28.0f;
            capView.injectTelemetryForPreview (t, {}, 1.08);
            capView.injectAnalysisForPreview ({}, 1.08, false, false);
            captureState ("frame_06.png");
        }
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("MrVocalRider v5.1: source hygiene (zero juce::Colours::, zero hardcoded hex, pure ASCII, LF-only, zero DialogWindow)", "[ui][v51][mrVocalRider][hygiene]")
{
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    const std::vector<std::filesystem::path> files {
        srcRoot / "src/dsp/include/ms/dsp/VocalRider.h",
        srcRoot / "src/dsp/src/VocalRider.cpp",
        srcRoot / "src/model/include/ms/model/VocalRiderModel.h",
        srcRoot / "src/model/src/VocalRiderModel.cpp",
        srcRoot / "src/app/VocalRiderOffline.h",
        srcRoot / "src/app/VocalRiderOffline.cpp",
        srcRoot / "src/app/views/MrVocalRiderView.h",
        srcRoot / "src/app/views/MrVocalRiderView.cpp",
        srcRoot / "resources/guides/mr-vocal-rider.json"
    };

    for (const auto& f : files)
    {
        INFO ("Checking file: " << f.string());
        const auto text = readWholeFile (f);
        CHECK (text.find ('\r') == std::string::npos); // LF-only
        for (unsigned char c : text)
            CHECK (c <= 127u); // Pure ASCII

        if (f.extension() == ".h" || f.extension() == ".cpp")
        {
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        }
    }

    const auto viewCpp = readWholeFile (srcRoot / "src/app/views/MrVocalRiderView.cpp");
    CHECK (viewCpp.find ("DialogWindow") == std::string::npos);
}
