// The piano roll's Note controls (ADR-0230), driven through the controls and mouse events the user makes.
#include "LiveSoundRig.h"

#include <ui/Tooltip.h>
#include <views/PianoRollView.h>

#include <catch2/catch_approx.hpp>

using namespace ms;
using Catch::Approx;

namespace
{
    struct Rig
    {
        app::test::LiveSoundRig sound { [] (double, int) { return 0.0f; } };
        app::Studio& studio = sound.studio;
        std::unique_ptr<app::PianoRollView> view;
        model::Id pattern = model::invalidId, instrument = model::invalidId;

        explicit Rig (int width = 1690, int height = 456)
        {
            auto& song = studio.project();
            REQUIRE_FALSE (song.instruments.empty());
            REQUIRE_FALSE (song.patterns.empty());
            pattern = song.patterns.front().id;
            instrument = song.instruments.front().id;
            auto& list = song.findPattern (pattern)->notes[instrument];
            list.clear();
            song.findPattern (pattern)->lengthSteps = 64;
            const double starts[] { 0.05, 1.05, 2.3, 3.2 };
            const float levels[] { 0.3f, 0.4f, 0.5f, 0.6f };
            for (int i = 0; i < 4; ++i)
            {
                model::Note n;
                n.startBeat = starts[i];
                n.lengthBeats = 0.5;
                n.key = 60 + i;
                n.velocity = levels[i];
                song.addNote (pattern, instrument, n);
            }
            studio.selectPattern (pattern);
            studio.selectInstrument (instrument);
            studio.changed();
            view = std::make_unique<app::PianoRollView> (studio);
            view->setSize (width, height);
            view->setVisible (true);
        }

        std::vector<model::Note>& notes() { return studio.project().findPattern (pattern)->notes[instrument]; }

        template <typename T> T& get (const juce::String& id)
        {
            auto* c = dynamic_cast<T*> (find (*view, id));
            INFO (id.toStdString());
            REQUIRE (c != nullptr);
            return *c;
        }
        static juce::Component* find (juce::Component& in, const juce::String& id)
        {
            for (auto* c : in.getChildren())
            {
                if (c->getComponentID() == id)
                    return c;
                if (auto* deeper = find (*c, id))
                    return deeper;
            }
            return nullptr;
        }
        juce::Slider& slider (const char* id) { return get<juce::Slider> (id); }

