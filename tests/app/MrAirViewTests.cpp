#include "LiveSoundRig.h"

#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrAirView.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
namespace ma = ms::dsp::mrAir;

namespace
{
    struct Rig
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ui::StudioLookAndFeel look;
        Studio studio;
        model::Id id = model::invalidId;
        std::unique_ptr<MrAirView> view;

        Rig()
        {
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            ui::applyLook ("studio-night");
            if (studio.project().mixer.size() < 2)
                studio.project().mixer.resize (2);
            id = studio.project().addEffect (1, "mrAir");
            studio.changed();
            view = std::make_unique<MrAirView> (studio, id);
            view->setSize (MrAirView::baseWidth, MrAirView::baseHeight);
        }
        ~Rig()
        {
            view.reset();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }
        float param (const char* name) { return studio.project().findEffect (id)->params.at (name); }
        void drag (int index, std::initializer_list<double> to)
        {
            auto& k = view->knob (index);
            k.onDragStart();
            for (const auto v : to)
                k.setValue (v, juce::sendNotificationSync);
            k.onDragEnd();
        }
    };
}

TEST_CASE ("Mr Air view: Link keeps the distance, stops both dials at an end and is one undo step", "[ui][v51][mrair]")
{
    CHECK (MrAirView::linkedMove (50.0f, 80.0f, 40.0f) == Approx (20.0f));
    CHECK (MrAirView::linkedMove (-50.0f, 80.0f, 40.0f) == Approx (-40.0f));

    Rig rig;
    rig.drag (ma::presenceIndex, { 40.0 });
    rig.drag (ma::airIndex, { 20.0 });
    CHECK (rig.param ("presence") == Approx (40.0f));
    rig.view->linkButton().setToggleState (true, juce::dontSendNotification);
    rig.drag (ma::presenceIndex, { 50.0, 60.0 });
    CHECK (rig.param ("presence") == Approx (60.0f));
    CHECK (rig.param ("air") == Approx (40.0f));
    rig.drag (ma::airIndex, { 100.0 });
    CHECK (rig.param ("presence") == Approx (100.0f));
    CHECK (rig.param ("air") == Approx (80.0f));

    rig.studio.undo();
    CHECK (rig.param ("presence") == Approx (60.0f));
    CHECK (rig.param ("air") == Approx (40.0f));
    rig.studio.undo();
    CHECK (rig.param ("presence") == Approx (40.0f));
    CHECK (rig.param ("air") == Approx (20.0f));
    rig.studio.redo();
    CHECK (rig.param ("air") == Approx (40.0f));
}

TEST_CASE ("Mr Air view: Match changes only Trim, by the loudness difference, in one undo step", "[ui][v51][mrair]")
{
    CHECK (LoudnessMatch::matchedGain (0.0f, -18.0f, -16.73f) == Approx (-1.3f));
    CHECK (LoudnessMatch::matchedGain (-1.0f, -18.0f, -18.5f) == Approx (-0.5f));
    CHECK (LoudnessMatch::matchedGain (0.0f, -40.0f, -10.0f) == Approx (-12.0f));

    Rig rig;
    rig.drag (ma::presenceIndex, { 45.0 });
    rig.view->applyMatch (-18.0f, -17.0f);
    CHECK (rig.param ("trim") == Approx (-1.0f));
    CHECK (rig.param ("presence") == Approx (45.0f));
    rig.view->applyMatch (-70.0f, -70.0f);   // silence: leave it alone
    CHECK (rig.param ("trim") == Approx (-1.0f));
    rig.studio.undo();
    CHECK (rig.view->knob (ma::trimIndex).getValue() == Approx (0.0));
    CHECK (rig.view->knob (ma::presenceIndex).getValue() == Approx (45.0));
}

TEST_CASE ("Mr Air view: typed values are clamped and nonsense is refused", "[ui][v51][mrair]")
{
    Rig rig;
    CHECK (rig.view->commitText (ma::airIndex, "35 %"));
    CHECK (rig.param ("air") == Approx (35.0f));
    CHECK (rig.view->commitText (ma::trimIndex, juce::String::fromUTF8 ("\xE2\x88\x92" "2,5 dB")));
    CHECK (rig.param ("trim") == Approx (-2.5f));
    CHECK (rig.view->commitText (ma::trimIndex, "-99"));
    CHECK (rig.param ("trim") == Approx (-12.0f));
    CHECK_FALSE (rig.view->commitText (ma::airIndex, "loud"));
    CHECK (rig.param ("air") == Approx (35.0f));
}

