#include "LiveSoundRig.h"

#include <views/ArrangementView.h>
#include <views/AutomationUi.h>

#include <catch2/catch_approx.hpp>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

using namespace ms;
using Catch::Approx;

namespace
{
    /** An eight-bar song with a volume lane, driven through the mouse events the user makes (ADR-0222). */
    struct Rig
    {
        app::test::LiveSoundRig sound { [] (double t, int) { return 0.3f * static_cast<float> (std::sin (t * 1400.0)); } };
        app::Studio& studio = sound.studio;
        std::unique_ptr<app::ArrangementView> view;
        model::Id laneId = model::invalidId;

        Rig()
        {
            auto& song = studio.project();
            const auto track = song.tracks.front().id;
            const auto file = song.tracks.front().clips.front().audioFile;
            song.findTrack (track)->clips.clear();
            song.addAudioClip (track, file, 0.0, 32.0);
            laneId = song.addAutomationLane (model::AutomationTarget::pan, song.tracks.front().mixerChannel);
            song.findLane (laneId)->points = { { 0.0, -1.0f }, { 16.0, 1.0f }, { 24.0, 0.0f } };
            studio.changed();
            view = std::make_unique<app::ArrangementView> (studio);
            view->setSize (1200, 480);
            view->setVisible (true);
        }
        model::AutomationLane& lane() { return *studio.project().findLane (laneId); }
        model::LaneSpan span() { return model::laneSpan (studio.project(), lane()); }
        static int xOf (double beat) { return 196 + juce::roundToInt (beat * 22.0); }

        /** The lane row, found from its header: the first one whose name mentions the control. */
        int top()
        {
            for (int y = 60; y < 470; ++y)
                if (auto* c = view->getComponentAt (400, y))
                    if (c->getHeight() > 100 && c->getMouseCursor() != juce::MouseCursor::ParentCursor)
                    {
                        // Rows start below the ruler: one track of 64, then the lane.
                        return view->getLocalPoint (c, juce::Point<int> (0, 64)).y;
                    }
            return -1;
        }
        juce::MouseEvent event (juce::Component& c, juce::Point<float> at, juce::Point<float> down, bool dragged)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier,
                                     0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), down, juce::Time::getCurrentTime(), 1, dragged);
        }
        void drag (juce::Point<int> from, juce::Point<int> to)
        {
            auto* target = view->getComponentAt (from);
            REQUIRE (target != nullptr);
            const auto a = target->getLocalPoint (view.get(), from).toFloat(), b = target->getLocalPoint (view.get(), to).toFloat();
            target->mouseDown (event (*target, a, a, false));
            if (from != to)
                target->mouseDrag (event (*target, b, a, true));
            target->mouseUp (event (*target, b, a, from != to));
        }
        void shoot (const juce::String& name)
        {
            const auto folder = juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {});
            if (folder.isEmpty())
                return;
            const auto target = juce::File (folder).getChildFile (name + ".png");
            target.deleteFile();
            juce::FileOutputStream out (target);
            juce::PNGImageFormat().writeImageToStream (view->createComponentSnapshot (view->getLocalBounds(), true, 1.0f), out);
        }
    };
}

TEST_CASE ("An automation lane ends with the song and can be resized, moved and undone", "[app][automation][lanelength]")
{
    Rig r;
    const auto y = r.top();
    REQUIRE (y > 0);
    r.shoot ("auto-follow");
    CHECK (r.span().to == Approx (32.0));

    // Clicking past the end does nothing.
    r.drag ({ r.xOf (38.0), y + 40 }, { r.xOf (38.0), y + 40 });
    CHECK (r.lane().points.size() == 3);

    r.drag ({ r.xOf (32.0) - 1, y + 40 }, { r.xOf (20.0), y + 40 });
    CHECK_FALSE (r.lane().followsSong());
    CHECK (r.span().to == Approx (20.0));
    CHECK (r.lane().points.size() == 3);
    CHECK (r.lane().valueAt (100.0) == Approx (0.5f));
    r.shoot ("auto-short");

    r.drag ({ r.xOf (20.0) - 1, y + 40 }, { r.xOf (40.0), y + 40 });
    CHECK (r.span().to == Approx (40.0));

    r.drag ({ r.xOf (8.0), y + 9 }, { r.xOf (16.0), y + 9 });   // by its title bar
    CHECK (r.span().from == Approx (8.0));
    CHECK (r.span().to == Approx (48.0));
    CHECK (r.lane().points.front().beat == Approx (8.0));

    r.drag ({ r.xOf (8.0) + 1, y + 40 }, { r.xOf (12.0), y + 40 });
    CHECK (r.span().from == Approx (12.0));
    CHECK (r.span().to == Approx (48.0));

    for (int i = 0; i < 4; ++i)
        r.studio.undo();
    CHECK (r.lane().followsSong());
    CHECK (r.lane().points.front().beat == 0.0);
}

