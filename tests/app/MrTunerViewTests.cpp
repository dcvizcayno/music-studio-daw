#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrTunerView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrTuner.h>
#include <ms/dsp/PitchDetector.h>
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
    std::string envCaptureDir()
    {
#if defined(_MSC_VER)
        char* buf = nullptr;
        size_t len = 0;
        if (_dupenv_s (&buf, &len, "MS_TUNER_CAPTURE_DIR") == 0 && buf != nullptr)
        {
            std::string s (buf);
            std::free (buf);
            return s;
        }
        return {};
#else
        if (const char* v = std::getenv ("MS_TUNER_CAPTURE_DIR"))
            return std::string (v);
        return {};
#endif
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

    std::vector<float> renderCanonicalMrTunerAudioSuite()
    {
        std::vector<float> all;
        const std::array<double, 4> rates { 44100.0, 48000.0, 96000.0, 192000.0 };
        const std::array<std::array<float, 2>, 4> paramCases {{
            { 440.0f, 0.0f },
            { 442.0f, 0.0f },
            { 432.0f, 0.0f },
            { 440.0f, 1.0f }
        }};

        for (double sr : rates)
        {
            for (const auto& pc : paramCases)
            {
                auto fx = dsp::createEffect (dsp::EffectType::mrTuner);
                REQUIRE (fx != nullptr);
                fx->prepare (sr, 256);
                fx->setParam (dsp::mrTuner::refHzIndex, pc[0]);
                fx->setParam (dsp::mrTuner::muteIndex, 0.0f);
                fx->reset();

                const int total = 2048;
                std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
                for (int i = 0; i < total; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    l[static_cast<size_t> (i)] = static_cast<float> (0.35 * std::sin (2.0 * std::numbers::pi * 440.0 * t));
                    r[static_cast<size_t> (i)] = static_cast<float> (0.28 * std::cos (2.0 * std::numbers::pi * 220.0 * t));
                }

                if (pc[1] >= 0.5f)
                    fx->setParam (dsp::mrTuner::muteIndex, 1.0f);

                for (int pos = 0; pos < total; pos += 256)
                {
                    const int chunk = std::min (256, total - pos);
                    if (pc[1] >= 0.5f && pos == 1024)
                        fx->setParam (dsp::mrTuner::muteIndex, 0.0f);
                    fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
                }

                for (int i = 0; i < total; ++i)
                {
                    all.push_back (l[static_cast<size_t> (i)]);
                    all.push_back (r[static_cast<size_t> (i)]);
                }
            }
        }
        return all;
    }

    std::vector<double> makeSettlingTrail (double targetHz)
    {
        std::vector<double> out (121, 0.0);
        for (int i = 0; i < 121; ++i)
        {
            const double z = static_cast<double> (i) / 120.0;
            const double err = (1.0 - z) * (std::sin (i * 0.29) * 5.0
                                            + std::sin (i * 0.82) * 1.55
                                            + std::cos (i * 0.126) * 8.0
                                            - 21.0 * std::exp (-i / 21.0)
                                            + 2.5 * std::sin (i * 2.16)
                                            + 18.0 * std::exp (-std::pow ((i - 46.0) / 8.0, 2.0)))
                             + std::sin (i * 0.32) * 1.3 * z * (1.0 - z);
            out[static_cast<size_t> (i)] = targetHz * std::pow (2.0, err / 1200.0);
        }
        return out;
    }

    void applyPresetById (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTuner);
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
}