        static juce::MouseEvent event (juce::Component& c, juce::Point<float> at, juce::Point<float> down, bool dragged, int mods = 0)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at,
                                     juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &c, &c, juce::Time::getCurrentTime(), down, juce::Time::getCurrentTime(), 1, dragged);
        }
        /** A drag as the slider reports it: start, each value on the way, end. */
        void drag (const char* id, std::initializer_list<double> values)
        {
            auto& s = slider (id);
            s.onDragStart();
            for (const auto v : values)
                s.setValue (v, juce::sendNotificationSync);
            s.onDragEnd();
        }
        /** Lets the view's timer notice a new selection. */
        static void settle()
        {
            for (int i = 0; i < 4; ++i)
            {
                juce::Thread::sleep (40);
                juce::Timer::callPendingTimersSynchronously();
            }
        }

        /** Clicks a note in the grid, as the user does. */
        void click (size_t index, int mods = 0)
        {
            const auto n = notes()[index];
            for (int x = 64; x < view->getWidth(); x += 4)
                for (int y = 40; y < view->getHeight() - 110; y += 4)
                {
                    auto* c = view->getComponentAt (x, y);
                    if (c == nullptr || c->getWidth() < 500)
                        continue;
                    // The grid: 96 px a beat from its left edge at this zoom.
                    const auto local = c->getLocalPoint (view.get(), juce::Point<int> (x, y));
                    if (std::abs (local.x - (n.startBeat * 96.0 + 20.0)) > 2.0)
                        continue;
                    const auto before = studio.project();
                    const auto at = local.toFloat();
                    if (c->getMouseCursor() == juce::MouseCursor::NoCursor)
                        continue;
                    c->mouseMove (event (*c, at, at, false));
                    if (c->getMouseCursor() != juce::MouseCursor::DraggingHandCursor)
                        continue;
                    c->mouseDown (event (*c, at, at, false, mods));
                    c->mouseUp (event (*c, at, at, false, mods));
                    settle();
                    return;
                }
            FAIL ("note " << index << " not found in the grid");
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

TEST_CASE ("The velocity slider moves notes together, as one undo step a drag", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto original = r.notes();
    auto& v = r.slider ("noteVelocity");
    CHECK (v.getValue() == 57.0);   // the average of 0.3 to 0.6
    CHECK (r.slider ("noteStrength").getTextFromValue (0.0) == "0%");
    CHECK (r.slider ("noteSwing").getValueFromText ("67%") == Approx (0.67));
    r.shoot ("controls-rest");

    r.drag ("noteVelocity", { 60.0, 127.0, 77.0 });
    for (size_t i = 0; i < 4; ++i)
        CHECK (r.notes()[i].velocity == Approx (original[i].velocity + 20.0f / 127.0f).margin (1e-5));   // the limit on the way cost nothing
    CHECK (v.getValue() == 77.0);
    r.shoot ("controls-velocity");

    r.studio.undo();
    CHECK (r.notes() == original);
    CHECK (v.getValue() == 57.0);
    r.studio.redo();
    CHECK (r.notes()[0].velocity > original[0].velocity);

    // Out and back again is not a change, so it leaves no undo step.
    r.studio.undo();
    const bool could = r.studio.canUndo();
    r.drag ("noteVelocity", { 90.0, 57.0 });
    CHECK (r.notes() == original);
    CHECK (r.studio.canUndo() == could);

    r.get<juce::Button> ("noteEven").onClick();
    for (const auto& n : r.notes())
        CHECK (n.velocity == Approx (57.0f / 127.0f));
    r.studio.undo();
    CHECK (r.notes() == original);
}

TEST_CASE ("Only the selected notes change", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto original = r.notes();
    r.click (1);
    CHECK (r.slider ("noteVelocity").getValue() == 51.0);
    r.click (2, juce::ModifierKeys::shiftModifier);
    CHECK (r.slider ("noteVelocity").getValue() == 57.0);
    r.shoot ("controls-selected");
    r.drag ("noteVelocity", { 67.0 });
    CHECK (r.notes()[0] == original[0]);
    CHECK (r.notes()[1].velocity > original[1].velocity);
    CHECK (r.notes()[2].velocity > original[2].velocity);
    CHECK (r.notes()[3] == original[3]);
}

TEST_CASE ("Time and articulation can be taken back and combined", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto original = r.notes();
    r.drag ("noteStrength", { 0.3, 1.0 });
    CHECK (r.notes()[0].startBeat == Approx (0.0).margin (1e-9));
    CHECK (r.notes()[2].startBeat == Approx (2.25));
    r.drag ("noteSwing", { 0.66 });
    CHECK (r.notes()[2].startBeat == Approx (2.0 + 0.66 * 0.5));
    r.drag ("noteStrength", { 0.5 });   // from the notes as they were, not from the quantized ones
    CHECK (r.notes()[0].startBeat == Approx (0.025));

    auto& style = r.get<juce::ComboBox> ("noteStyle");
    style.setSelectedItemIndex (1, juce::sendNotificationSync);   // Legato
    CHECK (r.notes()[0].startBeat + r.notes()[0].lengthBeats == Approx (r.notes()[1].startBeat));
    r.shoot ("controls-legato");
    style.setSelectedItemIndex (3, juce::sendNotificationSync);   // Staccato
    CHECK (r.slider ("noteLength").getValue() == Approx (0.4));
    CHECK (r.notes()[3].lengthBeats == Approx (0.2).margin (0.01));

    r.get<juce::Button> ("noteReset").onClick();
    CHECK (r.notes() == original);
    for (int i = 0; i < 6; ++i)
        r.studio.undo();
    CHECK (r.notes() == original);
}

TEST_CASE ("An edit, another instrument or undo starts the controls again", "[app][pianoroll][notecontrols]")
{
    Rig r;
    r.drag ("noteStrength", { 1.0 });
    CHECK (r.slider ("noteStrength").getValue() == 1.0);
    r.studio.checkpoint();
    r.notes()[0].key = 72;
    r.studio.changed();
    CHECK (r.slider ("noteStrength").getValue() == 0.0);
    r.drag ("noteVelocity", { 70.0 });
    CHECK (r.notes()[0].key == 72);   // the edit is kept

    // Notes that change under a drag end it: nothing is written over them.
    auto& s = r.slider ("noteLength");
    s.onDragStart();
    s.setValue (0.5, juce::sendNotificationSync);
    r.notes().pop_back();
    r.studio.changed();
    const auto after = r.notes();
    s.setValue (0.2, juce::sendNotificationSync);
    s.onDragEnd();
    CHECK (r.notes() == after);
    CHECK (s.getValue() == 1.0);   // and the slider does not keep the value it never applied
    r.drag ("noteVelocity", { 80.0 });
    for (size_t i = 0; i < after.size(); ++i)
        CHECK (r.notes()[i].lengthBeats == after[i].lengthBeats);

    REQUIRE (r.studio.project().instruments.size() > 1);
    r.studio.selectInstrument (r.studio.project().instruments[1].id);
    CHECK (r.slider ("noteLength").getValue() == 1.0);
    r.studio.project().findPattern (r.pattern)->notes.erase (r.studio.selectedInstrument());
    r.studio.changed();
    CHECK_FALSE (r.slider ("noteVelocity").isEnabled());   // no notes, nothing to move
}

TEST_CASE ("A drag that loses its selection can still be undone", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto original = r.notes();
    auto& s = r.slider ("noteVelocity");
    s.onDragStart();
    s.setValue (90.0, juce::sendNotificationSync);
    const auto partial = r.notes();
    REQUIRE (partial != original);
    r.click (1);   // another selection under the drag
    s.setValue (20.0, juce::sendNotificationSync);
    s.onDragEnd();
    CHECK (r.notes() == partial);
    r.studio.undo();
    CHECK (r.notes() == original);
    r.studio.redo();
    CHECK (r.notes() == partial);
}

TEST_CASE ("An edit made during a drag is undone before the drag", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto original = r.notes();
    const auto patterns = r.studio.project().patterns.size();
    auto& s = r.slider ("noteVelocity");
    s.onDragStart();
    s.setValue (90.0, juce::sendNotificationSync);
    const auto partial = r.notes();
    REQUIRE (partial != original);

    SECTION ("a new pattern, which also leaves the notes")
    {
        r.studio.selectNextEmptyPattern();
        REQUIRE (r.studio.project().patterns.size() == patterns + 1);
        s.setValue (20.0, juce::sendNotificationSync);
        s.onDragEnd();
        r.studio.undo();
        CHECK (r.studio.project().patterns.size() == patterns);
    }
    SECTION ("an edit of the same notes")
    {
        r.studio.checkpoint();
        r.notes().pop_back();
        r.studio.changed();
        s.onDragEnd();
        r.studio.undo();
    }
    CHECK (r.notes() == partial);
    r.studio.undo();
    CHECK (r.notes() == original);
    r.studio.redo();
    CHECK (r.notes() == partial);
}

TEST_CASE ("An undo during a drag adds no step", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto original = r.notes();
    r.drag ("noteVelocity", { 70.0 });
    auto& s = r.slider ("noteVelocity");
    s.onDragStart();
    s.setValue (90.0, juce::sendNotificationSync);
    r.studio.undo();
    s.onDragEnd();
    CHECK (r.notes() == original);
    CHECK (r.studio.canRedo());
}

TEST_CASE ("Lengthening stays inside the pattern", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto steps = r.studio.project().findPattern (r.pattern)->lengthSteps;
    r.notes().back().startBeat = 15.75;
    r.notes().back().lengthBeats = 0.25;
    r.studio.changed();
    r.drag ("noteLength", { 2.0 });
    CHECK (r.notes().back().startBeat + r.notes().back().lengthBeats == Approx (16.0));
    CHECK (r.studio.project().findPattern (r.pattern)->lengthSteps == steps);
}

TEST_CASE ("No piano roll control is squeezed away at any window width", "[app][pianoroll][notecontrols]")
{
    Rig r;
    const auto boxFor = [&r] (const juce::String& tip) -> juce::Component*
    {
        std::function<juce::Component* (juce::Component&)> search = [&] (juce::Component& in) -> juce::Component*
        {
            for (auto* c : in.getChildren())
            {
                if (auto* box = dynamic_cast<juce::ComboBox*> (c); box != nullptr && box->getText().startsWith (tip))
                    return c;
                if (auto* t = dynamic_cast<juce::TooltipClient*> (c); t != nullptr && t->getTooltip().startsWith (tip))
                    return c;
                if (auto* deeper = search (*c))
                    return deeper;
            }
            return nullptr;
        };
        return search (*r.view);
    };
    for (const bool open : { true, false })
    for (const int width : { 850, 1020, 1100, 1248, 1300, 1359, 1360, 1400, 1500, 1690, 1920, 2560 })
    {
        r.view->showNoteControls (open);
        r.view->setSize (width, 456);
        INFO (width << (open ? " open" : " folded"));
        for (const auto* tip : { "Note property lane", "Musical typing", "Step record", "Quantize (Q)", "No song key yet", "Snap: 1/16",
                                 "Piano roll tools", "Draw", "Record what you play", "Instrument: " })
        {
            if (width == 850 && juce::String (tip) == "Piano roll tools")
                continue;   // the smallest window squeezes Tools, as before ADR-0230 (its limits say so)
            auto* c = boxFor (tip);
            INFO (tip);
            REQUIRE (c != nullptr);
            CHECK (c->getWidth() >= (dynamic_cast<juce::ComboBox*> (c) != nullptr ? 90 : 22));
            CHECK (c->getHeight() >= 20);
            CHECK (c->getParentComponent()->getLocalBounds().contains (c->getBounds()));
            // Nothing lies on top of it or beside it in the same place.
            for (auto* other : c->getParentComponent()->getChildren())
                if (other != c && other->isVisible())
                {
                    INFO (other->getName() << " " << other->getBounds().toString());
                    CHECK_FALSE (other->getBounds().intersects (c->getBounds()));
                }
        }
        r.shoot ((open ? "width-" : "folded-") + juce::String (width));
    }
    r.view->showNoteControls (true);
    // Folded: a rail, and the notes get the room.
    r.view->setSize (1690, 456);
    bool told = true;
    r.view->onNoteControlsShown = [&told] (bool open) { told = open; };
    r.get<juce::Button> ("noteControlsFold").onClick();
    CHECK_FALSE (told);
    CHECK_FALSE (r.view->noteControlsOpen());
    CHECK (r.get<juce::Component> ("noteControls").getWidth() < 40);
    r.shoot ("controls-folded");
    r.get<juce::Button> ("noteControlsFold").onClick();
    CHECK (r.view->noteControlsOpen());
}

TEST_CASE ("Every note control has a tooltip with a title", "[app][pianoroll][notecontrols][tooltip]")
{
    Rig r;
    for (const auto* id : { "noteVelocity", "noteStrength", "noteSwing", "noteLength", "noteGap", "noteVariation", "noteGrid", "noteStyle",
                            "noteEven", "noteSeed", "noteStopAtNext", "noteReset", "noteTechnique", "noteControlsFold" })
    {
        INFO (id);
        auto& c = r.get<juce::Component> (id);
        auto* t = dynamic_cast<juce::TooltipClient*> (&c);
        REQUIRE (t != nullptr);
        CHECK (t->getTooltip().contains (": "));
    }
    // Without an articulation map the technique button says what is missing instead of doing nothing.
    r.get<juce::Button> ("noteTechnique").onClick();
    CHECK (r.studio.lastMessage().contains ("articulation map"));
}

TEST_CASE ("The note controls in every look", "[app][pianoroll][notecontrols]")
{
    if (juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {}).isEmpty())
        SKIP ("set MS_SHOTS to a folder for the pictures");
    Rig r;
    const auto before = ui::currentLook().id;
    for (const auto& look : ui::looks())
    {
        ui::applyLook (look.id);
        r.sound.laf.applyTokens();
        r.view->sendLookAndFeelChange();
        r.shoot ("look-" + look.id);
    }
    ui::applyLook (before);
}
