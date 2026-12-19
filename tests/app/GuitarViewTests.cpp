// Guitar dock regression suite (ADR-0201, QA G01-G03).
// G01/G02: a mouse wheel anywhere over the Guitar dock must never start, stop or seek the song
// transport and must never audition a note. A wheel-button (middle) press must not audition
// either; that was the proven path from "using the wheel" to a sounding note.
// G03: Small / Medium / Large neck geometry, shared by drawing and hit-testing.
#include <Studio.h>
#include <ui/LookAndFeel.h>
#include <views/FretboardView.h>

#include <ms/model/Fretboard.h>
#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace ms;
using namespace ms::app;
namespace fb = ms::model::fretboard;

namespace
{
    struct ScopedJuceGui
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ms::ui::StudioLookAndFeel laf;
        ScopedJuceGui()  { juce::LookAndFeel::setDefaultLookAndFeel (&laf); }
        ~ScopedJuceGui() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    };

    /** Puts the view in a real desktop window on Windows so wheel events travel through
        ComponentPeer::handleMouseWheel exactly like WM_MOUSEWHEEL; elsewhere dispatches to the
        component under the point. */
    struct Host : juce::Component
    {
        FretboardView& view;
        juce::TextEditor focusElsewhere;
        bool nativePeer = false;
        juce::int64 t = juce::Time::currentTimeMillis() + 1000;

        Host (FretboardView& v, int w, int h) : view (v)
        {
            addAndMakeVisible (focusElsewhere);
            addAndMakeVisible (view);
            setSize (w, h + 24);
            focusElsewhere.setBounds (0, 0, w, 24);
            view.setBounds (0, 24, w, h);
            setVisible (true);
           #if JUCE_WINDOWS
            setAlwaysOnTop (true);
            addToDesktop (juce::ComponentPeer::windowIsTemporary);
            nativePeer = getPeer() != nullptr;
           #endif
            focusElsewhere.grabKeyboardFocus();
        }

        ~Host() override
        {
            if (isOnDesktop())
                removeFromDesktop();
        }

        void wheelAt (juce::Point<int> viewPt, float dy, juce::ModifierKeys mods, bool smooth, bool inertial)
        {
            juce::MouseWheelDetails w {};
            w.deltaY = dy;
            w.isSmooth = smooth;
            w.isInertial = inertial;
            t += 40;
            juce::ModifierKeys::currentModifiers = mods;
            if (nativePeer)
                if (auto* peer = getPeer())
                {
                    peer->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse,
                                            juce::Point<float> ((float) viewPt.x, (float) (viewPt.y + 24)), t, w);
                    juce::ModifierKeys::currentModifiers = {};
                    return;
                }
            if (auto* hit = view.getComponentAt (viewPt))
            {
                const auto local = hit->getLocalPoint (&view, viewPt).toFloat();
                const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(), local, mods,
                                           0.0f, 0.0f, 0.0f, 0.0f, 0.0f, hit, hit, juce::Time (t), local, juce::Time (t), 0, false);
                hit->mouseWheelMove (ev, w);
            }
            juce::ModifierKeys::currentModifiers = {};
        }
    };

    juce::MouseEvent pressOn (juce::Component& c, juce::Point<float> p, juce::ModifierKeys mods)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, mods,
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p, now, 1, false);
    }

    void addGuitar (Studio& studio)
    {
        const auto id = studio.project().addInstrument ("Acoustic Steel", model::InstrumentKind::plucked);
        studio.changed();
        studio.selectInstrument (id);
    }
}

TEST_CASE ("G01/G02 Wheel over every part of the Guitar dock never touches transport or audition", "[guitar][wheel][G01][G02]")
{
    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    Host host (view, 1280, 420);

    const auto playheadBefore = studio.playhead();
    const auto previewsBefore = view.previewEventCount();
    const auto sizeBefore = view.neckSize();
    REQUIRE_FALSE (studio.isPlaying());

    int events = 0;
    for (const bool playing : { false, true })
    {
        if (playing)
        {
            studio.togglePlay();   // the "playing" pass: the wheel must not stop or seek either
        }
        const auto wasPlaying = studio.isPlaying();
        const auto beatBefore = studio.playhead();
        for (int y = 2; y < 420; y += 13)
            for (int x = 2; x < 1280; x += 37)
                for (const auto mods : { juce::ModifierKeys(), juce::ModifierKeys (juce::ModifierKeys::shiftModifier),
                                         juce::ModifierKeys (juce::ModifierKeys::ctrlModifier) })
                {
                    host.wheelAt ({ x, y }, (x + y) % 2 == 0 ? 0.35f : -0.35f, mods, (x % 3) == 0, (y % 5) == 0);
                    ++events;
                }
        CHECK (studio.isPlaying() == wasPlaying);
        if (! playing)
            CHECK (studio.playhead() == beatBefore);
    }
    if (studio.isPlaying())
        studio.togglePlay();

    INFO ("wheel events dispatched: " << events);
    CHECK (events > 3000);
    CHECK (view.previewEventCount() == previewsBefore);   // no audition note-on or note-off
    CHECK (view.neckSize() == sizeBefore);                // combos ignore an unfocused wheel
    (void) playheadBefore;
}

