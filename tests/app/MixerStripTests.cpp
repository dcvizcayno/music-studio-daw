#include "LiveSoundRig.h"

#include <views/MixerView.h>

#include <catch2/catch_approx.hpp>

#include <functional>

using namespace ms;

namespace
{
    /** A mixer with a few empty channels, one with nine effects and two sends, and two buses. */
    struct Rig
    {
        app::test::LiveSoundRig sound { [] (double t, int) { return 0.3f * static_cast<float> (std::sin (t * 1400.0)); } };
        app::Studio& studio = sound.studio;
        std::unique_ptr<app::MixerView> view;
        int busy = 0;

        Rig()
        {
            auto& song = studio.project();
            song.instruments.clear();
            song.mixer.resize (1);
            for (const auto* name : { "Vocals", "Guitar", "Synth", "Drums", "Bass", "Reverb bus", "Delay bus" })
            {
                model::MixerChannel m;
                m.name = name;
                m.volume = 1.0f;
                song.mixer.push_back (m);
            }
            song.tracks.front().mixerChannel = 1;
            busy = 1;
            for (const auto* type : { "eq", "compressor", "saturator", "delay", "reverb", "chorus", "limiter", "gate", "filter" })
                song.addEffect (busy, type);
            song.mixer[1].sends = { { 6, 0.3f }, { 7, 0.2f } };
            REQUIRE (song.mixer[1].effects.size() == 9);
            view = std::make_unique<app::MixerView> (studio);
            view->setPanelVisible (false);
            view->setVisible (true);
            size (430);
        }
        void size (int height)
        {
            view->setSize (1000, height);
            view->addToDesktop (0);
        }
        std::vector<std::string> names()
        {
            std::vector<std::string> list;
            for (const auto& m : studio.project().mixer)
                list.push_back (m.name);
            list.erase (list.begin());
            return list;
        }
        std::vector<juce::Slider*> faders()
        {
            std::vector<juce::Slider*> list;
            std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
            {
                if (auto* s = dynamic_cast<juce::Slider*> (&c); s != nullptr && s->getSliderStyle() == juce::Slider::LinearVertical && s->isShowing())
                    list.push_back (s);
                for (auto* child : c.getChildren())
                    walk (*child);
            };
            walk (*view);
            return list;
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

TEST_CASE ("Alt+Left and Alt+Right move every selected channel, in one undo step (ADR-0224)", "[app][mixer][move]")
{
    Rig r;
    using Names = std::vector<std::string>;
    r.view->selectChannel (4);         // Drums
    r.view->selectChannel (3, true);   // and Synth
    r.shoot ("move-start");
    const juce::KeyPress left (juce::KeyPress::leftKey, juce::ModifierKeys::altModifier, 0), right (juce::KeyPress::rightKey, juce::ModifierKeys::altModifier, 0);

    REQUIRE (r.view->keyPressed (left));
    r.shoot ("move-left");
    CHECK (r.names() == Names { "Vocals", "Synth", "Drums", "Guitar", "Bass", "Reverb bus", "Delay bus" });
    CHECK (r.view->selectedChannels() == std::set<int> { 2, 3 });
    r.view->keyPressed (left);
    REQUIRE (r.names() == Names { "Synth", "Drums", "Vocals", "Guitar", "Bass", "Reverb bus", "Delay bus" });
    CHECK (r.studio.project().mixer[3].sends[0].target == 6);

    r.view->keyPressed (left);   // at the end: nothing moves and nothing to undo
    CHECK (r.names() == Names { "Synth", "Drums", "Vocals", "Guitar", "Bass", "Reverb bus", "Delay bus" });
    r.view->keyPressed (right);
    CHECK (r.names() == Names { "Vocals", "Synth", "Drums", "Guitar", "Bass", "Reverb bus", "Delay bus" });
    CHECK (r.view->selectedChannels() == std::set<int> { 2, 3 });

    r.studio.undo();
    r.studio.undo();
    r.studio.undo();
    CHECK (r.names() == Names { "Vocals", "Guitar", "Synth", "Drums", "Bass", "Reverb bus", "Delay bus" });
}

TEST_CASE ("Every fader is the same height whatever its channel holds (ADR-0224)", "[app][mixer][fader]")
{
    Rig r;
    for (const int height : { 320, 360, 430, 520, 760 })
    {
        r.size (height);
        r.shoot ("mixer-" + juce::String (height));
        const auto faders = r.faders();
        REQUIRE (faders.size() >= 8);
        for (auto* f : faders)
        {
            INFO ("mixer " << height << ", fader " << f->getHeight());
            CHECK (f->getHeight() == faders.front()->getHeight());
            CHECK (f->getHeight() >= 72);
            CHECK (r.view->getLocalArea (f, f->getLocalBounds()).getBottom() <= height);
        }
    }
}

TEST_CASE ("The wheel reaches effects and sends that do not fit (ADR-0224)", "[app][mixer][fader]")
{
    Rig r;
    r.size (360);
    auto* fader = r.faders().front();
    auto* strip = fader->getParentComponent();
    auto* titled = dynamic_cast<ui::tooltip::Titled*> (strip);
    REQUIRE (titled != nullptr);
    const juce::Point<float> at (40.0f, 60.0f);
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                              strip, strip, now, at, now, 1, false);
    strip->mouseMove (e);
    const auto first = titled->getTooltipTitle();
    juce::StringArray seen { first };
    juce::MouseWheelDetails down {};
    down.deltaY = -0.12f;
    for (int i = 0; i < 40; ++i)
    {
        strip->mouseWheelMove (e, down);
        seen.addIfNotAlreadyThere (titled->getTooltipTitle());
    }
    r.shoot ("mixer-360-scrolled");
    // Scrolled to the end, both sends show above the pan knob.
    for (float y = 44.0f; y < static_cast<float> (fader->getY()); y += 4.0f)
    {
        strip->mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 40.0f, y }, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                            strip, strip, now, { 40.0f, y }, now, 1, false));
        seen.addIfNotAlreadyThere (titled->getTooltipTitle());
    }
    INFO (seen.joinIntoString (", "));
    CHECK (seen.contains ("Add an effect"));   // the row after the ninth effect
    CHECK (seen.contains ("Send to Delay bus"));
    down.deltaY = 5.0f;
    strip->mouseWheelMove (e, down);
    CHECK (titled->getTooltipTitle() == first);
}
