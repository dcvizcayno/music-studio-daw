#include <AudioEdit.h>
#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/EffectEditor.h>
#include <views/MrAutoPitchView.h>
#include <views/VocalPitchEditorView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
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
    std::string envCaptureDir()
    {
#if defined(_MSC_VER)
        char* buf = nullptr;
        size_t len = 0;
        if (_dupenv_s (&buf, &len, "MS_PITCHTUNE_CAPTURE_DIR") == 0 && buf != nullptr)
        {
            std::string s (buf);
            std::free (buf);
            return s;
        }
        return {};
#else
        if (const char* v = std::getenv ("MS_PITCHTUNE_CAPTURE_DIR"))
            return std::string (v);
        return {};
#endif
    }

    bool canCreateNativeWindows() noexcept
    {
#if JUCE_LINUX || JUCE_BSD
        const char* disp = std::getenv ("DISPLAY");
        const char* way = std::getenv ("WAYLAND_DISPLAY");
        return (disp != nullptr && disp[0] != '\0') || (way != nullptr && way[0] != '\0');
#else
        return true;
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

    int countLinearHorizontalSliders (const juce::Component& root)
    {
        int count = 0;
        if (const auto* s = dynamic_cast<const juce::Slider*> (&root))
        {
            const auto st = s->getSliderStyle();
            if (st == juce::Slider::LinearHorizontal || st == juce::Slider::LinearBar
                || st == juce::Slider::LinearVertical || st == juce::Slider::LinearBarVertical)
                ++count;
        }
        for (int i = 0; i < root.getNumChildComponents(); ++i)
            if (const auto* child = root.getChildComponent (i))
                count += countLinearHorizontalSliders (*child);
        return count;
    }

    std::vector<float> renderCanonicalLegacySuite()
    {
        std::vector<float> all;
        const std::array<double, 3> rates { 44100.0, 48000.0, 96000.0 };
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrAutoPitch);

        for (double sr : rates)
        {
            const int n = 8192;
            std::vector<float> srcL (static_cast<size_t> (n)), srcR (static_cast<size_t> (n));
            for (int i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const double hz = 440.0 * std::pow (2.0, 28.0 / 1200.0);
                const float s = 0.28f * static_cast<float> (std::sin (2.0 * std::numbers::pi * hz * t)
                                                            + 0.30 * std::sin (4.0 * std::numbers::pi * hz * t));
                srcL[static_cast<size_t> (i)] = s;
                srcR[static_cast<size_t> (i)] = s * 0.92f;
            }

            for (size_t pi = 0; pi < presets.size(); ++pi)
            {
                auto fx = dsp::createEffect (dsp::EffectType::mrAutoPitch);
                REQUIRE (fx != nullptr);
                fx->prepare (sr, 256);
                fx->setParam (dsp::mrAutoPitch::followSongKeyIndex, 0.0f);
                fx->setParam (dsp::mrAutoPitch::keyIndex, 2.0f);
                fx->setParam (dsp::mrAutoPitch::scaleIndex, 1.0f);
                fx->setParam (dsp::mrAutoPitch::voiceRangeIndex, static_cast<float> (pi % 4));
                for (const auto& [k, v] : presets[pi].params)
                {
                    const int idx = dsp::paramIndex (dsp::EffectType::mrAutoPitch, k);
                    if (idx >= 0)
                        fx->setParam (idx, v);
                }
                fx->reset();
                auto l = srcL, r = srcR;
                for (int pos = 0; pos < n; pos += 256)
                    fx->process (l.data() + pos, r.data() + pos, std::min (256, n - pos), nullptr, nullptr, 120.0);
                all.insert (all.end(), l.begin(), l.end());
                all.insert (all.end(), r.begin(), r.end());
            }
        }
        return all;
    }

    juce::File writeDensePhraseWav (const juce::File& file, double sr = 48000.0)
    {
        // 8-note realistic vocal phrase across ~6.4 seconds (D major: D4..B4) with vibrato & sibilant
        const double totalSec = 6.4;
        const int n = static_cast<int> (sr * totalSec);
        juce::AudioBuffer<float> buf (2, n);
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        buf.clear();

        struct NoteSeg { double t0, t1; int midi; double centsOff; bool vib; };
        const NoteSeg segs[] {
            { 0.12, 0.78, 62, -22.0, true  }, // D4
            { 0.88, 1.48, 64, +14.0, false }, // E4
            { 1.56, 2.28, 66, -18.0, true  }, // F#4
            { 2.40, 2.98, 67, +12.0, false }, // G4
            { 3.08, 3.82, 69, +24.0, true  }, // A4
            { 3.92, 4.54, 67, -15.0, false }, // G4
            { 4.66, 5.26, 66,  +8.0, false }, // F#4
            { 5.38, 6.18, 62,  -6.0, true  }  // D4
        };

        double phase = 0.0;
        std::uint32_t rng = 0x5A17C0DEu;
        float prevN = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            float s = 0.0f;
            bool voiced = false;
            for (const auto& seg : segs)
            {
                if (t >= seg.t0 && t < seg.t1)
                {
                    voiced = true;
                    const double u = (t - seg.t0) / std::max (0.05, seg.t1 - seg.t0);
                    const double env = 0.30 * std::min (1.0, (t - seg.t0) / 0.025)
                                     * std::min (1.0, (seg.t1 - t) / 0.03)
                                     * (0.85 + 0.15 * std::sin (std::numbers::pi * u));
                    const double vib = seg.vib ? (18.0 * std::sin (2.0 * std::numbers::pi * 5.4 * (t - seg.t0))) : 0.0;
                    const double drift = -10.0 * (u - 0.5);
                    const double hz = 440.0 * std::pow (2.0, (static_cast<double> (seg.midi - 69) * 100.0 + seg.centsOff + vib + drift) / 1200.0);
                    phase += 2.0 * std::numbers::pi * hz / sr;
                    s = static_cast<float> (env * (std::sin (phase) + 0.34 * std::sin (2.0 * phase) + 0.14 * std::sin (3.0 * phase)));
                    break;
                }
            }
            if (! voiced && t >= 2.30 && t < 2.38)
            {
                rng = rng * 1664525u + 1013904223u;
                const float w = static_cast<float> (rng >> 8) / 8388608.0f - 1.0f;
                const float hp = w - prevN;
                prevN = w;
                s = 0.12f * hp;
            }
            l[i] = r[i] = s;
        }
        REQUIRE (app::writeFloatWav (file, buf, sr).ok());
        return file;
    }

    struct TestFixture
    {
        juce::ScopedJuceInitialiser_GUI juceInit;
        StudioLookAndFeel lf;
        Studio studio;
        juce::File wav1;
        juce::File wav2;
        model::Id track1Id = model::invalidId;
        model::Id track2Id = model::invalidId;
        model::Id clip1Id  = model::invalidId;
        model::Id clip2Id  = model::invalidId;
        model::Id fx1Id    = model::invalidId;
        model::Id fx2Id    = model::invalidId;
        int ch1 = 0;
        int ch2 = 0;

        TestFixture()
        {
            juce::LookAndFeel::setDefaultLookAndFeel (&lf);
            applyLook ("moss-signal");

            studio.project().bpm = 120.0;
            studio.project().info[model::SongField::key] = "D major";

            const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory);
            wav1 = writeDensePhraseWav (tmpDir.getChildFile ("ms_pt_v51_test_1.wav"));
            wav2 = writeDensePhraseWav (tmpDir.getChildFile ("ms_pt_v51_test_2.wav"));

            studio.project().mixer.push_back ({ "Lead Vocal" });
            ch1 = static_cast<int> (studio.project().mixer.size()) - 1;
            track1Id = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            studio.project().findTrack (track1Id)->mixerChannel = ch1;
            clip1Id = studio.project().addAudioClip (track1Id, wav1.getFullPathName().toStdString(), 0.0, 12.8);
            fx1Id = studio.project().addEffect (ch1, "mrAutoPitch");

            studio.project().mixer.push_back ({ "Double Vocal" });
            ch2 = static_cast<int> (studio.project().mixer.size()) - 1;
            track2Id = studio.project().addTrack ("Double Vocal", model::TrackKind::audio);
            studio.project().findTrack (track2Id)->mixerChannel = ch2;
            clip2Id = studio.project().addAudioClip (track2Id, wav2.getFullPathName().toStdString(), 0.0, 12.8);
            fx2Id = studio.project().addEffect (ch2, "mrAutoPitch");

            studio.changed();
        }

        ~TestFixture()
        {
            VocalPitchEditorView::closeWindow();
            EffectEditor::closeAll();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            (void) wav1.deleteFile();
            (void) wav2.deleteFile();
        }
    };
}

