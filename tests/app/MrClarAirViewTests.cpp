#include "LiveSoundRig.h"

#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrClarAirView.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
namespace mc = ms::dsp::mrClarAir;

namespace
{
    struct Rig
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ui::StudioLookAndFeel look;
        Studio studio;
        model::Id id = model::invalidId;
        std::unique_ptr<MrClarAirView> view;

        Rig()
        {
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            ui::applyLook ("studio-night");
            if (studio.project().mixer.size() < 2)
                studio.project().mixer.resize (2);
            id = studio.project().addEffect (1, "mrClarAir");
            studio.changed();
            view = std::make_unique<MrClarAirView> (studio, id);
            view->setSize (MrClarAirView::baseWidth, MrClarAirView::baseHeight);
        }
        ~Rig()
        {
            view.reset();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }
        float param (const char* name)
        {
            const auto& p = studio.project().findEffect (id)->params;
            const auto it = p.find (name);
            return it != p.end() ? it->second : mc::specs()[static_cast<size_t> (dsp::paramIndex (dsp::EffectType::mrClarAir, name))].defaultValue;
        }
        void set (std::initializer_list<std::pair<const char*, float>> values)
        {
            for (const auto& [name, v] : values)
                studio.project().findEffect (id)->params[name] = v;
            studio.changed();
        }
    };
}

TEST_CASE ("Mr ClarAir view: the pad maps travel, moves both bands in one undo step and can be cancelled", "[ui][v51][mrclarair]")
{
    CHECK (MrClarAirView::padShare (0.5f, false) == Approx (0.5f));
    CHECK (MrClarAirView::padShare (0.5f, true) == Approx (0.25f));
    for (const bool fine : { false, true })
        for (const float t : { 0.0f, 0.3f, 1.0f })
            CHECK (MrClarAirView::padTravel (MrClarAirView::padShare (t, fine), fine) == Approx (t).margin (1.0e-5));

    Rig rig;
    auto& v = *rig.view;
    v.padDrag ({ 0.2f, 0.2f }, true);
    v.padDrag ({ 0.5f, 0.5f }, false);
    v.padEnd (true);
    CHECK (rig.param ("shineDb1") == Approx (3.0f));
    CHECK (rig.param ("contourDb1") == Approx (3.8f).margin (0.051));   // a quarter of 15
    v.setFine (false);
    CHECK (rig.param ("shineDb1") == Approx (3.0f));                    // the sound stays
    v.padDrag ({ 0.5f, 1.0f }, true);
    CHECK (rig.param ("shineDb1") == Approx (6.0f));
    CHECK (rig.param ("contourDb1") == Approx (15.0f));
    v.padEnd (false);                                                   // Escape
    CHECK (rig.param ("shineDb1") == Approx (3.0f));
    v.padDrag ({ 1.0f, 0.0f }, false);                                  // late drags after a cancel do nothing
    CHECK (rig.param ("shineDb1") == Approx (3.0f));

    Rig two;
    two.view->padDrag ({ 0.2f, 0.2f }, true);
    two.view->padDrag ({ 1.0f, 1.0f }, false);
    two.view->padEnd (true);
    two.studio.undo();
    CHECK (two.param ("shineDb1") == Approx (0.0f));
    CHECK (two.param ("contourDb1") == Approx (0.0f));
    two.studio.redo();
    CHECK (two.param ("shineDb1") == Approx (12.0f));

    two.view->setCut (true);
    two.view->padDrag ({ 0.0f, 0.5f }, true);
    two.view->padEnd (true);
    CHECK (two.view->dialText (MrClarAirView::contourDial) == juce::String::fromUTF8 ("\xE2\x88\x92") + "1.8 dB");   // a quarter of 7
}

TEST_CASE ("Mr ClarAir view: switching to Cut trims the amount once, and undo brings it back", "[ui][v51][mrclarair]")
{
    Rig rig;
    auto& v = *rig.view;
    REQUIRE (v.commitText (MrClarAirView::contourDial, "10"));
    v.setCut (true);
    CHECK (rig.param ("contourDb1") == Approx (7.0f));
    CHECK (rig.param ("contourCut1") == Approx (1.0f));
    v.setCut (false);
    CHECK (rig.param ("contourDb1") == Approx (7.0f));
    rig.studio.undo();
    rig.studio.undo();
    CHECK (rig.param ("contourDb1") == Approx (10.0f));
    CHECK (rig.param ("contourCut1") == Approx (0.0f));

    // Automation or a drawer edit can leave more than Cut plays. It is shown, not rewritten.
    rig.set ({ { "contourCut1", 1.0f }, { "contourDb1", 10.0f } });
    CHECK (rig.param ("contourDb1") == Approx (10.0f));
    CHECK (v.contourCaption() == "Stored 10.0, Cut stops at 7");
    CHECK (v.dialText (MrClarAirView::contourDial).endsWith ("7.0 dB"));
}

