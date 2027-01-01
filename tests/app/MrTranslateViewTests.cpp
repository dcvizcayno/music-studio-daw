#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "Studio.h"
#include "views/ControlRoomDialog.h"
#include "views/MasterView.h"
#include "views/MrTranslatePanel.h"

#include <ms/model/Guides.h>

#include <juce_gui_basics/juce_gui_basics.h>

namespace
{
    struct ScopedJuceGui
    {
        ScopedJuceGui() { juce::MessageManager::getInstance(); }
    };

    juce::MouseEvent makeMouseEvent (juce::Component* target, juce::Point<float> pos,
                                     juce::ModifierKeys mods = {})
    {
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                 pos, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 target, target, juce::Time::getCurrentTime(),
                                 pos, juce::Time::getCurrentTime(), 1, false);
    }

    juce::MouseWheelDetails makeWheel (float deltaY)
    {
        juce::MouseWheelDetails w {};
        w.deltaX = 0.0f;
        w.deltaY = deltaY;
        w.isReversed = false;
        w.isSmooth = false;
        w.isInertial = false;
        return w;
    }
}

TEST_CASE ("Mr Translate opens from MasterView and ControlRoom shortcut without dirtying song or auto-ticking Verify", "[ui][translate][ux01]")
{
    ScopedJuceGui gui;
    ms::app::Studio studio;
    studio.keepTranslatePrefsInMemory();
    studio.newSong (false);
    REQUIRE_FALSE (studio.isDirty());
    REQUIRE_FALSE (studio.canUndo());

    ms::app::MasterView master (studio);
    master.setBounds (0, 0, 1313, 439);
    master.resized();

    int openCalls = 0;
    studio.onOpenMrTranslate = [&]
    {
        ++openCalls;
        master.openMrTranslate();
    };

    // 1. Entry from Master > Verify > Checks > Open Mr Translate
    CHECK (master.openTranslateButtonComponent().isVisible());
    CHECK (master.openTranslateButtonComponent().getTitle() == "Open Mr Translate");
    REQUIRE (master.openTranslateButtonComponent().onClick != nullptr);
    master.openTranslateButtonComponent().onClick();
    CHECK (openCalls == 1);
    CHECK (master.isMrTranslateOpen());
    // Opens On, with Mix as the source (ADR-0229).
    CHECK (master.translatePanelComponent().isActiveAudition());
    CHECK (master.translatePanelComponent().currentSource() == ms::dsp::TranslateSource::mix);

    // 2. Entry from Control Room shortcut focuses the same editor (single instance)
    bool dialogClosed = false;
    ms::app::ControlRoomDialog crDialog (studio, [&] { dialogClosed = true; });
    crDialog.setBounds (0, 0, 700, 560);
    crDialog.resized();
    studio.onOpenMrTranslate();
    CHECK (openCalls == 2);
    CHECK (master.isMrTranslateOpen());

    // 3. Interact heavily with Translate: toggle Active, change tiles, tweak dials, A/B copy
    auto& panel = master.translatePanelComponent();
    panel.setActiveAudition (true);
    panel.selectDeviceTile (2); // Laptop
    panel.copyActiveBankToOther();
    panel.setActiveBank (1);
    panel.selectFactoryPreset ("small_phone");

    // Song MUST remain completely clean, song undo empty, and Verify guide check still UN-ticked!
    CHECK_FALSE (studio.isDirty());
    CHECK_FALSE (studio.canUndo());
    CHECK_FALSE (ms::model::guides::isTicked (studio.project(), "mastering", "verify"));

    // 4. Escape exits cleanly, disengages audition, returns to Mix + bypass
    const bool handledEsc = panel.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (handledEsc);
    CHECK_FALSE (master.isMrTranslateOpen());
    CHECK_FALSE (studio.translateState().active);
    CHECK (studio.translateState().source == ms::dsp::TranslateSource::mix);
}

