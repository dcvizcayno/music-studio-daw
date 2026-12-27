#include "LiveSoundRig.h"

#include <views/ArrangementView.h>

#include <ms/model/RecordOver.h>

#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    /** An arrangement with one track, driven through the mouse events the user makes (ADR-0218). */
    struct Rig
    {
        app::test::LiveSoundRig sound { [] (double t, int) { return 0.4f * static_cast<float> (std::sin (t * 1400.0) * (0.3 + 0.7 * std::abs (std::sin (t * 5.0)))); } };
        app::Studio& studio = sound.studio;
        model::Id track = studio.project().tracks.front().id;
        std::string file = studio.project().tracks.front().clips.front().audioFile;
        std::unique_ptr<app::ArrangementView> view;

        Rig()
        {
            studio.project().findTrack (track)->clips.clear();
            studio.project().addAudioClip (track, file, 0.0, 16.0);
            studio.changed();
            view = std::make_unique<app::ArrangementView> (studio);
            view->setSize (1200, 480);
            view->setVisible (true);
        }

        void record (double from, double to)   // what a finished Lanes recording does
        {
            auto& song = studio.project();
            model::Clip c;
            c.kind = model::ClipKind::audio;
            c.audioFile = file;
            c.startBeat = from;
            c.lengthBeats = to - from;
            model::Take t;
            t.name = "Take " + std::to_string (std::max (model::takesOver (song, track, from, to), 1) + 1);
            t.clips = { c };
            REQUIRE (model::recordLanes (song, track, from, to, { t }).groupId != model::invalidId);
            studio.changed();
        }

        static void collect (juce::Component& c, std::vector<juce::Button*>& into)
        {
            for (auto* child : c.getChildren())
            {
                if (auto* b = dynamic_cast<juce::Button*> (child); b != nullptr && b->isVisible() && b->getButtonText() == "Play")
                    into.push_back (b);
                collect (*child, into);
            }
        }
        /** The Play buttons of the take lanes, top to bottom. */
        std::vector<juce::Button*> lanes()
        {
            std::vector<juce::Button*> out;
            collect (*view, out);
            std::sort (out.begin(), out.end(), [this] (auto* a, auto* b) { return y (*a) < y (*b); });
            return out;
        }
        int y (juce::Component& c) const { return view->getLocalPoint (&c, juce::Point<int> (0, c.getHeight() / 2)).y; }

        juce::MouseEvent event (juce::Component& c, juce::Point<float> at, juce::Point<float> down, bool dragged)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier,
                                     0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), down, juce::Time::getCurrentTime(), 1, dragged);
        }
        void drag (int fromX, int toX, int atY)
        {
            auto* target = view->getComponentAt (fromX, atY);
            REQUIRE (target != nullptr);
            const auto a = target->getLocalPoint (view.get(), juce::Point<int> (fromX, atY)).toFloat();
            const auto b = target->getLocalPoint (view.get(), juce::Point<int> (toX, atY)).toFloat();
            target->mouseDown (event (*target, a, a, false));
            target->mouseDrag (event (*target, b, a, true));
            target->mouseUp (event (*target, b, a, true));
        }

        const model::TakeGroup& group() { return studio.project().findTrack (track)->takeGroups.front(); }
        model::Id playing (double beat)
        {
            for (const auto& s : group().comp)
                if (beat >= s.fromBeat && beat < s.toBeat)
                    return s.takeId;
            return model::invalidId;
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
    constexpr int header = 196;   // the header column; beats start here at 22 px each
    int xOf (double beat) { return header + juce::roundToInt (beat * 22.0); }
}

TEST_CASE ("Take lanes open under the track in Lanes mode, one row per take", "[app][recordover][takelanes]")
{
    Rig r;
    CHECK (r.lanes().empty());
    r.studio.setRecordOver (model::RecordOver::lanes);
    CHECK (r.lanes().empty());   // one clip, no takes
    r.record (4.0, 8.0);
    CHECK (r.lanes().size() == 2);
    r.record (6.0, 12.0);
    REQUIRE (r.lanes().size() == 3);
    r.shoot ("lanes-open");

    r.studio.setTakeLanesShown (r.track, false);
    CHECK (r.lanes().empty());
    r.shoot ("lanes-closed");
    r.studio.setTakeLanesShown (r.track, true);
    r.studio.setRecordOver (model::RecordOver::tape);
    CHECK (r.lanes().size() == 3);   // shown by hand: it stays
}

TEST_CASE ("Switching to Lanes shows takes the song already has", "[app][recordover][takelanes]")
{
    Rig r;
    r.record (4.0, 8.0);
    CHECK (r.lanes().empty());
    r.studio.setRecordOver (model::RecordOver::lanes);
    CHECK (r.lanes().size() == 2);
}

TEST_CASE ("Dragging across a lane uses that take there, as one undo step", "[app][recordover][takelanes]")
{
    Rig r;
    r.studio.setRecordOver (model::RecordOver::lanes);
    r.record (4.0, 12.0);
    const auto original = r.group().takes[0].id, second = r.group().takes[1].id;
    REQUIRE (r.playing (6.0) == second);

    // The first lane, bar 2 (beats 4 to 8): the drag snaps outward to the bar.
    r.drag (xOf (4.5), xOf (7.5), r.y (*r.lanes()[0]));
    CHECK (r.playing (5.0) == original);
    CHECK (r.playing (7.9) == original);
    CHECK (r.playing (9.0) == second);
    r.shoot ("lanes-comped");
    r.studio.undo();
    CHECK (r.playing (5.0) == second);

    // Dragging the short lane past its end changes only where it has sound.
    r.drag (xOf (0.5), xOf (15.5), r.y (*r.lanes()[1]));
    CHECK (r.playing (2.0) == original);
    CHECK (r.playing (14.0) == original);
    CHECK (r.playing (9.0) == second);

    // A plain click changes nothing.
    const auto comp = r.group().comp.size();
    r.drag (xOf (2.0), xOf (2.0), r.y (*r.lanes()[1]));
    CHECK (r.group().comp.size() == comp);
}

TEST_CASE ("A lane's Play button plays only that lane", "[app][recordover][takelanes]")
{
    Rig r;
    r.studio.setRecordOver (model::RecordOver::lanes);
    r.record (4.0, 8.0);
    CHECK (r.lanes()[1]->getToggleState());
    CHECK_FALSE (r.lanes()[0]->getToggleState());
    r.lanes()[0]->onClick();
    CHECK (r.playing (6.0) == r.group().takes[0].id);
    CHECK (r.lanes()[0]->getToggleState());
    CHECK_FALSE (r.lanes()[1]->getToggleState());
}

TEST_CASE ("Deleting takes from their lanes ends with a plain track", "[app][recordover][takelanes]")
{
    Rig r;
    r.studio.setRecordOver (model::RecordOver::lanes);
    r.record (4.0, 8.0);
    const auto id = r.group().id;
    CHECK (r.studio.removeTake (r.track, id, r.group().takes[1].id));
    CHECK (r.lanes().size() == 1);
    CHECK (r.playing (6.0) == r.group().takes[0].id);
    CHECK (r.studio.removeTake (r.track, id, r.group().takes[0].id));
    CHECK (r.lanes().empty());
    r.studio.undo();
    r.studio.undo();
    CHECK (r.lanes().size() == 2);
}