TEST_CASE ("The ring half way along a segment bends it", "[app][automation][shapes]")
{
    Rig r;
    const auto y = r.top();
    REQUIRE (y > 0);
    // The first segment runs over the whole height of the row's curve area.
    const auto middle = y + (16 + 9 + (64 - 8)) / 2;
    r.drag ({ r.xOf (8.0), middle }, { r.xOf (8.0), middle - 10 });
    CHECK (r.lane().points.size() == 3);
    CHECK (r.lane().points.front().curve < -0.1f);   // up on a rising segment: it moves early

    using S = model::AutomationShape;
    int n = 0;
    r.lane().rows = 2;
    r.lane().points.clear();
    for (const auto s : { S::curve, S::sCurve, S::smooth, S::halfSine, S::hold, S::stairs, S::smoothStairs, S::pulse, S::wave })
    {
        r.lane().points.push_back ({ n * 3.5, n % 2 == 0 ? -0.9f : 0.9f, s == S::sCurve || s == S::curve ? 0.5f : 0.0f, s });
        ++n;
    }
    r.lane().points.push_back ({ 31.5, 0.9f });
    r.studio.changed();
    r.view->resized();
    r.shoot ("auto-shapes");
}

TEST_CASE ("Typed automation values are read in the control's units", "[app][automation][shapes]")
{
    Rig r;
    auto& song = r.studio.project();
    model::AutomationLane l;
    l.channel = 1;
    l.target = model::AutomationTarget::volume;
    CHECK (app::automation::parseValue (song, l, "-6 dB").value() == Approx (0.501f).margin (0.001));
    CHECK (app::automation::parseValue (song, l, "-inf dB").value() == 0.0f);
    CHECK (app::automation::parseValue (song, l, "40").value() <= 1.2501f);
    CHECK_FALSE (app::automation::parseValue (song, l, "loud").has_value());
    l.target = model::AutomationTarget::pan;
    CHECK (app::automation::parseValue (song, l, "30 L").value() == Approx (-0.3f));
    CHECK (app::automation::parseValue (song, l, "30 R").value() == Approx (0.3f));
    CHECK (app::automation::parseValue (song, l, "C").value() == 0.0f);
}

TEST_CASE ("A lane's row is dragged taller or shorter by its bottom edge (ADR-0224)", "[app][automation][laneheight]")
{
    Rig r;
    const auto y = r.top();
    REQUIRE (y > 0);
    r.shoot ("lane-height-before");
    CHECK (model::laneRowHeight (r.lane()) == 64);

    r.drag ({ 60, y + 62 }, { 60, y + 132 });   // by the header
    CHECK (model::laneRowHeight (r.lane()) == 134);
    r.shoot ("lane-height-taller");
    r.drag ({ r.xOf (10.0), y + 132 }, { r.xOf (10.0), y + 152 });   // by the timeline's edge
    CHECK (model::laneRowHeight (r.lane()) == 154);
    CHECK (r.lane().points.size() == 3);   // no point was added
    r.drag ({ 60, y + 152 }, { 60, y - 40 });
    CHECK (model::laneRowHeight (r.lane()) == model::laneHeightMin);
    r.shoot ("lane-height-low");

    for (int i = 0; i < 3; ++i)
        r.studio.undo();   // a drag is one step
    CHECK (model::laneRowHeight (r.lane()) == 64);
}