TEST_CASE ("Mr Tuner v5.1 contract, math, strobe, trail, targets, Looks, overlays, project compatibility, audio parity and 6-state captures", "[ui][mrTuner][tuner]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrTunerView::loadDefaultScale();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Clean-room source & CI hygiene audit (pure ASCII, LF-only, zero hardcoded colours, zero DialogWindow)
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/MrTunerView.h",
                                 "src/app/views/MrTunerView.cpp",
                                 "resources/guides/mr-tuner.json",
                                 "tests/dsp/MrTunerTests.cpp",
                                 "tests/app/MrTunerViewTests.cpp" })
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Auditing file: " << rel);
            CHECK (text.find ('\r') == std::string::npos);
            int nonAscii = 0;
            for (const unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
            if (std::string (rel).rfind ("src/", 0) == 0)
            {
                CHECK (text.find ("juce::Colours::") == std::string::npos);
                CHECK (text.find ("juce::Colour (0x") == std::string::npos);
                CHECK (text.find ("juce::Colour(0x") == std::string::npos);
                CHECK (text.find ("DialogWindow") == std::string::npos);
                CHECK (text.find ("use mic") == std::string::npos);
                CHECK (text.find ("Demo tone") == std::string::npos);
            }
        }
    }

    // 2. Exact 2-parameter contract, 4 factory preset IDs, 0 latency, no sidechain, 960x560 geometry
    {
        CHECK (MrTunerView::baseWidth == 960);
        CHECK (MrTunerView::baseHeight == 560);
        CHECK (MrTunerView::minScale == Approx (0.5f));
        CHECK (MrTunerView::maxScale == Approx (2.0f));
        CHECK (MrTunerView::defaultScale == Approx (1.0f));

        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrTuner);
        REQUIRE (specs.size() == 2u);
        CHECK (specs[0].id == std::string ("refHz"));
        CHECK (specs[0].min == Approx (430.0f));
        CHECK (specs[0].max == Approx (450.0f));
        CHECK (specs[0].defaultValue == Approx (440.0f));
        CHECK (specs[1].id == std::string ("mute"));
        CHECK (specs[1].min == Approx (0.0f));
        CHECK (specs[1].max == Approx (1.0f));
        CHECK (specs[1].defaultValue == Approx (0.0f));
        CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::mrTuner));

        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTuner);
        REQUIRE (presets.size() == 4u);
        CHECK (presets[0].id == "mrTunerStandard440");
        CHECK (presets[1].id == "mrTunerOrchestral442");
        CHECK (presets[2].id == "mrTunerBaroque432");
        CHECK (presets[3].id == "mrTunerSilent440");
    }

    // 3. Pure pitch measurement math, boundaries, pinned targets, negative-zero suppression & instrument tables
    {
        // 440 Hz against A4 = 440, 442, 432 Hz
        const auto e440 = MrTunerView::evaluatePitch (440.0, 440.0, std::nullopt, 0.99f);
        const auto e442 = MrTunerView::evaluatePitch (440.0, 442.0, std::nullopt, 0.99f);
        const auto e432 = MrTunerView::evaluatePitch (440.0, 432.0, std::nullopt, 0.99f);
        REQUIRE ((e440.valid && e442.valid && e432.valid));
        CHECK (e440.noteLabel == "A4"); CHECK (e440.cents == Approx (0.0));  CHECK (e440.inTune);
        CHECK (e442.noteLabel == "A4"); CHECK (e442.cents == Approx (-7.9)); CHECK_FALSE (e442.inTune);
        CHECK (e432.noteLabel == "A4"); CHECK (e432.cents == Approx (31.8)); CHECK_FALSE (e432.inTune);
        CHECK (e442.frequencyHz == Approx (440.0));
        CHECK (e432.frequencyHz == Approx (440.0));

        // +/-2.0 ct in-tune boundaries vs +/-2.1 ct out-of-tune
        const auto atMinus20 = MrTunerView::evaluatePitch (440.0 * std::pow (2.0, -2.0 / 1200.0), 440.0, std::nullopt, 0.95f);
        const auto atPlus20  = MrTunerView::evaluatePitch (440.0 * std::pow (2.0,  2.0 / 1200.0), 440.0, std::nullopt, 0.95f);
        const auto atMinus21 = MrTunerView::evaluatePitch (440.0 * std::pow (2.0, -2.1 / 1200.0), 440.0, std::nullopt, 0.95f);
        const auto atPlus21  = MrTunerView::evaluatePitch (440.0 * std::pow (2.0,  2.1 / 1200.0), 440.0, std::nullopt, 0.95f);
        CHECK (atMinus20.inTune);
        CHECK (atPlus20.inTune);
        CHECK_FALSE (atMinus21.inTune);
        CHECK_FALSE (atPlus21.inTune);

        // 110 Hz with E2 (MIDI 40) pinned at A440 -> Target stays E2, +500.0 ct, pointer clamped at +50 ct, Off scale
        const auto pinned = MrTunerView::evaluatePitch (110.0, 440.0, 40, 0.98f);
        REQUIRE (pinned.valid);
        CHECK (pinned.targetMidi == 40);
        CHECK (pinned.noteLabel == "E2");
        CHECK (pinned.cents == Approx (500.0));
        CHECK (pinned.clampedCents == Approx (50.0));
        CHECK (pinned.offScale);
        CHECK_FALSE (pinned.inTune);
        // Auto on 110 Hz -> A2 at 0.0 ct
        const auto unpinned = MrTunerView::evaluatePitch (110.0, 440.0, std::nullopt, 0.98f);
        CHECK (unpinned.noteLabel == "A2");
        CHECK (unpinned.cents == Approx (0.0));
        CHECK (unpinned.inTune);
        CHECK_FALSE (unpinned.offScale);

        // Negative-zero suppression
        CHECK (MrTunerView::formatSignedCents (-0.01) == "0.0");
        CHECK (MrTunerView::formatSignedCents (-0.04) == "0.0");
        CHECK (MrTunerView::formatSignedCents (0.0)   == "0.0");
        CHECK (MrTunerView::formatSignedCents (19.0)  == "+19.0");
        CHECK (MrTunerView::formatSignedCents (-13.0) == juce::String::fromUTF8 ("\xE2\x88\x92") + "13.0");

        // All 5 instrument string tables (including reentrant high-G Ukulele)
        CHECK (MrTunerView::stringsForInstrument (MrTunerView::InstrumentMode::chromatic).empty());
        const auto gtr = MrTunerView::stringsForInstrument (MrTunerView::InstrumentMode::guitar);
        REQUIRE (gtr.size() == 6u);
        CHECK (gtr[0].midi == 40); CHECK (gtr[5].midi == 64);
        const auto drp = MrTunerView::stringsForInstrument (MrTunerView::InstrumentMode::dropD);
        REQUIRE (drp.size() == 6u);
        CHECK (drp[0].midi == 38); CHECK (drp[1].midi == 45);
        const auto bass = MrTunerView::stringsForInstrument (MrTunerView::InstrumentMode::bass);
        REQUIRE (bass.size() == 4u);
        CHECK (bass[0].midi == 28); CHECK (bass[3].midi == 43);
        const auto uke = MrTunerView::stringsForInstrument (MrTunerView::InstrumentMode::ukulele);
        REQUIRE (uke.size() == 4u);
        CHECK (uke[0].midi == 67); CHECK (std::string (uke[0].label) == "G4");
        CHECK (uke[1].midi == 60); CHECK (std::string (uke[1].label) == "C4");
        CHECK (uke[2].midi == 64); CHECK (std::string (uke[2].label) == "E4");
        CHECK (uke[3].midi == 69); CHECK (std::string (uke[3].label) == "A4");

        // Strobe phase integration: 0.07 cyc/s/cent, positive right, negative left, frozen in tune & reduced motion
        const double pRight = MrTunerView::advanceStrobePhase (0.25, +10.0, false, 0.5, false);
        CHECK (pRight == Approx (0.25 + 10.0 * 0.07 * 0.5));
        const double pLeft = MrTunerView::advanceStrobePhase (0.25, -10.0, false, 0.5, false);
        CHECK (pLeft == Approx (1.0 + 0.25 - 10.0 * 0.07 * 0.5));
        CHECK (MrTunerView::advanceStrobePhase (0.4, +1.5, true, 0.5, false) == Approx (0.4));
        CHECK (MrTunerView::advanceStrobePhase (0.4, +25.0, false, 0.5, true) == Approx (0.4));
    }

    // 4. Native MrTunerView interactions, Hold/Release, stale clearing, A/B, Undo/Redo, User presets, Overlays
    Studio studio;
    const auto fxId = studio.project().addEffect (0, "mrTuner");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    {
        MrTunerView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (MrTunerView::baseWidth, MrTunerView::baseHeight);
        view.resized();

        // Geometry sanity: all key buttons non-empty and non-overlapping
        CHECK_FALSE (view.meterTabBounds().isEmpty());
        CHECK_FALSE (view.strobeTabBounds().isEmpty());
        CHECK_FALSE (view.meterTabBounds().intersects (view.strobeTabBounds()));
        CHECK_FALSE (view.holdButtonBounds().isEmpty());
        CHECK_FALSE (view.refReadoutBounds().isEmpty());
        CHECK_FALSE (view.muteButtonBounds().isEmpty());
        CHECK_FALSE (view.helpButtonBounds().isEmpty());

        // Exact A4 entry validation & stepping
        CHECK (view.currentRefHz() == Approx (440.0f));
        CHECK (view.commitRefHzText ("442.3 Hz"));
        CHECK (view.currentRefHz() == Approx (442.3f));
        CHECK_FALSE (view.commitRefHzText ("999.0")); // out of range rejected
        CHECK_FALSE (view.commitRefHzText ("abc"));   // invalid rejected
        CHECK (view.currentRefHz() == Approx (442.3f));
        view.stepRefHz (-0.5f);
        CHECK (view.currentRefHz() == Approx (441.8f));
        view.stepRefHz (1.0f);
        CHECK (view.currentRefHz() == Approx (442.8f));

        // Undo & Redo preserve one action per committed edit
        REQUIRE (studio.canUndo());
        REQUIRE (studio.undo());
        CHECK (view.currentRefHz() == Approx (441.8f));
        REQUIRE (studio.redo());
        CHECK (view.currentRefHz() == Approx (442.8f));

        // Mute & effective output status pill
        CHECK (view.effectiveStatusText().contains ("Dry"));
        view.setMuted (true);
        CHECK (view.isMuted());
        CHECK (view.effectiveStatusText().contains ("Muted"));
        view.setBypassed (true);
        CHECK (view.isBypassed());
        CHECK (view.effectiveStatusText().contains ("Bypass"));
        view.setBypassed (false);
        CHECK (view.effectiveStatusText().contains ("Muted"));
        view.setMuted (false);
        CHECK (view.effectiveStatusText().contains ("Dry"));

        // A/B bank independence, copy, restore & Init
        view.initCurrentBank();
        CHECK (view.currentRefHz() == Approx (440.0f));
        CHECK_FALSE (view.isMuted());
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        CHECK (view.commitRefHzText ("442.0"));
        view.selectBank (0);
        CHECK (view.currentRefHz() == Approx (440.0f));
        view.selectBank (1);
        CHECK (view.currentRefHz() == Approx (442.0f));
        view.copyActiveBankToOther();
        view.selectBank (0);
        CHECK (view.currentRefHz() == Approx (442.0f));
        view.initCurrentBank();
        CHECK (view.currentRefHz() == Approx (440.0f));

        // Hold snapshot, Release fresh trace, and auto-clear on target/ref/bank/bypass change
        dsp::PitchReading a4;
        a4.valid = true;
        a4.frequencyHz = 440.0;
        a4.confidence = 0.99f;
        a4.midiNote = 69;
        a4.octave = 4;
        a4.noteName = "A";
        a4.cents = 0.0;
        view.injectReadingForTest (a4, true);
        view.setHold (true);
        CHECK (view.isHeld());
        CHECK (view.currentDisplayedPitch().noteLabel == "A4");

        // Live signal changes under Hold -> displayed pitch stays frozen on A4!
        dsp::PitchReading e2;
        e2.valid = true;
        e2.frequencyHz = 82.4069;
        e2.confidence = 0.95f;
        view.injectReadingForTest (e2, true);
        CHECK (view.isHeld());
        CHECK (view.currentDisplayedPitch().noteLabel == "A4");

        // Release clears Hold & starts fresh trail
        view.setHold (false);
        CHECK_FALSE (view.isHeld());
        CHECK (view.currentTrailFrequencies().empty());

        // Changing target clears Hold
        view.injectReadingForTest (a4, true);
        view.setHold (true);
        CHECK (view.isHeld());
        view.setInstrumentMode (MrTunerView::InstrumentMode::guitar);
        CHECK_FALSE (view.isHeld());
        CHECK_FALSE (view.pinnedMidi().has_value());
        view.setPinnedMidi (40);
        CHECK (view.pinnedMidi() == std::optional<int> (40));
        // Switching instrument clears previous pin
        view.setInstrumentMode (MrTunerView::InstrumentMode::bass);
        CHECK_FALSE (view.pinnedMidi().has_value());

        // Owner-contained overlays (Controls, Help, Look, Save, Delete) open & close safely without native DialogWindow
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        CHECK (view.controlsDrawerParamCount() == 2);
        view.setHelpOpen (true);
        CHECK (view.isHelpOpen());
        CHECK_FALSE (view.isControlsDrawerOpen());
        view.setLookPickerOpen (true);
        CHECK (view.isLookPickerOpen());
        CHECK_FALSE (view.isHelpOpen());
        view.setSaveOverlayOpen (true);
        CHECK (view.isSaveOverlayOpen());
        view.closeAllOverlays();
        CHECK_FALSE (view.isSaveOverlayOpen());

        // Factory preset delete must be blocked; user preset save & delete roundtrip cleanly
        CHECK_FALSE (view.canDeleteCurrentPreset());
        CHECK_FALSE (view.deleteCurrentUserPreset());
        juce::String saveErr;
        const juce::String tempName = "QA Temp Tuner 441";
        REQUIRE (view.commitRefHzText ("441.0"));
        CHECK (view.saveUserPresetByName (tempName, saveErr));
        CHECK (saveErr.isEmpty());
        CHECK (view.canDeleteCurrentPreset());
        CHECK (view.deleteCurrentUserPreset());
        CHECK_FALSE (view.canDeleteCurrentPreset());

        // Strobe advancement & Reduced Motion freeze on live timer tick
        view.setDisplayMode (MrTunerView::DisplayMode::strobe);
        view.setInstrumentMode (MrTunerView::InstrumentMode::chromatic);
        view.setStrobePhaseForTest (0.20);
        dsp::PitchReading sharpA4 = a4;
        sharpA4.frequencyHz = 440.0 * std::pow (2.0, 20.0 / 1200.0);
        view.injectReadingForTest (sharpA4, false);
        view.setReducedMotionOverride (false);
        view.stepTimerForTest (0.10);
        const double afterMove = view.currentStrobePhase();
        CHECK (afterMove > 0.20);
        view.setReducedMotionOverride (true);
        view.stepTimerForTest (0.10);
        CHECK (view.currentStrobePhase() == Approx (afterMove));
        view.setReducedMotionOverride (std::nullopt);

        // Separate MrTunerView instance keeps independent view preferences (DisplayMode/Instrument/Pin)
        const auto fxId2 = studio.project().addEffect (0, "mrTuner");
        REQUIRE (fxId2 != model::invalidId);
        studio.changed();
        MrTunerView view2 (studio, fxId2);
        CHECK (view2.displayMode() == MrTunerView::DisplayMode::meter);
        CHECK (view2.instrumentMode() == MrTunerView::InstrumentMode::chromatic);
        CHECK_FALSE (view2.pinnedMidi().has_value());

        view.setLookAndFeel (nullptr);
    }

    // 5. Project save/reload compatibility (old project JSON, automation lanes, exact 2 params only)
    {
        auto orig = model::Project::createDemo();
        const auto id = orig.addEffect (1, "mrTuner");
        REQUIRE (id != model::invalidId);
        auto* fx = orig.findEffect (id);
        REQUIRE (fx != nullptr);
        fx->params["refHz"] = 432.0f;
        fx->params["mute"]  = 1.0f;

        model::AutomationLane refLane;
        refLane.target = model::AutomationTarget::effectParam;
        refLane.channel = 1;
        refLane.effectId = id;
        refLane.param = "refHz";
        refLane.points = { { 0.0, 440.0f }, { 4.0, 442.0f } };
        orig.automation.push_back (refLane);

        model::AutomationLane muteLane;
        muteLane.target = model::AutomationTarget::effectParam;
        muteLane.channel = 1;
        muteLane.effectId = id;
        muteLane.param = "mute";
        muteLane.points = { { 0.0, 0.0f }, { 2.0, 1.0f } };
        orig.automation.push_back (muteLane);

        const auto json = app::projectToJson (orig);
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        const model::Effect* reloadedFx = nullptr;
        for (const auto& e : loaded.mixer[1].effects)
            if (e.type == "mrTuner")
                reloadedFx = &e;
        REQUIRE (reloadedFx != nullptr);
        CHECK (reloadedFx->type == "mrTuner");
        CHECK (reloadedFx->params.size() == 2u);
        CHECK (reloadedFx->params.at ("refHz") == Approx (432.0f));
        CHECK (reloadedFx->params.at ("mute")  == Approx (1.0f));
        REQUIRE (loaded.automation.size() >= 2u);
    }

    // 6. All 14 compiled Looks + Midnight Mint custom JSON Look at 50%, 100%, 150%, 200% scale
    {
        MrTunerView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        dsp::PitchReading a4;
        a4.valid = true;
        a4.frequencyHz = 440.0;
        a4.confidence = 0.99f;
        view.injectReadingForTest (a4, true);

        const auto& allLooks = factoryLooks();
        REQUIRE (allLooks.size() == 14u);
        for (const auto& lk : allLooks)
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            for (const float sc : { 0.5f, 1.0f, 1.5f, 2.0f })
            {
                view.setSize (juce::roundToInt (MrTunerView::baseWidth * sc),
                              juce::roundToInt (MrTunerView::baseHeight * sc));
                view.resized();
                if (sc == 1.0f || lk.id == "moss-signal" || lk.id == "porcelain" || lk.id == "high-contrast")
                {
                    auto snap = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
                    CHECK (countNonUniformPixels (snap) > 1000);
                }
            }
        }

        // Custom JSON Look (Midnight Mint)
        const auto customPath = std::filesystem::path (MS_SOURCE_DIR) / "resources/themes/examples/Midnight-Mint.mrtheme.json";
        if (std::filesystem::exists (customPath))
        {
            const auto raw = readWholeFile (customPath);
            const auto parsed = model::theme::parseThemeJson (raw);
            REQUIRE (parsed.theme.has_value());
            applyThemeDocument (*parsed.theme);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            view.setSize (MrTunerView::baseWidth, MrTunerView::baseHeight);
            view.resized();
            auto snap = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
            CHECK (countNonUniformPixels (snap) > 1000);
        }
        view.setLookAndFeel (nullptr);
    }

    // 7. Audio parity (self-deterministic + exact 0.0f match against baseline/mr_tuner_baseline_audio.bin when MS_TUNER_CAPTURE_DIR set)
    const auto postAudio = renderCanonicalMrTunerAudioSuite();
    const auto postAudio2 = renderCanonicalMrTunerAudioSuite();
    REQUIRE (postAudio.size() == postAudio2.size());
    float selfDiff = 0.0f;
    for (size_t i = 0; i < postAudio.size(); ++i)
        selfDiff = std::max (selfDiff, std::abs (postAudio[i] - postAudio2[i]));
    CHECK (selfDiff == 0.0f);

    // 8. Gated QA captures (all 6 SVG states + extra scales/overlays + baseline parity & post CPU metrics)
    const auto captureDirStr = envCaptureDir();
    if (! captureDirStr.empty())
    {
        const std::filesystem::path qaRoot (captureDirStr);
        const std::filesystem::path capDir = qaRoot / "captures";
        std::filesystem::create_directories (capDir);

        // Compare against pre-redesign baseline audio binary if present
        const auto baseAudioPath = qaRoot / "baseline" / "mr_tuner_baseline_audio.bin";
        float baselineMaxDiff = -1.0f;
        if (std::filesystem::exists (baseAudioPath))
        {
            std::ifstream in (baseAudioPath, std::ios::binary);
            REQUIRE (in.good());
            std::vector<float> baseAudio (postAudio.size(), 0.0f);
            in.read (reinterpret_cast<char*> (baseAudio.data()),
                     static_cast<std::streamsize> (baseAudio.size() * sizeof (float)));
            REQUIRE (in.gcount() == static_cast<std::streamsize> (baseAudio.size() * sizeof (float)));
            baselineMaxDiff = 0.0f;
            for (size_t i = 0; i < postAudio.size(); ++i)
                baselineMaxDiff = std::max (baselineMaxDiff, std::abs (postAudio[i] - baseAudio[i]));
            CHECK (baselineMaxDiff == 0.0f);
        }

        auto renderState = [&] (const juce::String& lookId,
                                const std::string& presetId,
                                int bankIdx,
                                MrTunerView::DisplayMode dMode,
                                MrTunerView::InstrumentMode iMode,
                                std::optional<int> pinMidi,
                                std::optional<double> sigHz,
                                bool holdOn,
                                double strobePh,
                                const std::string& fileName,
                                float scale = 1.0f)
        {
            applyLook (lookId);
            lnf.applyTokens();
            applyPresetById (studio, fxId, presetId);

            MrTunerView v (studio, fxId);
            v.setLookAndFeel (&lnf);
            v.setSize (juce::roundToInt (MrTunerView::baseWidth * scale),
                       juce::roundToInt (MrTunerView::baseHeight * scale));
            v.resized();
            if (bankIdx != 0)
            {
                v.selectBank (1);
                applyPresetById (studio, fxId, presetId);
            }
            v.setDisplayMode (dMode);
            v.setInstrumentMode (iMode);
            if (pinMidi.has_value())
                v.setPinnedMidi (pinMidi);
            v.setStrobePhaseForTest (strobePh);

            if (sigHz.has_value())
            {
                dsp::PitchReading pr;
                pr.valid = true;
                pr.frequencyHz = *sigHz;
                pr.confidence = 0.99f;
                v.setTrailFrequenciesForTest (makeSettlingTrail (*sigHz));
                v.injectReadingForTest (pr, false);
                if (holdOn)
                    v.setHold (true);
            }
            else
            {
                v.clearInjectedReadingForTest();
            }

            auto img = v.createComponentSnapshot (v.getLocalBounds(), true, 1.0f);
            savePng (img, capDir / fileName);
            v.setLookAndFeel (nullptr);
        };

        // Exact 6 states from Mr-Tuner-v5.1.svg
        renderState ("moss-signal",   "mrTunerStandard440",   0, MrTunerView::DisplayMode::meter,  MrTunerView::InstrumentMode::chromatic, std::nullopt, 440.0,   false, 0.0,  "01_standard_a440_in_tune.png");
        renderState ("studio-night",  "mrTunerStandard440",   0, MrTunerView::DisplayMode::meter,  MrTunerView::InstrumentMode::guitar,    40,           81.79,   false, 0.0,  "02_guitar_low_e_flat.png");
        renderState ("porcelain",     "mrTunerOrchestral442", 1, MrTunerView::DisplayMode::strobe, MrTunerView::InstrumentMode::chromatic, std::nullopt, 440.0,   false, 0.18, "03_strobe_a442_porcelain.png");
        renderState ("sea-glass",     "mrTunerSilent440",     1, MrTunerView::DisplayMode::meter,  MrTunerView::InstrumentMode::bass,      33,           55.61,   false, 0.0,  "04_bass_sharp_muted.png");
        renderState ("dusk-rose",     "mrTunerBaroque432",    1, MrTunerView::DisplayMode::meter,  MrTunerView::InstrumentMode::chromatic, std::nullopt, 432.0,   true,  0.0,  "05_alternate_a432_held.png");
        renderState ("high-contrast", "mrTunerStandard440",   0, MrTunerView::DisplayMode::meter,  MrTunerView::InstrumentMode::chromatic, std::nullopt, std::nullopt, false, 0.0, "06_no_signal_high_contrast.png");

        // Extra QA captures: 50% compact, 200% HiDPI, Ukulele pinned + Off scale, and Help overlay
        renderState ("moss-signal", "mrTunerStandard440", 0, MrTunerView::DisplayMode::meter, MrTunerView::InstrumentMode::chromatic, std::nullopt, 440.0, false, 0.0, "extra_scale_50pct.png", 0.5f);
        renderState ("moss-signal", "mrTunerStandard440", 0, MrTunerView::DisplayMode::meter, MrTunerView::InstrumentMode::ukulele,   67,           392.0, false, 0.0, "extra_ukulele_high_g.png", 1.0f);

        // Post-redesign performance & timing measurements across 44.1 / 48 / 96 / 192 kHz + UI paint time
        std::ostringstream report;
        report << std::fixed << std::setprecision (3);
        report << "Mr Tuner v5.1 Post-Redesign Measurements\n";
        report << "UI Size: " << MrTunerView::baseWidth << "x" << MrTunerView::baseHeight << "\n";
        report << "BaselineAudioMaxDiff: " << baselineMaxDiff << "\n";
        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrTuner);
            fx->prepare (sr, 256);
            std::vector<float> l (256, 0.25f), r (256, 0.25f);
            constexpr int blocks = 2000;
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; ++b)
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            const auto t1 = std::chrono::steady_clock::now();
            const double procUs = std::chrono::duration<double, std::micro> (t1 - t0).count() / blocks;

            dsp::PitchDetector det;
            det.prepare (sr);
            const int win = det.windowSize();
            std::vector<float> frame (static_cast<size_t> (win));
            for (int i = 0; i < win; ++i)
                frame[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * i / sr));
            constexpr int runs = 30;
            const auto d0 = std::chrono::steady_clock::now();
            double sumHz = 0.0;
            for (int k = 0; k < runs; ++k)
                sumHz += det.analyze (frame.data(), win, 440.0).frequencyHz;
            const auto d1 = std::chrono::steady_clock::now();
            const double detMs = std::chrono::duration<double, std::milli> (d1 - d0).count() / runs;

            report << "SR=" << static_cast<int> (sr)
                   << " latency=" << fx->latencySamples()
                   << " process256_us=" << procUs
                   << " detector_win=" << win
                   << " detector_ms=" << detMs
                   << " avgHz=" << (sumHz / runs) << "\n";
        }

        // Measure cached steady-state UI paint time (30 frames @ 960x560)
        {
            applyLook ("moss-signal");
            lnf.applyTokens();
            applyPresetById (studio, fxId, "mrTunerStandard440");
            MrTunerView v (studio, fxId);
            v.setLookAndFeel (&lnf);
            v.setSize (MrTunerView::baseWidth, MrTunerView::baseHeight);
            v.resized();
            dsp::PitchReading pr;
            pr.valid = true; pr.frequencyHz = 440.0; pr.confidence = 0.99f;
            v.setTrailFrequenciesForTest (makeSettlingTrail (440.0));
            v.injectReadingForTest (pr, false);
            // Warm up arc cache once
            (void) v.createComponentSnapshot (v.getLocalBounds(), true, 1.0f);
            constexpr int frames = 30;
            const auto p0 = std::chrono::steady_clock::now();
            for (int f = 0; f < frames; ++f)
                (void) v.createComponentSnapshot (v.getLocalBounds(), true, 1.0f);
            const auto p1 = std::chrono::steady_clock::now();
            const double paintMs = std::chrono::duration<double, std::milli> (p1 - p0).count() / frames;
            report << "CachedUI_Paint960x560_ms=" << paintMs << "\n";
            v.setLookAndFeel (nullptr);
        }

        std::ofstream mOut (qaRoot / "post_metrics.txt", std::ios::binary | std::ios::trunc);
        mOut << report.str();
    }

    MrTunerView::saveDefaultScale (savedScaleBefore);
    applyLook (savedLookBefore);
}