TEST_CASE ("Mr Vocal PitchTune v5.1: Foreground Note Editor window order (10x reopen, 2 Live instances, intervening prompt, Esc, unload)", "[mrAutoPitch][pitchtune][windowOrder]")
{
    TestFixture fix;

    SECTION ("Embedded foreground Note Editor inside Live peer preserves z-order, drafts, zoom, and instance isolation across 10 cycles")
    {
        MrAutoPitchView live1 (fix.studio, fix.fx1Id);
        MrAutoPitchView live2 (fix.studio, fix.fx2Id);
        live1.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);
        live2.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);

        REQUIRE_FALSE (live1.isNoteEditorOpen());
        REQUIRE_FALSE (live2.isNoteEditorOpen());

        for (int iter = 0; iter < 10; ++iter)
        {
            INFO ("Foreground reopen iteration " << iter);
            REQUIRE (live1.openEmbeddedNoteEditor (fix.clip1Id));
            REQUIRE (live1.isNoteEditorOpen());
            REQUIRE_FALSE (live2.isNoteEditorOpen());

            auto* ed = live1.embeddedNoteEditor();
            REQUIRE (ed != nullptr);
            REQUIRE (ed->isEmbeddedMode());
            REQUIRE (ed->isVisible());
            REQUIRE (ed->getParentComponent() == &live1);
            REQUIRE (ed->targetClipId() == fix.clip1Id);

            if (iter == 0)
            {
                ed->analyzeSynchronouslyForPreview();
                REQUIRE (ed->noteCount() >= 6);
                ed->selectNote (1);
                ed->zoomToDetail();
                REQUIRE (ed->isDetailZoomed());
                REQUIRE (ed->setKnobValueByIndex (0, 35.0, true, false)); // Pitch Center +35 ct
                REQUIRE (ed->selectedNote() != nullptr);
                CHECK (ed->selectedNote()->centerOffsetCents == Approx (35.0f).margin (0.5f));
            }
            else
            {
                // Reopen preserves selection, Detail zoom, and unsaved draft edit!
                CHECK (ed->selectedNoteIndex() == 1);
                CHECK (ed->isDetailZoomed());
                REQUIRE (ed->selectedNote() != nullptr);
                CHECK (ed->selectedNote()->centerOffsetCents == Approx (35.0f).margin (0.5f));
            }

            // Intervening prompt/overlay inside the same window: Esc closes overlay first, then returns to Live
            ed->setMoreOverlayOpen (true);
            REQUIRE (ed->isMoreOverlayOpen());
            REQUIRE (live1.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            CHECK_FALSE (ed->isMoreOverlayOpen());
            CHECK (live1.isNoteEditorOpen());

            live1.setHelpOverlayOpen (true);
            REQUIRE (live1.isHelpOverlayOpen());
            REQUIRE (live1.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            CHECK_FALSE (live1.isHelpOverlayOpen());
            CHECK (live1.isNoteEditorOpen());

            // Next Esc returns cleanly to Live without losing draft
            REQUIRE (live1.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            CHECK_FALSE (live1.isNoteEditorOpen());
        }

        // Effect removal / project unload while embedded Note Editor is open does not crash
        REQUIRE (live1.openEmbeddedNoteEditor (fix.clip1Id));
        fix.studio.project().mixer[static_cast<size_t> (fix.ch1)].effects.clear();
        fix.studio.changed();
        CHECK_FALSE (live1.isNoteEditorOpen());
    }

    if (canCreateNativeWindows())
    {
        SECTION ("Native EffectWindow peer test: 2 Live windows + intervening prompt + 10x open + standalone clip-only topmost demotion")
        {
            juce::Component anchor;
            anchor.setBounds (40, 40, 200, 120);

            EffectEditor::open (fix.studio, fix.fx1Id, anchor);
            EffectEditor::open (fix.studio, fix.fx2Id, anchor);
            auto* live1 = EffectEditor::findOpenAutoPitchView (fix.fx1Id);
            auto* live2 = EffectEditor::findOpenAutoPitchView (fix.fx2Id);
            REQUIRE (live1 != nullptr);
            REQUIRE (live2 != nullptr);

            for (int iter = 0; iter < 10; ++iter)
            {
                INFO ("Native window reopen iteration " << iter);
                REQUIRE (EffectEditor::openVocalPitchEditorInLiveWindow (fix.fx1Id, fix.clip1Id));
                REQUIRE (live1->isNoteEditorOpen());
                REQUIRE_FALSE (live2->isNoteEditorOpen());
                auto* ed = live1->embeddedNoteEditor();
                REQUIRE (ed != nullptr);
                // Same top-level window peer as Live 1 (never stuck behind an alwaysOnTop sibling!)
                REQUIRE (ed->getTopLevelComponent() == live1->getTopLevelComponent());
                REQUIRE_FALSE (VocalPitchEditorView::isStandaloneWindowOpen());

                if (iter == 0)
                {
                    ed->analyzeSynchronouslyForPreview();
                    ed->selectNote (0);
                    ed->setKnobValueByIndex (0, -25.0, true, false);
                }
                else
                {
                    REQUIRE (ed->selectedNote() != nullptr);
                    CHECK (ed->selectedNote()->centerOffsetCents == Approx (-25.0f).margin (0.5f));
                }

                // Intervening owner-contained overlay on Live 1
                live1->setControlsDrawerOpen (true);
                REQUIRE (live1->isControlsDrawerOpen());
                live1->setControlsDrawerOpen (false);
                REQUIRE (live1->isNoteEditorOpen());

                live1->closeEmbeddedNoteEditor (false);
                REQUIRE_FALSE (live1->isNoteEditorOpen());
            }

            // Standalone clip-only opening (when no Live window hosts it): PitchTuneWindow is NEVER globally alwaysOnTop,
            // and open EffectWindows temporarily demote topmost while standalone is active and restore it on close!
            VocalPitchEditorView::open (fix.studio, fix.clip2Id, model::invalidId, &anchor, {});
            REQUIRE (VocalPitchEditorView::isStandaloneWindowOpen());
            auto* standalone = VocalPitchEditorView::activeStandaloneView();
            REQUIRE (standalone != nullptr);
            if (auto* dw = dynamic_cast<juce::DocumentWindow*> (standalone->getTopLevelComponent()))
                CHECK_FALSE (dw->isAlwaysOnTop());
            if (auto* liveDw = dynamic_cast<juce::DocumentWindow*> (live1->getTopLevelComponent()))
                CHECK_FALSE (liveDw->isAlwaysOnTop());

            VocalPitchEditorView::closeWindow();
            CHECK_FALSE (VocalPitchEditorView::isStandaloneWindowOpen());
            if (auto* liveDw = dynamic_cast<juce::DocumentWindow*> (live1->getTopLevelComponent()))
                CHECK (liveDw->isAlwaysOnTop());

            EffectEditor::closeAll();
        }
    }
}

TEST_CASE ("Mr Vocal PitchTune v5.1: Live UI contract (37-key keyboard, circular meter, 7 vocal ranges, A4 stepper, presets, A/B, zero linear sliders)", "[mrAutoPitch][pitchtune][live]")
{
    TestFixture fix;
    MrAutoPitchView view (fix.studio, fix.fx1Id);
    view.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);

    SECTION ("Exact 37-key C2..C5 keyboard layout and black-first hit testing")
    {
        const auto& layout = MrAutoPitchView::keyboardLayout();
        REQUIRE (layout.size() == 37);
        CHECK (layout.front().midi == 36); // C2
        CHECK (layout.back().midi == 72);  // C5
        int whites = 0, blacks = 0;
        for (int i = 0; i < 37; ++i)
        {
            CHECK (layout[static_cast<size_t> (i)].midi == 36 + i);
            if (layout[static_cast<size_t> (i)].black) ++blacks; else ++whites;
        }
        CHECK (whites == 22);
        CHECK (blacks == 15);

        // Hit-test C2, C5, C#3 (MIDI 49, black), and exposed lower portion of C3 (MIDI 48, white)
        const auto c2 = layout[0].logicalBounds;
        const auto c5 = layout[36].logicalBounds;
        const auto c3 = layout[12].logicalBounds;
        const auto cs3 = layout[13].logicalBounds;
        CHECK (MrAutoPitchView::hitTestKeyboardLogical (c2.getCentre()) == 36);
        CHECK (MrAutoPitchView::hitTestKeyboardLogical (c5.getCentre()) == 72);
        CHECK (MrAutoPitchView::hitTestKeyboardLogical (cs3.getCentre()) == 49);
        CHECK (MrAutoPitchView::hitTestKeyboardLogical ({ c3.getCentreX(), c3.getBottom() - 8.0f }) == 48);
    }

    SECTION ("Song Info link, manual 37-key toggle (1 undo, never modifies Song Info, >=1 pitch class), Follow reactivation")
    {
        CHECK (fix.studio.project().info[model::SongField::key] == "D major");
        const auto* fx = fix.studio.project().findEffect (fix.fx1Id);
        REQUIRE (fx != nullptr);
        CHECK (fx->params.at ("followSongKey") == Approx (1.0f));

        // Toggling C#3 (MIDI 49, pc=1) disables C# across all octaves, switches to Manual+Custom in 1 undo, never touches Song Info!
        view.togglePianoKeyMidi (49);
        fx = fix.studio.project().findEffect (fix.fx1Id);
        CHECK (fix.studio.project().info[model::SongField::key] == "D major");
        CHECK (fx->params.at ("followSongKey") == Approx (0.0f));
        CHECK (fx->params.at ("scale") == Approx (5.0f)); // Custom
        CHECK (fx->params.at ("note1") == Approx (0.0f));

        // Single undo restores Follow Song Info
        REQUIRE (fix.studio.undo());
        fx = fix.studio.project().findEffect (fix.fx1Id);
        CHECK (fx->params.at ("followSongKey") == Approx (1.0f));

        // Disabling 11 of 12 pitch classes leaves the last active pitch class protected (>= 1 active)
        view.setFollowSongInfo (false);
        view.setManualScale (0); // Chromatic
        for (int pc = 0; pc < 12; ++pc)
            view.togglePianoKeyMidi (36 + pc);
        fx = fix.studio.project().findEffect (fix.fx1Id);
        int activeCount = 0;
        for (int pc = 0; pc < 12; ++pc)
            if (fx->params.at ("note" + std::to_string (pc)) >= 0.5f)
                ++activeCount;
        CHECK (activeCount >= 1);

        // Re-enabling Follow Song Info restores Song Info link cleanly
        view.setFollowSongInfo (true);
        CHECK (fix.studio.project().findEffect (fix.fx1Id)->params.at ("followSongKey") == Approx (1.0f));
    }

    SECTION ("7 Vocal Range profiles + Legacy restore, A4 reference stepper & typed entry")
    {
        for (int p = 1; p <= 7; ++p)
        {
            view.setVocalProfile (p);
            CHECK (fix.studio.project().findEffect (fix.fx1Id)->params.at ("vocalProfile") == Approx (static_cast<float> (p)));
        }
        view.setLegacyVoiceRange (2); // Legacy High
        CHECK (fix.studio.project().findEffect (fix.fx1Id)->params.at ("vocalProfile") == Approx (0.0f));
        CHECK (fix.studio.project().findEffect (fix.fx1Id)->params.at ("voiceRange") == Approx (2.0f));

        CHECK (view.currentRefHz() == Approx (440.0));
        view.stepRefHz (+0.10);
        CHECK (view.currentRefHz() == Approx (440.10).margin (0.005));
        view.stepRefHz (-0.01);
        CHECK (view.currentRefHz() == Approx (440.09).margin (0.005));
        REQUIRE (view.commitRefHzText ("442.00 Hz"));
        CHECK (view.currentRefHz() == Approx (442.00).margin (0.005));
        REQUIRE (view.commitRefHzText ("430"));
        CHECK (view.currentRefHz() == Approx (430.00).margin (0.005));
        REQUIRE (view.commitRefHzText ("450"));
        CHECK (view.currentRefHz() == Approx (450.00).margin (0.005));
        CHECK_FALSE (view.commitRefHzText ("not-a-number"));
    }

    SECTION ("Circular meter math: dead center, +/-25 ct, >+/-100 ct unclamped text with clamped arc, Hold, and silence")
    {
        REQUIRE (view.commitRefHzText ("440.00"));
        dsp::mrAutoPitch::Telemetry t;
        t.voiced = true;
        t.targetMidi = 69; // A4
        t.detectedMidi = 69.0f;
        t.refHz = 440.0f;
        t.detectedHz = 440.0f;
        t.sequence = 1;
        view.setPreviewTelemetry (t);
        auto r = view.currentMeterReading();
        CHECK (r.valid);
        CHECK (r.signedCents == Approx (0.0).margin (0.05));
        CHECK (r.clampedCents == Approx (0.0).margin (0.05));

        // +145 cents sharp: text shows unclamped +145 ct while arc clamps at +100 ct
        t.detectedHz = static_cast<float> (440.0 * std::pow (2.0, 145.0 / 1200.0));
        t.sequence = 2;
        view.setPreviewTelemetry (t);
        r = view.currentMeterReading();
        CHECK (r.signedCents == Approx (145.0).margin (0.2));
        CHECK (r.clampedCents == Approx (100.0).margin (0.01));

        // Hold freezes reading even when silence arrives
        view.setHoldEnabled (true);
        t.voiced = false;
        t.detectedHz = 0.0f;
        t.sequence = 3;
        view.setPreviewTelemetry (t);
        const auto held = view.currentMeterReading();
        CHECK (held.valid);
        CHECK (held.signedCents == Approx (145.0).margin (0.2));

        // Releasing Hold clears stale reading on silence
        view.setHoldEnabled (false);
        const auto silent = view.currentMeterReading();
        CHECK_FALSE (silent.valid);
    }

    SECTION ("Character presets preserve key/range/ref/formant/trim, A/B + copy + Restore + Bypass + zero linear sliders")
    {
        view.setVocalProfile (3); // Tenor
        REQUIRE (view.commitRefHzText ("442.00"));
        view.setFormantPreserve (true);
        REQUIRE (view.commitLiveKnobText (8, "-2.5 dB")); // Out Trim

        view.recallFactoryPreset (3); // Hard Modern
        CHECK (view.currentRefHz() == Approx (442.0).margin (0.01));
        CHECK (fix.studio.project().findEffect (fix.fx1Id)->params.at ("vocalProfile") == Approx (3.0f));
        CHECK (view.liveKnobValue (8) == Approx (-2.5).margin (0.05));

        // A/B isolation and directional copy
        REQUIRE (view.commitLiveKnobText (0, "12 ms"));
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        REQUIRE (view.commitLiveKnobText (0, "85 ms"));
        view.selectBank (0);
        CHECK (view.liveKnobValue (0) == Approx (12.0).margin (0.5));
        view.copyActiveBankToOther();
        view.selectBank (1);
        CHECK (view.liveKnobValue (0) == Approx (12.0).margin (0.5));

        // Bypass toggles independently of A/B
        view.setBypassed (true);
        CHECK (view.isBypassed());
        view.selectBank (0);
        CHECK (view.isBypassed());
        view.setBypassed (false);

        // Zero horizontal/vertical linear sliders anywhere in Live View
        CHECK (countLinearHorizontalSliders (view) == 0);
    }
}