TEST_CASE ("Mr ClarAir view: Halve and the lanes touch only the part being edited", "[ui][v51][mrclarair]")
{
    Rig rig;
    auto& v = *rig.view;
    rig.set ({ { "contourCut1", 1.0f }, { "contourDb1", 2.2f }, { "shineDb1", 3.6f }, { "contourDb2", 4.0f }, { "shineDb2", 2.0f }, { "outputDb", -0.5f } });
    v.halve();
    CHECK (rig.param ("contourDb1") == Approx (1.1f));
    CHECK (rig.param ("shineDb1") == Approx (1.8f));
    CHECK (rig.param ("contourDb2") == Approx (4.0f));
    CHECK (rig.param ("outputDb") == Approx (-0.5f));
    rig.studio.undo();
    CHECK (v.dialText (MrClarAirView::shineDial) == "+3.6 dB");

    v.selectLane (1);
    CHECK (v.lane() == 0);   // Stereo has one lane
    v.setMode (2);
    CHECK (v.lane() == 1);
    CHECK (v.knob (MrClarAirView::contourDial).getValue() == Approx (4.0));
    v.setShineShape (3);
    v.setContourShape (0);
    v.setShineIn (false);
    CHECK (rig.param ("shineShape2") == Approx (3.0f));
    CHECK (rig.param ("shineShape1") == Approx (1.0f));
    CHECK (rig.param ("contourShape2") == Approx (0.0f));
    CHECK (rig.param ("shineIn2") == Approx (0.0f));
    // The buttons and dials on screen follow every edit, not only the saved values.
    const auto lit = [&] (const juce::String& text)
    {
        for (auto* c : v.getChildren())
            if (auto* b = dynamic_cast<AirButton*> (c); b != nullptr && b->isVisible() && b->text == text)
                return b->getToggleState();
        FAIL ("no button called " << text);
        return false;
    };
    CHECK (lit ("Breath"));
    CHECK_FALSE (lit ("Bright"));
    CHECK (lit ("Broad"));
    CHECK_FALSE (lit ("Upper"));
    CHECK (lit ("Side"));
    v.commitText (MrClarAirView::contourDial, "12");
    CHECK (v.knob (MrClarAirView::contourDial).getValue() == Approx (12.0));
    v.setMode (0);
    CHECK (v.dialText (MrClarAirView::shineDial) == "+3.6 dB");
    CHECK (rig.param ("shineShape2") == Approx (3.0f));   // waiting for the next time
}