TEST_CASE ("Mr Translate first unfocused hover-wheel edits every dial immediately without focus theft", "[ui][translate][ux03]")
{
    ScopedJuceGui gui;
    ms::app::Studio studio;
    studio.keepTranslatePrefsInMemory();
    studio.newSong (false);

    juce::Component host;
    host.setBounds (0, 0, 1280, 680);

    juce::TextButton unrelatedFocusHolder ("Unrelated");
    unrelatedFocusHolder.setWantsKeyboardFocus (true);
    unrelatedFocusHolder.setBounds (0, 0, 80, 24);
    host.addAndMakeVisible (unrelatedFocusHolder);

    ms::app::MrTranslatePanel panel (studio);
    panel.setBounds (0, 30, 1280, 650);
    host.addAndMakeVisible (panel);
    panel.enterWorkspace (false);
    panel.selectFactoryPreset ("laptop"); // Mid-range values so +deltaY moves every dial unambiguously!

    // Park focus away from every dial (testing zero-click unfocused hover wheel).
    const std::array<ms::app::MrTranslatePanel::DialId, 7> allDials {{
        ms::app::MrTranslatePanel::DialId::lowCut,
        ms::app::MrTranslatePanel::DialId::highCut,
        ms::app::MrTranslatePanel::DialId::width,
        ms::app::MrTranslatePanel::DialId::level,
        ms::app::MrTranslatePanel::DialId::bass,
        ms::app::MrTranslatePanel::DialId::presence,
        ms::app::MrTranslatePanel::DialId::air
    }};

    for (auto id : allDials)
    {
        auto& d = panel.dial (id);
        REQUIRE (d.isVisible());
        CHECK_FALSE (d.hasKeyboardFocus (true));

        const double before = d.getValue();
        const auto centre = d.getLocalBounds().getCentre().toFloat();
        d.mouseWheelMove (makeMouseEvent (&d, centre), makeWheel (0.25f));
        const double after = d.getValue();

        CHECK (after > before);
        CHECK_FALSE (d.hasKeyboardFocus (true)); // Hover wheel must NOT steal keyboard focus!
    }

    // Double-click resets dial to default
    auto& levelDial = panel.dial (ms::app::MrTranslatePanel::DialId::level);
    levelDial.mouseDoubleClick (makeMouseEvent (&levelDial, levelDial.getLocalBounds().getCentre().toFloat()));
    CHECK (levelDial.getValue() == Catch::Approx (0.0));

    // Local Mono is cleared automatically when editing Width via wheel!
    panel.selectFactoryPreset ("phone");
    CHECK (panel.currentProfile().mono == true);
    auto& widthDial = panel.dial (ms::app::MrTranslatePanel::DialId::width);
    widthDial.mouseWheelMove (makeMouseEvent (&widthDial, widthDial.getLocalBounds().getCentre().toFloat()), makeWheel (-0.25f));
    CHECK (panel.currentProfile().mono == false);

    // Local Undo/Redo works without touching Studio song undo
    CHECK (panel.canLocalUndo());
    CHECK (panel.localUndo());
    CHECK (panel.canLocalRedo());
    CHECK (panel.localRedo());
    CHECK_FALSE (studio.canUndo());
    CHECK_FALSE (studio.isDirty());
}

