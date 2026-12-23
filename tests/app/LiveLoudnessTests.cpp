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