TEST_CASE ("Mr Vocal PitchTune v5.1: Note Editor UI contract (sparse ruler, Fit/Detail, tools, 8 rotary knobs, global trims, undo, revert)", "[mrAutoPitch][pitchtune][noteEditor]")
{
    TestFixture fix;
    MrAutoPitchView live (fix.studio, fix.fx1Id);
    live.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);
    REQUIRE (live.openEmbeddedNoteEditor (fix.clip1Id));
    auto* ed = live.embeddedNoteEditor();
    REQUIRE (ed != nullptr);
    ed->analyzeSynchronouslyForPreview();
    REQUIRE (ed->noteCount() >= 6);

    // Zero linear horizontal/vertical sliders anywhere in Note Editor
    CHECK (countLinearHorizontalSliders (*ed) == 0);

    // Sparse time ruler guarantees ticks >= 65 logical px apart across zoom levels
    for (double span : { 0.8, 2.35, 6.4, 15.0, 48.0, 140.0 })
    {
        const double step = VocalPitchEditorView::chooseSparseTimeStep (span, 886.0f);
        const double pxSpacing = (step / span) * 886.0;
        CHECK (pxSpacing >= 65.0);
    }

    // Opens in Fit full-phrase mode, switches cleanly to Detail (~2.35 s) and back
    CHECK_FALSE (ed->isDetailZoomed());
    ed->zoomToDetail();
    CHECK (ed->isDetailZoomed());
    CHECK (ed->visibleSpanSec() == Approx (2.35).margin (0.35));
    ed->fitFullPhrase();
    CHECK_FALSE (ed->isDetailZoomed());

    // Global Sibilance (6) & Breath (7) trims remain active even with NO note selected
    ed->selectNote (-1);
    CHECK (ed->selectedNote() == nullptr);
    REQUIRE (ed->setKnobValueByIndex (6, -4.5, true, false));
    REQUIRE (ed->setKnobValueByIndex (7, -6.0, true, false));
    CHECK (ed->knobValueByIndex (6) == Approx (-4.5).margin (0.05));
    CHECK (ed->knobValueByIndex (7) == Approx (-6.0).margin (0.05));

    // Per-note edits: pitch, protect, snap, split, join, reset, undo/redo
    ed->selectNote (0);
    REQUIRE (ed->selectedNote() != nullptr);
    REQUIRE (ed->setKnobValueByIndex (0, 42.0, true, false));
    CHECK (ed->selectedNote()->centerOffsetCents == Approx (42.0f).margin (0.5f));
    CHECK (ed->canUndoDraft());
    REQUIRE (ed->undoDraft());
    CHECK (ed->selectedNote()->centerOffsetCents == Approx (0.0f).margin (0.5f));
    REQUIRE (ed->redoDraft());
    CHECK (ed->selectedNote()->centerOffsetCents == Approx (42.0f).margin (0.5f));

    // Protect locks note against Snap to Scale
    ed->toggleProtectSelected();
    CHECK (ed->selectedNote()->locked);
    ed->snapSelectedToScale (true);
    CHECK (ed->selectedNote()->centerOffsetCents == Approx (42.0f).margin (0.5f));
    ed->toggleProtectSelected();
    CHECK_FALSE (ed->selectedNote()->locked);

    // Split & Join
    const int beforeCount = ed->noteCount();
    const double midT = 0.5 * (ed->selectedNote()->startSec + ed->selectedNote()->endSec);
    REQUIRE (ed->splitNoteAt (0, midT));
    CHECK (ed->noteCount() == beforeCount + 1);
    ed->selectNote (0);
    REQUIRE (ed->joinSelectedWithNext());
    CHECK (ed->noteCount() == beforeCount);

    // Audition modes cycle cleanly
    ed->applyAuditionMode (VocalPitchEditorView::AuditionMode::original);
    CHECK (ed->currentAuditionMode() == VocalPitchEditorView::AuditionMode::original);
    ed->applyAuditionMode (VocalPitchEditorView::AuditionMode::edited);
    CHECK (ed->currentAuditionMode() == VocalPitchEditorView::AuditionMode::edited);
    ed->applyAuditionMode (VocalPitchEditorView::AuditionMode::editedPlusLive);
    CHECK (ed->currentAuditionMode() == VocalPitchEditorView::AuditionMode::editedPlusLive);

    // Tool switching
    for (auto t : { VocalPitchEditorView::Tool::select, VocalPitchEditorView::Tool::pitch,
                    VocalPitchEditorView::Tool::time, VocalPitchEditorView::Tool::curve,
                    VocalPitchEditorView::Tool::split, VocalPitchEditorView::Tool::hand })
    {
        ed->setTool (t);
        CHECK (ed->currentTool() == t);
    }

    // Revert original clears edits cleanly
    ed->revertToOriginal();
    CHECK (ed->knobValueByIndex (6) == Approx (0.0).margin (0.05));
    CHECK (ed->knobValueByIndex (7) == Approx (0.0).margin (0.05));
}