TEST_CASE ("Mr ClarAir view: typed values, keys and Match", "[ui][v51][mrclarair]")
{
    Rig rig;
    auto& v = *rig.view;
    CHECK (v.commitText (MrClarAirView::shineDial, "3,5 dB"));
    CHECK (rig.param ("shineDb1") == Approx (3.5f));
    CHECK (v.commitText (MrClarAirView::outputDial, "-99"));
    CHECK (rig.param ("outputDb") == Approx (-12.0f));
    CHECK_FALSE (v.commitText (MrClarAirView::shineDial, "loud"));
    CHECK_FALSE (v.commitText (MrClarAirView::shineDial, ""));
    CHECK (rig.param ("shineDb1") == Approx (3.5f));

    auto& pad = v.padComponent();
    CHECK (pad.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (rig.param ("shineDb1") == Approx (3.6f));
    CHECK (pad.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (rig.param ("contourDb1") == Approx (1.0f));
    CHECK_FALSE (pad.keyPressed (juce::KeyPress ('x')));

    v.commitText (MrClarAirView::outputDial, "0");
    v.applyMatch (-18.0f, -17.0f);
    CHECK (rig.param ("outputDb") == Approx (-1.0f));
    v.applyMatch (-70.0f, -70.0f);
    CHECK (rig.param ("outputDb") == Approx (-1.0f));
    rig.studio.undo();
    CHECK (rig.param ("outputDb") == Approx (0.0f));
    CHECK (rig.param ("shineDb1") == Approx (3.6f));
}

TEST_CASE ("Mr ClarAir view: the graph follows the lane, leaves out the trims and goes flat on bypass", "[ui][v51][mrclarair]")
{
    Rig rig;
    auto& v = *rig.view;
    rig.set ({ { "shineDb1", 6.0f }, { "contourDb2", 6.0f }, { "contourShape2", 0.0f } });
    const auto top = v.shownResponseDb (12000.0);
    CHECK (top > 3.0);
    CHECK (airGraphRate (0.0) == 48000.0);       // no audio device open
    CHECK (airGraphRate (96000.0) == 96000.0);
    rig.set ({ { "inputDb", 6.0f }, { "outputDb", -9.0f } });
    CHECK (v.shownResponseDb (12000.0) == Approx (top));
    v.setMode (1);
    v.selectLane (1);
    CHECK (v.shownResponseDb (2000.0) > 3.0);

    mc::Telemetry t;
    t.vuDb = -16.5f;
    t.inputClipped = true;
    v.setPreviewTelemetry (t);
    CHECK (v.vuText() == "+1.5 VU");
    v.setVuReference (-14);
    CHECK (v.vuText() == juce::String::fromUTF8 ("\xE2\x88\x92") + "2.5 VU");
    CHECK (v.clipButton().getTitle() == "Clip in");
    v.clipButton().onClick();
    CHECK (v.clipButton().getTitle() == "No clip");

    rig.studio.project().findEffect (rig.id)->bypassed = true;
    rig.studio.changed();
    CHECK (v.shownResponseDb (12000.0) == Approx (0.0));
    CHECK (v.vuText() == "Bypassed, no reading");
    CHECK_FALSE (v.matchButton().isEnabled());
}

TEST_CASE ("Mr ClarAir view: controls are at least 24 px, inside the window and apart at every size, in every Look", "[ui][v51][mrclarair]")
{
    Rig rig;
    auto& v = *rig.view;
    v.setMode (2);
    for (const int percent : { 50, 60, 74, 75, 100, 125, 150, 200 })
    {
        v.setSize (MrClarAirView::baseWidth * percent / 100, MrClarAirView::baseHeight * percent / 100);
        const auto content = v.getLocalBounds();
        std::vector<std::pair<juce::String, juce::Rectangle<int>>> boxes;
        for (auto* c : v.getChildren())
            if (c->isVisible() && (dynamic_cast<AirButton*> (c) != nullptr || dynamic_cast<AirReadout*> (c) != nullptr
                                   || dynamic_cast<ui::Knob*> (c) != nullptr || c == &v.padComponent()))
                boxes.emplace_back (c->getTitle(), c->getBounds());
        CHECK (boxes.size() == (percent < 75 ? 23u : 31u));
        for (size_t a = 0; a < boxes.size(); ++a)
        {
            INFO (percent << "% " << boxes[a].first << " " << boxes[a].second.toString());
            CHECK (std::min (boxes[a].second.getWidth(), boxes[a].second.getHeight()) >= 24);
            CHECK (content.contains (boxes[a].second));
            for (size_t b = a + 1; b < boxes.size(); ++b)
            {
                INFO ("against " << boxes[b].first << " " << boxes[b].second.toString());
                CHECK_FALSE (boxes[a].second.intersects (boxes[b].second));
            }
        }
    }
    v.setSize (MrClarAirView::baseWidth, MrClarAirView::baseHeight);
    for (const auto& look : ui::factoryLooks())
    {
        ui::applyLook (look.id);
        rig.look.applyTokens();
        const auto image = v.createComponentSnapshot (v.getLocalBounds(), false);
        INFO (look.id);
        CHECK (image.isValid());
        CHECK (image.getPixelAt (200, 445) == ui::colour::raised);
    }
    ui::applyLook ("studio-night");
}

TEST_CASE ("Mr ClarAir: both lanes survive a save, and window choices never reach the song", "[songfile][mrclarair]")
{
    Rig rig;
    auto& v = *rig.view;
    v.setMode (2);
    v.selectLane (1);
    v.commitText (MrClarAirView::shineDial, "2.2");
    v.setShineShape (3);
    v.setGraphShown (false);
    v.setFine (false);
    v.setVuReference (-20);

    model::Project loaded;
    REQUIRE (projectFromJson (projectToJson (rig.studio.project()), loaded).ok());
    const auto& back = loaded.mixer[1].effects.back();
    CHECK (back.type == "mrClarAir");
    CHECK (back.params.at ("mode") == Approx (2.0f));
    CHECK (back.params.at ("shineDb2") == Approx (2.2f));
    CHECK (back.params.at ("shineShape2") == Approx (3.0f));
    for (const auto& [name, value] : back.params)
        CHECK (dsp::paramIndex (dsp::EffectType::mrClarAir, name) >= 0);
}

TEST_CASE ("Mr ClarAir: the guide opens and shows no internal ids", "[guides][mrclarair]")
{
    const auto* g = guides::find ("mr-clarair");
    REQUIRE (g != nullptr);
    CHECK (g->steps.size() == 7);
    for (const auto& s : g->steps)
        CHECK (s.body.find ("mrClarAir") == std::string::npos);
}

TEST_CASE ("Mr ClarAir, playing: Match evens out the loudness, meters move, and bypass gives the sound back", "[ui][live][mrclarair]")
{
    test::LiveSoundRig rig ([] (double t, int)
    {
        const auto s = [t] (double hz, double amp) { return amp * std::sin (2.0 * std::numbers::pi * hz * t); };
        return static_cast<float> (s (200.0, 0.1) + s (3200.0, 0.05) + s (11000.0, 0.03));
    });
    const auto id = rig.add ("mrClarAir", { { "contourDb1", 6.0f }, { "shineDb1", 6.0f } });
    MrClarAirView v (rig.studio, id);
    v.setSize (MrClarAirView::baseWidth, MrClarAirView::baseHeight);
    test::Window window (v);
    REQUIRE (window.show());
    const auto output = [&] { return static_cast<float> (v.knob (MrClarAirView::outputDial).getValue()); };

    rig.play();
    rig.run (0.7);
    const auto t = mc::readTelemetry (*rig.studio.player().builtInEffect (id));
    CHECK (t.outputPeakDb[0] > t.inputPeakDb[0] + 1.0f);
    CHECK_FALSE (v.vuText().contains (juce::String::fromUTF8 ("\xE2\x88\x9E")));

    // The graph shows the sound itself: the 11 kHz tone stands clear, and comes out louder than it went in.
    REQUIRE (v.soundShown (false).isVisible());
    REQUIRE (v.soundShown (true).isVisible());
    CHECK (v.soundShown (true).levelAt (11000.0) > v.soundShown (true).levelAt (6500.0) + 15.0f);
    CHECK (v.soundShown (true).levelAt (11000.0) > v.soundShown (false).levelAt (11000.0) + 4.0f);
    CHECK (std::abs (v.soundShown (true).levelAt (200.0) - v.soundShown (false).levelAt (200.0)) < 1.0f);
    if (const auto folder = juce::SystemStats::getEnvironmentVariable ("MS_LIVE_SHOTS", {}); folder.isNotEmpty())
    {
        juce::FileOutputStream file (juce::File (folder).getChildFile ("mr-clarair-live.png"));
        juce::PNGImageFormat().writeImageToStream (v.createComponentSnapshot (v.getLocalBounds()), file);
    }

    v.matchButton().onClick();
    REQUIRE (v.isMatching());
    REQUIRE (rig.runUntil ([&] { return ! v.isMatching(); }, 12.0));
    const auto first = output();
    INFO ("Output " << first);
    CHECK (first < -1.0f);
    CHECK (first > -8.0f);
    rig.run (0.3);
    v.matchButton().onClick();
    REQUIRE (rig.runUntil ([&] { return ! v.isMatching(); }, 12.0));
    CHECK (std::abs (output() - first) < 0.25f);

    rig.studio.project().findEffect (id)->bypassed = true;
    rig.studio.changed();
    rig.run (0.2);
    CHECK (v.vuText() == "Bypassed, no reading");
    CHECK (rig.runUntil ([&] { return ! v.soundShown (true).isVisible() && ! v.soundShown (false).isVisible(); }, 4.0));
    rig.studio.project().findEffect (id)->bypassed = false;
    rig.studio.changed();
    rig.run (0.7);
    CHECK (v.vuText().endsWith (" VU"));
    rig.stop();
}