TEST_CASE ("Mr Air view: bypass gives no reading and turns the listening tools off", "[ui][v51][mrair]")
{
    Rig rig;
    rig.drag (ma::airIndex, { 50.0 });
    ma::Telemetry t;
    t.airHeld = 0.5f;
    t.hasSignal = t.clipped = true;
    rig.view->setPreviewTelemetry (t);
    CHECK (rig.view->heldText() == "Held back 2.0 dB");   // half of 12 dB * 0.5^1.6
    CHECK (rig.view->clipButton().getTitle() == "Clip");
    rig.view->clipButton().onClick();
    CHECK (rig.view->clipButton().getTitle() == "No clip");

    rig.view->hearButton().onClick();
    CHECK (rig.view->hearButton().getToggleState());
    rig.studio.project().findEffect (rig.id)->bypassed = true;
    rig.studio.changed();
    CHECK (rig.view->heldText() == "Bypassed, no reading");
    CHECK_FALSE (rig.view->hearButton().getToggleState());
    CHECK_FALSE (rig.view->hearButton().isEnabled());
    CHECK_FALSE (rig.view->matchButton().isEnabled());
}

TEST_CASE ("Mr Air view: controls are at least 24 px, inside the window and apart at every size, in every Look", "[ui][v51][mrair]")
{
    Rig rig;
    auto& v = *rig.view;
    for (const int percent : { 50, 60, 74, 75, 100, 125, 150, 200 })
    {
        v.setSize (MrAirView::baseWidth * percent / 100, MrAirView::baseHeight * percent / 100);
        std::vector<std::pair<juce::String, juce::Rectangle<int>>> boxes {
            { "Link", v.linkButton().getBounds() }, { "Match", v.matchButton().getBounds() }, { "Hear added", v.hearButton().getBounds() },
            { "Clip", v.clipButton().getBounds() }, { "Help", v.helpButton().getBounds() } };
        for (int i = 0; i < ma::paramCount; ++i)
        {
            boxes.push_back ({ "dial " + juce::String (i), v.knob (i).getBounds() });
            boxes.push_back ({ "value " + juce::String (i), v.readoutBounds (i) });
        }
        for (size_t a = 0; a < boxes.size(); ++a)
        {
            INFO (percent << "% " << boxes[a].first << " " << boxes[a].second.toString());
            CHECK (std::min (boxes[a].second.getWidth(), boxes[a].second.getHeight()) >= 24);
            CHECK (v.getLocalBounds().contains (boxes[a].second));
            for (size_t b = a + 1; b < boxes.size(); ++b)
            {
                INFO ("against " << boxes[b].first << " " << boxes[b].second.toString());
                CHECK_FALSE (boxes[a].second.intersects (boxes[b].second));
            }
        }
    }
    v.setSize (MrAirView::baseWidth, MrAirView::baseHeight);
    for (const auto& look : ui::factoryLooks())
    {
        ui::applyLook (look.id);
        rig.look.applyTokens();
        const auto image = v.createComponentSnapshot (v.getLocalBounds(), false);
        INFO (look.id);
        CHECK (image.isValid());
        CHECK (image.getPixelAt (300, 440) == ui::colour::raised);
    }
    ui::applyLook ("studio-night");
}

TEST_CASE ("Mr Air: settings survive a save, and editor tools never reach the song", "[songfile][mrair]")
{
    Rig rig;
    rig.drag (ma::presenceIndex, { 42.0 });
    rig.view->linkButton().setToggleState (true, juce::dontSendNotification);
    rig.view->hearButton().onClick();
    auto* fx = rig.studio.project().findEffect (rig.id);
    fx->params["trim"] = -0.6f;
    fx->windowScale = 1.25f;

    model::Project loaded;
    const auto json = projectToJson (rig.studio.project());
    REQUIRE (projectFromJson (json, loaded).ok());
    const auto& back = loaded.mixer[1].effects.back();
    CHECK (back.type == "mrAir");
    CHECK (back.windowScale == Approx (1.25f));
    CHECK (back.params.at ("presence") == Approx (42.0f));
    CHECK (back.params.at ("trim") == Approx (-0.6f));
    for (const auto& [name, value] : back.params)
        CHECK (dsp::paramIndex (dsp::EffectType::mrAir, name) >= 0);
}

