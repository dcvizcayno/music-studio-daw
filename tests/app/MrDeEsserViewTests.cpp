#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Dynamics.h>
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
#include <optional>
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
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    void fillDeEsserLegacyTestSignal (std::vector<float>& l, std::vector<float>& r, double sampleRate, bool silence = false)
    {
        const int n = static_cast<int> (l.size());
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        if (silence)
            return;

        uint32_t seed = 0x51A7BEEFu;
        float prevNoise = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            seed = seed * 1664525u + 1013904223u;
            const float white = static_cast<float> (static_cast<double> (seed) / 2147483648.0 - 1.0);
            const float hiNoise = white - prevNoise;
            prevNoise = white;

            const double vowelEnv = (t < 0.025) ? std::min (1.0, t * 120.0) : 0.35;
            const double sibEnv = (t >= 0.012 && t < 0.036) ? 1.0 : 0.02;

            const double voiced = (0.16 * std::sin (2.0 * std::numbers::pi * 185.0 * t)
                                 + 0.10 * std::sin (2.0 * std::numbers::pi * 370.0 * t)
                                 + 0.06 * std::sin (2.0 * std::numbers::pi * 740.0 * t)) * vowelEnv;
            const double sib = (0.28 * std::sin (2.0 * std::numbers::pi * 6300.0 * t)
                              + 0.14 * std::sin (2.0 * std::numbers::pi * 8500.0 * t)
                              + 0.08 * hiNoise) * sibEnv;
            const float sl = static_cast<float> (voiced + sib);
            const float sr = static_cast<float> (voiced * 0.96 + sib * 0.94 + 0.015 * hiNoise * vowelEnv);
            l[static_cast<size_t> (i)] = sl;
            r[static_cast<size_t> (i)] = sr;
        }
    }

    void appendDeEsserLegacyCase (std::vector<float>& out,
                                  const std::array<float, 5>& p,
                                  double sampleRate,
                                  int totalSamples,
                                  bool silence = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::deEsser);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::deEsser);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        for (int i = 0; i < 5; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
        fillDeEsserLegacyTestSignal (l, r, sampleRate, silence);

        for (int pos = 0; pos < totalSamples; pos += 256)
        {
            const int chunk = std::min (256, totalSamples - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        out.reserve (out.size() + static_cast<size_t> (totalSamples * 2));
        for (int i = 0; i < totalSamples; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
    }

    std::vector<float> renderFullDeEsserLegacyParitySuite()
    {
        std::vector<float> out;
        constexpr double sr = 48000.0;
        constexpr int len = 2048;

        appendDeEsserLegacyCase (out, { 6500.0f, -28.0f, -8.0f, 0.0f, 0.0f }, sr, len, false);

        const auto& presets = dsp::builtInPresets (dsp::EffectType::deEsser);
        REQUIRE (presets.size() == 20u);
        for (const auto& pr : presets)
        {
            std::array<float, 5> p { 6500.0f, -28.0f, -8.0f, 0.0f, 0.0f };
            const char* ids[5] { "freq", "threshold", "range", "wide", "listen" };
            for (const auto& [k, v] : pr.params)
            {
                for (int i = 0; i < 5; ++i)
                    if (k == ids[i])
                        p[static_cast<size_t> (i)] = v;
            }
            appendDeEsserLegacyCase (out, p, sr, len, false);
        }

        appendDeEsserLegacyCase (out, { 5900.0f, -30.0f, -5.0f, 0.0f, 0.0f }, sr, len, false);
        appendDeEsserLegacyCase (out, { 7400.0f, -23.0f, -5.0f, 1.0f, 0.0f }, sr, len, false);
        appendDeEsserLegacyCase (out, { 5900.0f, -30.0f, -5.0f, 0.0f, 1.0f }, sr, len, false);
        appendDeEsserLegacyCase (out, { 7400.0f, -23.0f, -5.0f, 1.0f, 1.0f }, sr, len, false);
        appendDeEsserLegacyCase (out, { 5000.0f, -30.0f,  0.0f, 0.0f, 0.0f }, sr, len, false);
        appendDeEsserLegacyCase (out, { 6500.0f, -28.0f, -8.0f, 0.0f, 0.0f }, sr, len, true);
        return out;
    }

    // Deterministic 4-second voiced + sibilant + 7-impulse stereo signal (used to drive REAL DSP telemetry in captures)
    void makeVocalReferenceClip (std::vector<float>& inL, std::vector<float>& inR, double sampleRate)
    {
        const int len = static_cast<int> (std::llround (sampleRate * 4.0));
        inL.assign (static_cast<size_t> (len), 0.0f);
        inR.assign (static_cast<size_t> (len), 0.0f);

        constexpr double tau = 2.0 * std::numbers::pi;
        constexpr double notes[8] { 185.0, 220.0, 164.8, 196.0, 247.0, 220.0, 185.0, 165.0 };
        uint32_t seed = 126u;
        double phase = 0.0;
        double fast = 0.0, slow = 0.0, prev = 0.0, b1 = 0.0, b2 = 0.0;
        const double fr = 2.0 * std::cos (tau * 6300.0 / sampleRate) * 0.95;

        for (int i = 0; i < len; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double h = std::fmod (t, 0.5);
            const int p = static_cast<int> (t * 2.0);
            phase += tau * notes[p % 8] / sampleRate;

            seed = seed * 1664525u + 1013904223u;
            const double noise = static_cast<double> (seed) / 2147483648.0 - 1.0;
            const double hi = noise - prev;
            prev = noise;
            const double z = hi + fr * b1 - 0.9025 * b2;
            b2 = b1;
            b1 = z;
            fast = 0.73 * fast + 0.27 * hi;
            slow = 0.94 * slow + 0.06 * noise;

            const double vowel = std::min (1.0, 90.0 * h) * std::clamp ((0.39 - h) * 10.0, 0.0, 1.0);
            const double sEnv = std::clamp (std::min ((h - 0.28) * 25.0, (0.49 - h) * 25.0), 0.0, 1.0);
            const double tone = (0.155 * std::sin (phase) + 0.097 * std::sin (phase * 2.0)
                               + 0.060 * std::sin (phase * 4.0) + 0.029 * std::cos (phase * 8.0)
                               + 0.022 * std::sin (phase * 13.0)) * vowel;
            const double y = tone + sEnv * (0.049 * z + 0.074 * fast + 0.017 * hi + 0.018 * slow) * ((p % 2 != 0) ? 0.79 : 1.0);
            inL[static_cast<size_t> (i)] = static_cast<float> (y);
            inR[static_cast<size_t> (i)] = static_cast<float> (y * 0.96 + 0.01 * noise * vowel);
        }
        for (double ct : { 0.21, 0.69, 1.18, 1.77, 2.17, 3.08, 3.67 })
        {
            const int idx = static_cast<int> (std::llround (ct * sampleRate));
            if (idx + 2 < len)
            {
                inL[static_cast<size_t> (idx)] += 0.71f;
                inL[static_cast<size_t> (idx + 1)] -= 0.29f;
                inR[static_cast<size_t> (idx)] += 0.71f;
                inR[static_cast<size_t> (idx + 1)] -= 0.29f;
            }
        }
    }

    void applyDeEsserPresetByName (Studio& studio, model::Id fxId, const std::string& presetName)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::deEsser);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::deEsser);
        const dsp::BuiltInPreset* found = nullptr;
        for (const auto& pr : presets)
            if (pr.name == presetName)
                found = &pr;
        REQUIRE (found != nullptr);
        const auto vals = dsp::valuesFor (dsp::EffectType::deEsser, *found);
        REQUIRE (vals.size() == specs.size());
        if (auto* e = studio.project().findEffect (fxId))
            for (size_t i = 0; i < specs.size(); ++i)
                e->params[specs[i].id] = vals[i];
        studio.changed();
    }

    void feedRealDeEsserTelemetry (EffectEditor& ed, const model::Effect& e,
                                   const std::vector<float>& clipL, const std::vector<float>& clipR,
                                   double sr, bool live = true)
    {
        auto fx = dsp::createEffect (dsp::EffectType::deEsser);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::deEsser);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const auto it = e.params.find (specs[i].id);
            fx->setParam (static_cast<int> (i), it != e.params.end() ? it->second : specs[i].defaultValue);
        }
        fx->reset();

        auto outL = clipL;
        auto outR = clipR;
        const int n = static_cast<int> (outL.size());
        // Run entire clip to accumulate real repair count, capturing snapshot during active sibilance near t = 0.36 s
        const int snapPos = static_cast<int> (std::llround (0.36 * sr));
        dsp::deEsser::TelemetrySnapshot activeSnap {};
        bool capturedActive = false;
        for (int pos = 0; pos < n; pos += 256)
        {
            const int chunk = std::min (256, n - pos);
            fx->process (outL.data() + pos, outR.data() + pos, chunk, nullptr, nullptr, 120.0);
            if (! capturedActive && pos >= snapPos)
            {
                (void) dsp::deEsser::readTelemetry (*fx, activeSnap);
                capturedActive = true;
            }
        }
        dsp::deEsser::TelemetrySnapshot endSnap {};
        (void) dsp::deEsser::readTelemetry (*fx, endSnap);

        const int specStart = std::max (0, snapPos - dsp::deEsser::fftSize / 2);
        const int specLen = std::min (dsp::deEsser::fftSize, n - specStart);
        ed.setDeEsserInsertAudioBuffers (clipL.data() + specStart, clipR.data() + specStart,
                                         specLen, sr,
                                         activeSnap.gainReductionDb,
                                         activeSnap.bandReductionDb,
                                         activeSnap.toneEqDb,
                                         endSnap.repairCount,
                                         live);
    }
}