TEST_CASE ("Mr Translate tile click preserves Match/Level while factory preset load resets both, and responsive sizes stay valid", "[ui][translate][ux02][ux04]")
{
    ScopedJuceGui gui;
    ms::app::Studio studio;
    studio.keepTranslatePrefsInMemory();
    studio.newSong (false);

    ms::app::MrTranslatePanel panel (studio);
    panel.enterWorkspace (false);

    // Set custom Level & Match OFF
    panel.selectFactoryPreset ("phone");
    auto& lvl = panel.dial (ms::app::MrTranslatePanel::DialId::level);
    lvl.setValue (-6.5, true);
    REQUIRE (panel.matchButtonComponent().onClick != nullptr);
    panel.matchButtonComponent().onClick();
    REQUIRE (panel.currentProfile().levelDb == Catch::Approx (-6.5f));
    REQUIRE (panel.currentProfile().matchLevels == false);

    // Clicking a device tile (Car) MUST preserve Level (-6.5 dB) and Match (false)!
    panel.selectDeviceTile (5); // Car
    CHECK (panel.currentProfile().lowCutHz == Catch::Approx (38.0f));
    CHECK (panel.currentProfile().levelDb == Catch::Approx (-6.5f));
    CHECK (panel.currentProfile().matchLevels == false);

    // Loading a complete factory preset (Earbuds) MUST restore Match = On and Level = 0.0 dB!
    panel.selectFactoryPreset ("earbuds");
    CHECK (panel.currentProfile().lowCutHz == Catch::Approx (35.0f));
    CHECK (panel.currentProfile().levelDb == Catch::Approx (0.0f));
    CHECK (panel.currentProfile().matchLevels == true);

    // Responsive sizing across standard, compact 1313x439 dock, narrow 720x420, and large 1440x860
    for (auto sz : std::initializer_list<std::pair<int, int>> { { 1313, 439 }, { 960, 540 }, { 720, 420 }, { 1440, 860 } })
    {
        panel.setBounds (0, 0, sz.first, sz.second);
        panel.resized();
        CHECK (panel.backButtonComponent().getWidth() > 60);
        CHECK (panel.activeButtonComponent().getWidth() > 50);
        CHECK (panel.sourceSegmentedComponent().getWidth() > 80);
        CHECK (panel.getLocalBounds().contains (panel.backButtonComponent().getBounds()));
        CHECK (panel.getLocalBounds().contains (panel.activeButtonComponent().getBounds()));
        for (std::size_t i = 0; i < ms::dsp::translateTileCount; ++i)
        {
            CHECK (panel.deviceTile (i).getWidth() >= 80);
            CHECK (panel.deviceTile (i).getHeight() >= 36);
        }
    }
}

TEST_CASE ("Mr Translate opens On, turns On when a device is chosen, and never shows On while the engine is off", "[ui][translate][ux08]")
{
    ScopedJuceGui gui;
    ms::app::Studio studio;
    studio.keepTranslatePrefsInMemory();
    studio.newSong (false);

    ms::app::MrTranslatePanel panel (studio);
    panel.setBounds (0, 0, 1680, 660);
    auto& power = panel.activeButtonComponent();

    const auto checkState = [&] (bool on)
    {
        CHECK (panel.isActiveAudition() == on);
        CHECK (studio.translateState().active == on);
        CHECK (power.getToggleState() == on);
        CHECK (power.getButtonText() == (on ? "On" : "Off"));
    };

    panel.enterWorkspace (false);
    checkState (true);
    power.onClick();
    checkState (false);

    // A click on a device tile is heard straight away, with that device's sound.
    REQUIRE (panel.deviceTile (1).onClick != nullptr);
    panel.deviceTile (1).onClick();   // Phone
    checkState (true);
    CHECK (studio.translateState().profile.lowCutHz == Catch::Approx (280.0f));
    CHECK (studio.translateState().profile.mono);

    // The button still switches it off and on.
    REQUIRE (power.onClick != nullptr);
    power.onClick();
    checkState (false);
    power.onClick();
    checkState (true);

    // The preset menu acts like the tiles.
    power.onClick();
    panel.selectFactoryPreset ("small_phone");
    checkState (true);
    panel.saveCurrentAsUserPreset ("Mine");
    const auto mine = studio.translatePreferences().userPresets.back().id;
    power.onClick();
    panel.selectUserPreset (mine);
    checkState (true);

    // Recording, a song change or an audio restart disengages the engine: the button must follow.
    studio.disengageTranslate();
    panel.syncLiveStateFromEngine();
    checkState (false);
    CHECK (studio.translateState().open);

    // Leaving always releases the speakers; coming back is always On, even if it was switched off.
    CHECK_FALSE (panel.isActiveAudition());
    panel.exitWorkspace (false);
    CHECK_FALSE (studio.translateState().active);
    panel.enterWorkspace (false);
    checkState (true);
    panel.exitWorkspace (false);
    CHECK_FALSE (studio.translateState().active);
}