TEST_CASE ("Mr Air: the guide opens and shows no internal ids", "[guides][mrair]")
{
    const auto* g = guides::find ("mr-air");
    REQUIRE (g != nullptr);
    CHECK (g->steps.size() == 7);
    for (const auto& s : g->steps)
        CHECK (s.body.find ("mrAir") == std::string::npos);
}

TEST_CASE ("Mr Air, playing: Match evens out the loudness, Hear added removes the original, and bypass turns it off", "[ui][live][mrair]")
{
    // A strong 200 Hz body with a quiet top end, so the lift is not held back away.
    test::LiveSoundRig rig ([] (double t, int)
    {
        const auto s = [t] (double hz, double amp) { return amp * std::sin (2.0 * std::numbers::pi * hz * t); };
        return static_cast<float> (s (200.0, 0.15) + s (3200.0, 0.03) + s (11000.0, 0.02));
    });
    const auto id = rig.add ("mrAir", { { "presence", 80.0f }, { "air", 80.0f } });
    MrAirView v (rig.studio, id);
    v.setSize (MrAirView::baseWidth, MrAirView::baseHeight);
    test::Window window (v);
    REQUIRE (window.show());
    const auto trim = [&] { return static_cast<float> (v.knob (ma::trimIndex).getValue()); };
    const auto level = [&] { return ma::readTelemetry (*rig.studio.player().builtInEffect (id)).rmsDb; };

    v.matchButton().onClick();
    CHECK (v.isMatching());
    v.matchButton().onClick();   // pressing again cancels
    CHECK_FALSE (v.isMatching());

    rig.play();
    rig.run (0.7);
    CHECK (level() > -30.0f);
    v.matchButton().onClick();
    REQUIRE (rig.runUntil ([&] { return ! v.isMatching(); }, 12.0));
    const auto first = trim();
    INFO ("Trim " << first);
    CHECK (first < -0.3f);
    CHECK (first > -6.0f);
    rig.run (0.3);
    v.matchButton().onClick();   // already level now, so a second Match hardly moves it
    REQUIRE (rig.runUntil ([&] { return ! v.isMatching(); }, 12.0));
    CHECK (std::abs (trim() - first) < 0.25f);

    const auto before = level();
    v.hearButton().onClick();
    rig.run (1.0);
    CHECK (v.hearButton().getToggleState());
    CHECK (level() < before - 3.0f);
    v.hearButton().onClick();
    rig.run (1.0);
    CHECK (level() == Approx (before).margin (0.3));

    v.hearButton().onClick();
    rig.run (0.2);
    CHECK (level() < before - 3.0f);
    rig.studio.project().findEffect (id)->bypassed = true;
    rig.studio.changed();
    rig.run (0.2);
    CHECK_FALSE (v.hearButton().getToggleState());
    const auto activeSwitch = [&]
    {
        std::function<juce::Button* (juce::Component&)> find = [&] (juce::Component& c) -> juce::Button*
        {
            if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->getTitle() == "Plug-in processing Active / Bypass")
                return b;
            for (auto* child : c.getChildren())
                if (auto* b = find (*child))
                    return b;
            return nullptr;
        };
        return find (window);
    }();
    REQUIRE (activeSwitch != nullptr);
    CHECK_FALSE (activeSwitch->getToggleState());   // bypassed from outside, such as the mixer: the open window follows
    const auto* engineEffect = rig.studio.player().builtInEffect (id);
    CAPTURE (engineEffect != nullptr);
    CHECK ((engineEffect == nullptr || ! ma::hearAdded (*engineEffect)));
    rig.studio.project().findEffect (id)->bypassed = false;
    rig.studio.changed();
    rig.run (1.0);
    CHECK (level() == Approx (before).margin (0.3));   // back on: the whole sound, not only the added part
    rig.stop();
}