TEST_CASE ("Mr Vocal PitchTune v5.1: All 14 Looks + custom JSON Look + 50%..200% scaling + legacy DSP parity + visual captures", "[mrAutoPitch][pitchtune][looks][parity]")
{
    TestFixture fix;

    // 1. Legacy DSP parity & determinism check (0.0f bit-exact against baseline when MS_PITCHTUNE_CAPTURE_DIR is set)
    const auto afterAudio = renderCanonicalLegacySuite();
    const auto afterAudio2 = renderCanonicalLegacySuite();
    REQUIRE (afterAudio == afterAudio2);

    const auto capDir = envCaptureDir();
    if (! capDir.empty())
    {
        const std::filesystem::path outRoot (capDir);
        std::filesystem::create_directories (outRoot);
        const auto baseBin = outRoot.parent_path() / "baseline" / "baseline_audio_parity.bin";
        if (std::filesystem::exists (baseBin))
        {
            std::ifstream in (baseBin, std::ios::binary);
            REQUIRE (in.good());
            std::vector<float> baselineAudio (afterAudio.size(), 0.0f);
            in.read (reinterpret_cast<char*> (baselineAudio.data()),
                     static_cast<std::streamsize> (baselineAudio.size() * sizeof (float)));
            REQUIRE (in.gcount() == static_cast<std::streamsize> (baselineAudio.size() * sizeof (float)));
            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::abs (afterAudio[i] - baselineAudio[i]));
            INFO ("Legacy DSP parity maxDiff = " << maxDiff);
            REQUIRE (maxDiff == 0.0f);
            std::ofstream rep (outRoot / "legacy_audio_parity.txt", std::ios::binary);
            rep << "samples=" << afterAudio.size() << "\nmaxDiff=" << maxDiff << "\n";
        }
    }

    // 2. Render Live & Note Editor across ALL 14 factory Looks + custom JSON Look + 50%..200% zoom
    MrAutoPitchView view (fix.studio, fix.fx1Id);
    view.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);
    view.setVocalProfile (4); // Alto (matches reference)

    dsp::mrAutoPitch::Telemetry preview;
    preview.voiced = true;
    preview.targetMidi = 69; // A4
    preview.detectedMidi = 68.93f;
    preview.refHz = 440.0f;
    preview.detectedHz = static_cast<float> (440.0 * std::pow (2.0, -7.0 / 1200.0)); // -7 ct (438.2 Hz)
    preview.sequence = 1;
    view.setPreviewTelemetry (preview);

    const auto& looks = factoryLooks();
    REQUIRE (looks.size() == 14u);
    for (const auto& lk : looks)
    {
        applyLook (lk.id);
        fix.lf.applyTokens();
        view.lookAndFeelChanged();
        const auto img = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 50000);
    }

    // Custom JSON Look load & live refresh (Midnight Mint)
    {
        const auto customPath = std::filesystem::path (MS_SOURCE_DIR) / "resources/themes/examples/Midnight-Mint.mrtheme.json";
        if (std::filesystem::exists (customPath))
        {
            std::ifstream in (customPath, std::ios::binary);
            REQUIRE (in.good());
            const std::string raw ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
            const auto parsed = model::theme::parseThemeJson (raw);
            REQUIRE (parsed.theme.has_value());
            applyThemeDocument (*parsed.theme);
            fix.lf.applyTokens();
            view.lookAndFeelChanged();
            const auto img = view.createComponentSnapshot (view.getLocalBounds());
            CHECK (countNonUniformPixels (img) > 50000);
        }
    }

    // Scaling 50%..200%
    applyLook ("moss-signal");
    fix.lf.applyTokens();
    view.lookAndFeelChanged();
    for (float sc : { 0.5f, 1.0f, 1.5f, 2.0f })
    {
        view.setSize (juce::roundToInt (MrAutoPitchView::baseWidth * sc),
                      juce::roundToInt (MrAutoPitchView::baseHeight * sc));
        const auto img = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (img) > 10000);
    }

    // 3. Optional QA visual PNG captures (strictly gated behind MS_PITCHTUNE_CAPTURE_DIR)
    if (! capDir.empty())
    {
        const std::filesystem::path outRoot (capDir);
        std::filesystem::create_directories (outRoot);

        // Live 100%, 50%, 150%, 200% (Moss Signal)
        applyLook ("moss-signal");
        view.lookAndFeelChanged();
        view.setSize (960, 680);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_100.png");

        view.setSize (480, 340);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_50.png");

        view.setSize (1440, 1020);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_150.png");

        view.setSize (1920, 1360);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_200.png");

        // Live Porcelain (light) & High Contrast
        view.setSize (960, 680);
        applyLook ("porcelain");
        fix.lf.applyTokens();
        view.lookAndFeelChanged();
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_porcelain.png");

        applyLook ("high-contrast");
        fix.lf.applyTokens();
        view.lookAndFeelChanged();
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_high_contrast.png");

        // Live Sea Glass + A4=442 Hz + Tenor + Manual Override
        applyLook ("sea-glass");
        fix.lf.applyTokens();
        view.setVocalProfile (3);
        (void) view.commitRefHzText ("442.00");
        preview.refHz = 442.0f;
        preview.detectedHz = static_cast<float> (442.0 * std::pow (2.0, 14.0 / 1200.0));
        preview.sequence = 2;
        view.setPreviewTelemetry (preview);
        view.lookAndFeelChanged();
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_sea_glass_a442.png");

        // Restore Moss Signal + 440 Hz for Note Editor Fit & Detail captures
        applyLook ("moss-signal");
        fix.lf.applyTokens();
        (void) view.commitRefHzText ("440.00");
        view.setVocalProfile (4);
        view.lookAndFeelChanged();

        REQUIRE (view.openEmbeddedNoteEditor (fix.clip1Id));
        auto* ed = view.embeddedNoteEditor();
        REQUIRE (ed != nullptr);
        ed->analyzeSynchronouslyForPreview();
        ed->fitFullPhrase();
        ed->selectNote (2);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "note_editor_fit_100.png");

        // Note Editor Detail (100% + edited pitch offset so original ghost + gold contour show clearly)
        ed->zoomToDetail();
        (void) ed->setKnobValueByIndex (0, 32.0, true, false);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "note_editor_detail_100.png");

        // Note Editor Detail at 150%
        view.setSize (1440, 1020);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "note_editor_detail_150.png");

        // Note Editor Detail in Porcelain (light Look) & Studio Night with Curve tool
        view.setSize (960, 680);
        applyLook ("porcelain");
        fix.lf.applyTokens();
        view.lookAndFeelChanged();
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "note_editor_porcelain.png");

        applyLook ("studio-night");
        fix.lf.applyTokens();
        ed->setTool (VocalPitchEditorView::Tool::curve);
        view.lookAndFeelChanged();
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "note_editor_detail_curve_studio_night.png");

        // Controls drawer & Help overlay captures
        view.closeEmbeddedNoteEditor (false);
        applyLook ("moss-signal");
        view.lookAndFeelChanged();
        view.setHelpOverlayOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outRoot / "live_help_overlay.png");
        view.setHelpOverlayOpen (false);
    }
}