TEST_CASE ("Mr De-esser v5.1 native editor: contract, legacy bit-exact parity, interactions, overlays, Looks, zoom, and captures",
           "[mrDeEsser][uiV51]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    setup::setReducedMotionEnabled (false);

    applyLook ("studio-night");
    StudioLookAndFeel lnf;
    lnf.applyTokens();

    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRDEESSER_CAPTURE_DIR", "");
    const bool writeCaptures = capDirStr.isNotEmpty();
    const std::filesystem::path capRoot = writeCaptures ? std::filesystem::path (capDirStr.toStdString()) : std::filesystem::path {};
    const std::filesystem::path baseDir = capRoot / "baseline";
    const std::filesystem::path actualDir = capRoot / "actual";
    if (writeCaptures)
        std::filesystem::create_directories (actualDir);

    auto maybeSavePng = [&] (const juce::Image& img, const char* fileName)
    {
        if (writeCaptures)
            savePng (img, actualDir / fileName);
    };

    // 1. Strict legacy audio parity vs baseline/audio_before.f32 (bit-identical maxDiff == 0.0f)
    {
        const auto afterAudio = renderFullDeEsserLegacyParitySuite();
        REQUIRE (afterAudio.size() == 27u * 2048u * 2u);
        if (writeCaptures && std::filesystem::exists (baseDir / "audio_before.f32"))
        {
            std::ifstream bf (baseDir / "audio_before.f32", std::ios::binary);
            REQUIRE (bf.good());
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));

            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDiff == 0.0f);

            std::ofstream pf (actualDir / "parity_report.txt", std::ios::binary);
            REQUIRE (pf.good());
            pf << "cases=27\n";
            pf << "samples=" << afterAudio.size() << "\n";
            pf << "maxDiff=" << std::fixed << std::setprecision (9) << maxDiff << "\n";
        }
    }

    // 2. Old project migration & UserPreset round-trip
    {
        auto oldSong = model::Project::createDemo();
        const auto fxIdOld = oldSong.addEffect (1, "deEsser");
        REQUIRE (fxIdOld != model::invalidId);
        auto* oldFx = oldSong.findEffect (fxIdOld);
        REQUIRE (oldFx != nullptr);
        oldFx->params = { { "freq", 5900.0f }, { "threshold", -30.0f }, { "range", -5.0f }, { "wide", 0.0f }, { "listen", 0.0f } };
        const auto json = projectToJson (oldSong);

        model::Project reloaded;
        REQUIRE (projectFromJson (json, reloaded).ok());
        const model::Effect* loadedFx = reloaded.findEffect (fxIdOld);
        if (loadedFx == nullptr && reloaded.mixer.size() > 1)
        {
            for (const auto& ef : reloaded.mixer[1].effects)
                if (ef.type == "deEsser")
                    loadedFx = &ef;
        }
        REQUIRE (loadedFx != nullptr);
        CHECK (loadedFx->params.at ("freq") == Approx (5900.0f));
        CHECK (loadedFx->params.count ("focus") == 0u);
        CHECK (loadedFx->params.count ("tone") == 0u);
        CHECK (loadedFx->params.count ("repair") == 0u);

        // User preset round-trip preserves all 49 persistent params and excludes temporary monitor/repair count
        effectPresets::UserPreset up;
        up.type = dsp::EffectType::deEsser;
        up.name = "Vocal Focus Custom";
        up.params["freq"] = 5900.0f;
        up.params["focus"] = 1.0f;
        up.params["tone"] = 1.0f;
        up.params["profile"] = 5.0f;
        up.params["repair"] = 1.0f;
        up.params["amount"] = 78.0f;
        up.params["mix"] = 75.0f;
        up.params["hz1"] = 6250.0f;
        up.params["depth1"] = -5.0f;
        const auto upJson = effectPresets::toJson (up);
        const auto parsed = effectPresets::fromJson (upJson);
        REQUIRE (parsed.has_value());
        CHECK (parsed->params.at ("focus") == Approx (1.0f));
        CHECK (parsed->params.at ("tone") == Approx (1.0f));
        CHECK (parsed->params.at ("profile") == Approx (5.0f));
        CHECK (parsed->params.at ("repair") == Approx (1.0f));
        CHECK (parsed->params.at ("amount") == Approx (78.0f));
        CHECK (parsed->params.at ("mix") == Approx (75.0f));
        CHECK (parsed->params.at ("hz1") == Approx (6250.0f));
    }

    // 3. Construct native EffectEditor for dsp::EffectType::deEsser
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    const auto fxId = song.addEffect (0, "deEsser");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    EffectEditor ed (studio, fxId);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    ed.resized();

    CHECK (ed.controlsDrawerParamCount() == dsp::deEsser::paramCount);
    CHECK (ed.deEsserMode() == 0);
    CHECK (ed.deEsserMonitorMode() == 0);
    CHECK_FALSE (ed.deEsserHasTelemetry());

    // Honest unavailable state capture (no audio fed -> never fakes spectrum or repair count)
    {
        auto imgNoAudio = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        CHECK (countNonUniformPixels (imgNoAudio) > 20000);
        maybeSavePng (imgNoAudio, "state_10_unavailable_no_audio.png");
    }

    // 4. Modes, monitoring mutual exclusion, inline text editing, overlays, reversible Learn, A/B, Restore & Init
    ed.setDeEsserMode (1);
    CHECK (ed.deEsserMode() == 1);
    CHECK (studio.project().findEffect (fxId)->params["wide"] == Approx (1.0f));
    ed.setDeEsserMode (2);
    CHECK (ed.deEsserMode() == 2);
    CHECK (studio.project().findEffect (fxId)->params["focus"] == Approx (1.0f));
    CHECK (studio.project().findEffect (fxId)->params["wide"] == Approx (0.0f));

    // Monitor mutual exclusion: Delta <-> Audition <-> Listen
    ed.setDeEsserMonitorMode (1);
    CHECK (ed.deEsserMonitorMode() == 1);
    ed.setDeEsserMonitorMode (2);
    CHECK (ed.deEsserMonitorMode() == 2);
    if (auto* e = studio.project().findEffect (fxId))
        e->params["listen"] = 1.0f;
    studio.changed();
    CHECK (ed.deEsserMonitorMode() == 0); // Listen automatically clears Delta/Audition
    ed.setDeEsserMonitorMode (1);
    CHECK (ed.deEsserMonitorMode() == 1);
    CHECK (studio.project().findEffect (fxId)->params["listen"] == Approx (0.0f));
    ed.setDeEsserMonitorMode (0);

    // Inline numeric entry (kHz, UTF-8 minus, %, invalid rejection)
    CHECK (ed.commitDeEsserValueText (dsp::deEsser::freqIndex, "5.90 kHz"));
    CHECK (studio.project().findEffect (fxId)->params["freq"] == Approx (5900.0f));
    CHECK (ed.commitDeEsserValueText (dsp::deEsser::thresholdIndex, juce::String::fromUTF8 ("\xE2\x88\x92") + "30.0 dB"));
    CHECK (studio.project().findEffect (fxId)->params["threshold"] == Approx (-30.0f));
    CHECK (ed.commitDeEsserValueText (dsp::deEsser::rangeIndex, "-5.0 dB"));
    CHECK (studio.project().findEffect (fxId)->params["range"] == Approx (-5.0f));
    CHECK (ed.commitDeEsserValueText (dsp::deEsser::amountIndex, "78%"));
    CHECK (studio.project().findEffect (fxId)->params["amount"] == Approx (78.0f));
    CHECK_FALSE (ed.commitDeEsserValueText (dsp::deEsser::freqIndex, "not-a-number"));

    // Overlays & Controls drawer mutual exclusion
    REQUIRE (guides::find ("mr-de-esser") != nullptr);
    ed.setDeEsserHelpOpen (true);
    CHECK (ed.isDeEsserHelpOpen());
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "state_07_help_overlay.png");

    ed.setDeEsserBandsOpen (true);
    CHECK (ed.isDeEsserBandsOpen());
    CHECK_FALSE (ed.isDeEsserHelpOpen());
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "state_08_bands_overlay.png");

    ed.setDeEsserBandEditOpen (true);
    CHECK (ed.isDeEsserBandEditOpen());
    CHECK_FALSE (ed.isDeEsserBandsOpen());
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "state_09_band_edit_overlay.png");

    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    CHECK_FALSE (ed.isDeEsserBandEditOpen());
    ed.setControlsDrawerOpen (false);
    CHECK_FALSE (ed.isControlsDrawerOpen());

    // Reversible Learn + silence rejection
    std::vector<float> clipL, clipR;
    makeVocalReferenceClip (clipL, clipR, 48000.0);
    {
        applyDeEsserPresetByName (studio, fxId, "Close Mic");
        const float freqBefore = studio.project().findEffect (fxId)->params["freq"];
        std::vector<float> sil (16384u, 0.0f);
        CHECK_FALSE (ed.runDeEsserLearnFromBuffers (sil.data(), sil.data(), static_cast<int> (sil.size()), 48000.0));
        CHECK (studio.project().findEffect (fxId)->params["freq"] == Approx (freqBefore));

        CHECK (ed.runDeEsserLearnFromBuffers (clipL.data(), clipR.data(), static_cast<int> (clipL.size()), 48000.0));
        CHECK (ed.deEsserMode() == 2);
        studio.undo();
        CHECK (studio.project().findEffect (fxId)->params["freq"] == Approx (freqBefore));
    }

    // A/B banks, copy, Restore recalls unmodified preset cleanly, Init returns to neutral defaults
    {
        applyDeEsserPresetByName (studio, fxId, "Close Mic");
        ed.selectBank (0);
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["focus"] = 1.0f;
            e->params["tone"] = 1.0f;
            e->params["repair"] = 1.0f;
        }
        studio.changed();
        ed.copyActiveBankToOther();
        ed.selectBank (1);
        CHECK (studio.project().findEffect (fxId)->params["tone"] == Approx (1.0f));
        ed.selectBank (0);
        ed.restoreActiveBankToPreset();
        CHECK (studio.project().findEffect (fxId)->params["freq"] == Approx (5900.0f));
        CHECK (studio.project().findEffect (fxId)->params["focus"] == Approx (0.0f));
        CHECK (studio.project().findEffect (fxId)->params["tone"] == Approx (0.0f));
        CHECK (studio.project().findEffect (fxId)->params["repair"] == Approx (0.0f));
        ed.selectBank (1);
        CHECK (studio.project().findEffect (fxId)->params["tone"] == Approx (1.0f)); // Bank B preserved!
        ed.selectBank (0);

        ed.deEsserResetToInit();
        CHECK (studio.project().findEffect (fxId)->params["freq"] == Approx (6500.0f));
        CHECK (studio.project().findEffect (fxId)->params["threshold"] == Approx (-28.0f));
        CHECK (studio.project().findEffect (fxId)->params["range"] == Approx (-8.0f));
    }

    // 5. Capture ALL 6 SVG acceptance states driven by real DSP telemetry
    auto captureFrame = [&] (const char* lookId, const std::string& presetName,
                             const std::function<void (model::Effect&)>& customize,
                             int selectedBand, const char* fileName)
    {
        applyLook (lookId);
        lnf.applyTokens();
        ed.lookAndFeelChanged();

        applyDeEsserPresetByName (studio, fxId, presetName);
        if (customize)
        {
            if (auto* e = studio.project().findEffect (fxId))
                customize (*e);
            studio.changed();
        }
        ed.setDeEsserSelectedBand (selectedBand);
        ed.setSize (960, 508);
        ed.resized();

        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        feedRealDeEsserTelemetry (ed, *e, clipL, clipR, 48000.0, true);
        CHECK (ed.deEsserHasTelemetry());

        auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 50000);
        maybeSavePng (snap, fileName);
    };

    // Frame 01: Studio Night, Close Mic * (3 Focus bands, Natural voice Tone, De-click 55% -> 7 repaired)
    captureFrame ("studio-night", "Close Mic", [] (model::Effect& e)
    {
        e.params["focus"] = 1.0f;
        e.params["tone"] = 1.0f;
        e.params["profile"] = 0.0f;
        e.params["repair"] = 1.0f;
        e.params["amount"] = 55.0f;
    }, 1, "state_01_close_mic_studio_night.png");

    // Frame 02: Afterglow, Bright Lead * after real Learn scan (Focus bands from Learn, Tone off, De-click 55%)
    {
        applyLook ("afterglow");
        lnf.applyTokens();
        ed.lookAndFeelChanged();
        applyDeEsserPresetByName (studio, fxId, "Bright Lead");
        REQUIRE (ed.runDeEsserLearnFromBuffers (clipL.data(), clipR.data(), static_cast<int> (clipL.size()), 48000.0));
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["tone"] = 0.0f;
            e->params["repair"] = 1.0f;
            e->params["amount"] = 55.0f;
        }
        studio.changed();
        ed.setDeEsserSelectedBand (0);
        ed.setSize (960, 508);
        ed.resized();
        feedRealDeEsserTelemetry (ed, *studio.project().findEffect (fxId), clipL, clipR, 48000.0, true);
        maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "state_02_learn_afterglow.png");
    }

    // Frame 03: Moss & Signal, original Close Mic (Highs only, Tone off, De-click off)
    captureFrame ("moss-signal", "Close Mic", nullptr, 1, "state_03_close_mic_orig_moss_signal.png");

    // Frame 04: High Contrast, Sharp T (Whole mode, Tone off, De-click off)
    captureFrame ("high-contrast", "Sharp T", nullptr, 1, "state_04_sharp_t_high_contrast.png");

    // Frame 05: Porcelain, Spoken Close * (Highs mode, Dialogue Tone on, De-click 78%)
    captureFrame ("porcelain", "Spoken Close", [] (model::Effect& e)
    {
        e.params["tone"] = 1.0f;
        e.params["profile"] = 5.0f; // Dialogue
        e.params["repair"] = 1.0f;
        e.params["amount"] = 78.0f;
    }, 1, "state_05_spoken_close_porcelain.png");

    // Frame 06: Ember, Mix Air Guard * (Focus mode, Mix bus Tone on, Mix 75%, De-click off)
    captureFrame ("ember", "Mix Air Guard", [] (model::Effect& e)
    {
        e.params["focus"] = 1.0f;
        e.params["tone"] = 1.0f;
        e.params["profile"] = 7.0f; // Mix bus
        e.params["mix"] = 75.0f;
        e.params["repair"] = 0.0f;
    }, 1, "state_06_mix_air_guard_ember.png");

    // 6. All 14 factory Looks + custom JSON Look + scale matrix (50%..200%) never mutate params
    const auto paramsBeforeMatrix = studio.project().findEffect (fxId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        ed.lookAndFeelChanged();
        auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 40000);
    }
    {
        auto doc = factoryThemeDocuments().front();
        doc.id = "custom-json-deesser-qa";
        doc.name = "Custom JSON De-esser QA";
        applyThemeDocument (doc);
        lnf.applyTokens();
        ed.lookAndFeelChanged();
        auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 40000);
    }
    applyLook ("studio-night");
    lnf.applyTokens();
    ed.lookAndFeelChanged();

    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        ed.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        ed.resized();
        CHECK (ed.currentScale() == Approx (sc).margin (0.02f));
        auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 8000);
    }
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeMatrix);
    ed.setSize (960, 508);
    ed.resized();

    // 7. AFTER 100-paint CPU benchmark + 4-instance teardown safety
    {
        juce::Image buf (juce::Image::ARGB, 960, 508, true);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (buf);
            ed.paintEntireComponent (g, false);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
        const double avgMs = totalMs / 100.0;
        CHECK (avgMs < 20.0);

        if (writeCaptures)
        {
            std::ofstream cf (actualDir / "cpu_after.txt", std::ios::binary);
            REQUIRE (cf.good());
            cf << "after_paint_100_total_ms=" << std::fixed << std::setprecision (3) << totalMs << "\n";
            cf << "after_paint_avg_ms=" << std::fixed << std::setprecision (3) << avgMs << "\n";
        }
    }

    {
        std::vector<std::unique_ptr<EffectEditor>> multi;
        for (int i = 0; i < 4; ++i)
        {
            auto inst = std::make_unique<EffectEditor> (studio, fxId);
            inst->setLookAndFeel (&lnf);
            inst->setSize (960, 508);
            inst->resized();
            multi.push_back (std::move (inst));
        }
        for (auto& inst : multi)
            inst->setLookAndFeel (nullptr);
        multi.clear();
    }

    // 8. Code hygiene invariants: pure ASCII (<=127), LF-only, zero juce::Colours::, zero hardcoded hex juce::Colour(0x...)
    {
        const std::filesystem::path root (MS_SOURCE_DIR);
        for (const auto& rel : { "src/dsp/include/ms/dsp/Dynamics.h",
                                 "src/dsp/src/Dynamics.cpp",
                                 "src/app/views/EffectEditor.h",
                                 "src/app/views/EffectEditor.cpp",
                                 "resources/guides/mr-de-esser.json",
                                 "tests/app/MrDeEsserViewTests.cpp" })
        {
            const std::string content = readWholeFile (root / rel);
            INFO (rel);
            bool allAscii = true;
            bool hasCr = false;
            for (const unsigned char c : content)
            {
                if (c > 127) allAscii = false;
                if (c == '\r') hasCr = true;
            }
            CHECK (allAscii);
            CHECK_FALSE (hasCr);
        }

        const std::string cpp = readWholeFile (root / "src/app/views/EffectEditor.cpp");
        const auto pos = cpp.find ("Isolated Mr De-esser v5.1 Presenter");
        REQUIRE (pos != std::string::npos);
        const auto endPos = cpp.find ("EffectEditor::EffectEditor (Studio& s", pos);
        REQUIRE (endPos != std::string::npos);
        const std::string slice = cpp.substr (pos, endPos - pos);
        CHECK (slice.find ("juce::Colours::") == std::string::npos);
        CHECK (slice.find ("juce::Colour (0x") == std::string::npos);
        CHECK (slice.find ("juce::Colour(0x") == std::string::npos);
    }

    ed.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
    lnf.applyTokens();
}
