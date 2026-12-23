#include "LiveSoundRig.h"

#include <views/MasterView.h>

#include <numbers>

using namespace ms;
using namespace ms::app;
using ms::app::test::LiveSoundRig;
using ms::app::test::Window;

// ADR-0211. A song plays through the engine and the Master tab's card shows its loudness, with
// nothing injected.

namespace
{
    float tone (double t, int) { return 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * t)); }
}

TEST_CASE ("Live loudness: the Master tab follows the song in real time", "[ui][live][master]")
{
    LiveSoundRig rig (tone);
    MasterView master (rig.studio);
    master.setSize (1390, 510);
    Window window (master);
    REQUIRE (window.show());

    auto& card = master.liveLoudness();
    using F = LiveLoudnessCard;
    CHECK (card.shown (F::integrated).value == "--");
    CHECK (card.shown (F::integrated).note == "target -14.0");
    CHECK (card.shown (F::range).value == "--");

    // No refresh() here: the card's own timer has to pick the readings up.
    rig.play();
    REQUIRE (rig.runUntil ([&] { return card.shown (F::range).value != "--"; }, 12.0));
    const auto reading = rig.studio.player().loudnessReading();
    CHECK (std::abs (card.shown (F::integrated).value.getFloatValue() - reading.integrated) < 0.25f);
    CHECK (std::abs (card.shown (F::shortTerm).value.getFloatValue() - reading.shortTerm) < 0.25f);
    CHECK (std::abs (card.shown (F::momentary).value.getFloatValue() - reading.momentary) < 0.25f);
    CHECK (card.shown (F::integrated).note.endsWith ("LU vs target"));
    CHECK (card.shown (F::shortTerm).note.startsWith ("max -"));
    CHECK (card.shown (F::momentary).note.startsWith ("max -"));
    CHECK (card.spokenText().contains ("Short-term -"));

    // The target picked at the top of the tab moves the distance.
    const auto shown = card.shown (F::integrated).value.getFloatValue();
    card.setTarget (shown - 2.0f);
    CHECK (std::abs (card.shown (F::integrated).note.getFloatValue() - 2.0f) < 0.25f);
    CHECK (card.shown (F::integrated).note.startsWith ("+"));

    // Stopping keeps the song's result on show; the moving values empty.
    rig.stop();
    REQUIRE (rig.runUntil ([&] { return card.shown (F::shortTerm).value == "--"; }, 12.0));
    CHECK (card.shown (F::momentary).value == "--");
    CHECK (card.shown (F::integrated).value != "--");
}

TEST_CASE ("Live loudness: the card sits above the checks at every dock size", "[ui][live][master]")
{
    LiveSoundRig rig (tone);
    MasterView master (rig.studio);
    for (const auto& [w, h] : { std::pair { 1390, 510 }, { 1313, 439 }, { 1000, 380 }, { 1900, 900 } })
    {
        INFO (w << " x " << h);
        master.setSize (w, h);
        const auto card = master.liveLoudness().getBounds();
        CHECK (card.getHeight() >= LiveLoudnessCard::compactHeight);
        CHECK (card.getRight() <= w);
        const auto& translate = master.openTranslateButtonComponent();
        CHECK (translate.isVisible());
        CHECK (card.getBottom() < translate.getY());
        CHECK (translate.getBottom() <= h);
    }
    master.openMrTranslate();
    CHECK_FALSE (master.liveLoudness().isVisible());
    master.closeMrTranslate();
    CHECK (master.liveLoudness().isVisible());
}

// ADR-0212. The same gain, by hand or found automatically.

TEST_CASE ("Master gain: turning it by hand is heard live and is one undo step", "[ui][live][master][gain]")
{
    LiveSoundRig rig (tone);
    MasterView master (rig.studio);
    master.setSize (1390, 510);
    Window window (master);
    REQUIRE (window.show());

    const auto mixerBefore = rig.studio.project().mixer;
    rig.play();
    auto momentary = [&] { return rig.studio.player().loudnessReading().momentary; };
    REQUIRE (rig.runUntil ([&] { return momentary() > -60.0f; }, 12.0));
    rig.run (0.6);
    const auto before = momentary();

    auto& gain = master.gainControl();
    REQUIRE (gain.onGestureStart != nullptr);
    gain.onGestureStart();
    for (const double db : { 1.0, 2.0, 4.0 })
        gain.setValue (db, true);
    rig.run (1.0);
    CHECK (std::abs (momentary() - before - 4.0f) < 0.4f);

    rig.studio.undo();
    CHECK (std::abs (gain.getValue()) < 0.01);
    CHECK (rig.studio.project().mixer.front() == mixerBefore.front());
    rig.stop();
}

TEST_CASE ("Auto match: sets the gain to the target in one undo step", "[ui][live][master][gain]")
{
    LiveSoundRig rig (tone);
    MasterView master (rig.studio);
    master.setSize (1390, 510);
    Window window (master);
    REQUIRE (window.show());
    rig.studio.player().capturePluginStates (rig.studio.project());   // any render stores these first; not part of the match
    const auto before = rig.studio.project().mixer;

    master.matchButtonComponent().onClick();
    CHECK_FALSE (master.gainControl().isEnabled());
    master.waitForMeasure();
    INFO (master.statusText().toStdString());
    CHECK (master.statusText().startsWith ("Matched"));
    CHECK (master.gainControl().isEnabled());
    CHECK (master.matchButtonComponent().isEnabled());
    CHECK (std::abs (master.masterMeasure().integratedLufs + 14.0f) < 0.15f);
    CHECK (std::abs (master.gainControl().getValue() - ms::model::mastering::masterGainDb (rig.studio.project())) < 0.06);

    rig.studio.undo();
    CHECK (rig.studio.project().mixer == before);
    CHECK (std::abs (master.gainControl().getValue()) < 0.01);
}

TEST_CASE ("Master gain: the toolbar fits every dock width", "[ui][master][gain]")
{
    LiveSoundRig rig (tone);
    MasterView master (rig.studio);
    for (const int w : { 856, 1000, 1390, 1900 })
    {
        INFO (w);
        master.setSize (w, 439);
        const auto a = master.gainControl().getBounds(), b = master.matchButtonComponent().getBounds();
        CHECK (a.getWidth() >= 60);
        CHECK (b.getWidth() >= 80);
        for (const auto* child : master.getChildren())
            if (child->isVisible() && child != &master.gainControl() && child != &master.matchButtonComponent())
            {
                CHECK_FALSE (child->getBounds().intersects (a));
                CHECK_FALSE (child->getBounds().intersects (b));
            }
    }
    master.openMrTranslate();
    CHECK_FALSE (master.gainControl().isVisible());
    master.closeMrTranslate();
    CHECK (master.gainControl().isVisible());
}