TEST_CASE ("Normalize from the clip menu does every selected clip in one undo step (ADR-0224)", "[app][normalize]")
{
    Rig r;   // its sound peaks at 0.3
    auto& song = r.studio.project();
    const auto track = song.tracks.front().id;
    const auto a = song.tracks.front().clips.front().id;
    const auto original = song.findClip (a)->audioFile;
    const auto b = song.addAudioClip (track, original, 40.0, 4.0);
    const auto other = song.addAudioClip (track, original, 48.0, 4.0);
    const auto level = [&] (model::Id id)
    {
        float peak = 0.0f;
        REQUIRE (app::clipPeak (*song.findClip (id), 120.0, peak).ok());
        return peak;
    };
    CHECK (level (b) == Approx (0.3f).margin (0.01));

    REQUIRE (r.studio.normalizeClips ({ a, b }, -1.0f).ok());
    CHECK (level (a) == Approx (0.891f).margin (0.01));
    CHECK (level (b) == Approx (0.891f).margin (0.01));
    CHECK (song.findClip (a)->processing.back() == "Normalize -1 dB");
    CHECK (song.findClip (other)->audioFile == original);

    r.studio.undo();
    CHECK (song.findClip (a)->audioFile == original);
    CHECK (song.findClip (b)->audioFile == original);
    CHECK_FALSE (r.studio.normalizeClips ({}, -1.0f).ok());
}

#if JUCE_WINDOWS   // a menu answers through the system's message queue, which this test has to run itself
namespace
{
    void pumpWindow (int milliseconds)
    {
        const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (milliseconds);
        while (juce::Time::getMillisecondCounter() < end)
        {
            MSG m;
            while (PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage (&m);
                DispatchMessageW (&m);
            }
            juce::Thread::sleep (5);
        }
    }
}

TEST_CASE ("The clip menu's Normalize lowers or raises the clip it was opened on (ADR-0224)", "[app][normalize]")
{
    Rig r;
    const auto id = r.studio.project().tracks.front().clips.front().id;
    const juce::Point<int> on (r.xOf (12.0), r.top() - 24);   // the audio track above the lane
    auto* target = r.view->getComponentAt (on);
    REQUIRE (target != nullptr);
    r.view->addToDesktop (0);
    const auto p = target->getLocalPoint (r.view.get(), on).toFloat();
    const auto now = juce::Time::getCurrentTime();
    target->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys::rightButtonModifier,
                                         0.0f, 0.0f, 0.0f, 0.0f, 0.0f, target, target, now, p, now, 1, false));

    // The open menus are windows of their own; an item says its name to screen readers.
    const std::function<juce::Component* (juce::Component&, const juce::String&)> find = [&] (juce::Component& c, const juce::String& text) -> juce::Component*
    {
        if (auto* h = c.getAccessibilityHandler(); h != nullptr && h->getRole() == juce::AccessibilityRole::menuItem && h->getTitle().startsWith (text))
            return &c;
        for (auto* child : c.getChildren())
            if (auto* found = find (*child, text))
                return found;
        return nullptr;
    };
    const auto item = [&] (const juce::String& text) -> juce::Component*
    {
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
            if (auto* c = desktop.getComponent (i); c != r.view.get())
                if (auto* found = find (*c, text))
                    return found;
        return nullptr;
    };
    auto* normalize = item ("Normalize");
    REQUIRE (normalize != nullptr);
    CHECK (normalize->getAccessibilityHandler()->getActions().invoke (juce::AccessibilityActionType::showMenu));
    auto* level = item ("-6 dB");
    REQUIRE (level != nullptr);
    if (const auto folder = juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {}); folder.isNotEmpty())
        for (auto [name, part] : { std::pair { "clip-menu", normalize }, std::pair { "clip-menu-normalize", level } })
        {
            const auto file = juce::File (folder).getChildFile (juce::String (name) + ".png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            auto* menu = part->getTopLevelComponent();
            juce::PNGImageFormat().writeImageToStream (menu->createComponentSnapshot (menu->getLocalBounds(), true, 1.0f), out);
        }
    CHECK (level->getAccessibilityHandler()->getActions().invoke (juce::AccessibilityActionType::press));
    pumpWindow (500);
    const auto* clip = r.studio.project().findClip (id);
    REQUIRE_FALSE (clip->processing.empty());
    CHECK (clip->processing.back() == "Normalize -6 dB");
    juce::PopupMenu::dismissAllActiveMenus();
}
#endif