TEST_CASE ("G02 Only a primary press auditions a fret; wheel-button and right presses do not", "[guitar][wheel][G02]")
{
    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    view.setSize (1280, 420);
    auto* neck = view.neckComponent();
    REQUIRE (neck != nullptr);
    REQUIRE (neck->getHeight() > 60);

    const juce::Point<float> fret5 { neck->getWidth() * 0.35f, neck->getHeight() * 0.35f };

    // Wheel button (middle) press and drag: silent.
    const auto before = view.previewEventCount();
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::middleButtonModifier)));
    neck->mouseDrag (pressOn (*neck, fret5.translated (0, 20), juce::ModifierKeys (juce::ModifierKeys::middleButtonModifier)));
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (view.previewEventCount() == before);
    CHECK_FALSE (studio.isPlaying());

    // Right press toggles a grip and stays silent.
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (view.previewEventCount() == before);

    // Deliberate left click still auditions, and release stops the note (no stuck note).
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
    CHECK (view.previewEventCount() == before + 1);
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (view.previewEventCount() == before + 2);
    CHECK_FALSE (studio.isPlaying());

    // Write mode must not write a note from a middle press.
    const auto patternId = studio.selectedPattern();
    const auto countNotes = [&]
    {
        const auto* p = studio.project().findPattern (patternId);
        size_t n = 0;
        if (p != nullptr)
            for (const auto& [id, list] : p->notes)
                n += list.size();
        return n;
    };
    const auto notesBefore = countNotes();
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::middleButtonModifier)));
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (countNotes() == notesBefore);
}

TEST_CASE ("G03 Neck sizes: compact default, monotonic, shared geometry, persisted ids", "[guitar][G03]")
{
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::medium, 6) == 90.0f);
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::small, 6) < fb::neckHeight (fb::NeckSize::medium, 6));
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::medium, 6) < fb::neckHeight (fb::NeckSize::large, 6));
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::small, 4) >= 48.0f);   // ukulele / 4-string bass stays legible
    CHECK (fb::neckSizeFromId (fb::neckSizeId (fb::NeckSize::small)) == fb::NeckSize::small);
    CHECK (fb::neckSizeFromId (fb::neckSizeId (fb::NeckSize::large)) == fb::NeckSize::large);
    CHECK (fb::neckSizeFromId ("garbage") == fb::NeckSize::medium);

    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    view.setSize (1280, 480);
    CHECK (view.neckSize() == fb::NeckSize::medium);

    int lastHeight = 0;
    for (const auto size : { fb::NeckSize::small, fb::NeckSize::medium, fb::NeckSize::large })
    {
        view.setNeckSize (size);
        auto* neck = view.neckComponent();
        REQUIRE (neck != nullptr);
        CHECK (neck->getHeight() == view.neckCanvasHeight());
        CHECK (neck->getHeight() > lastHeight);
        CHECK (neck->getBottom() < view.getHeight() - 100);   // room left below for tab and notation
        lastHeight = neck->getHeight();

        // First and last string rows are both hit (left click auditions on each).
        const auto spacing = fb::neckStringSpacing (size);
        for (const float rowCentre : { 0.5f, 5.5f })
        {
            const auto before = view.previewEventCount();
            const juce::Point<float> p { neck->getWidth() * 0.5f, 4.0f + spacing * rowCentre };
            neck->mouseDown (pressOn (*neck, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
            neck->mouseUp (pressOn (*neck, p, {}));
            CHECK (view.previewEventCount() == before + 2);
        }
        // A press in the reserved space below the neck plays nothing.
        const auto before = view.previewEventCount();
        const juce::Point<float> below { neck->getWidth() * 0.5f, (float) neck->getHeight() - 1.0f };
        neck->mouseDown (pressOn (*neck, below, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
        neck->mouseUp (pressOn (*neck, below, {}));
        CHECK (view.previewEventCount() == before);
    }

    // Changing tuning re-measures the neck (4-string bass is shorter than 6-string guitar).
    view.setNeckSize (fb::NeckSize::medium);
    const auto guitarH = view.neckComponent()->getHeight();
    view.setTuningById ("bass-4");
    CHECK (view.neckComponent()->getHeight() <= guitarH);
    CHECK (studio.project().info.empty());   // a view preference never edits the song
}

// Increment 2 (S02): the Song info dialog's Save commits Song info and starting BPM as one undo step.
TEST_CASE ("S02 Song info and starting BPM save as one undo step and keep later tempo changes", "[songinfo][S02]")
{
    ScopedJuceGui gui;
    Studio studio;
    auto& song = studio.project();
    song.bpm = 100.0;
    song.tempoPoints = { { 32.0, 140.0 } };
    const auto beforeInfo = song.info;

    auto info = song.info;
    info[model::SongField::title] = "Quiet Harbor";
    info[model::SongField::stageName] = "Stage Test";
    REQUIRE (studio.setSongInfoAndTempo (info, 92.5));
    CHECK (song.bpm == 92.5);
    CHECK (song.info[model::SongField::title] == "Quiet Harbor");
    REQUIRE (song.tempoPoints.size() == 1);
    CHECK (song.tempoPoints.front().bpm == 140.0);   // later changes stay

    CHECK_FALSE (studio.setSongInfoAndTempo (info, 92.5));   // nothing changed: no extra undo step

    REQUIRE (studio.undo());
    CHECK (studio.project().bpm == 100.0);
    CHECK (studio.project().info == beforeInfo);
}
