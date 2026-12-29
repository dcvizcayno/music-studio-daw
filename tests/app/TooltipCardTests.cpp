#include <ItemTips.h>
#include <MainComponent.h>
#include <ui/LookAndFeel.h>
#include <ui/Tooltip.h>
#include <views/BrowserPanel.h>

#include <catch2/catch_test_macros.hpp>

#include <ms/model/MrInstruments.h>

#include <functional>
#include <set>

using namespace ms;
using ui::tooltip::Text;

namespace
{
    juce::Component* findNamed (juce::Component& root, const std::function<bool (juce::Component&)>& matches)
    {
        if (matches (root))
            return &root;
        for (auto* c : root.getChildren())
            if (auto* found = findNamed (*c, matches))
                return found;
        return nullptr;
    }

    void shoot (juce::Component& c, const juce::String& name)
    {
        const auto folder = juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {});
        if (folder.isEmpty())
            return;
        const auto target = juce::File (folder).getChildFile (name + ".png");
        target.deleteFile();
        juce::FileOutputStream out (target);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f), out);
    }

    void moveOver (juce::Component& c, juce::Point<float> at)
    {
        const auto now = juce::Time::getCurrentTime();
        c.mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(),
                                       0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, at, now, 1, false));
    }
}

TEST_CASE ("Tooltip titles come from the control's name, and the text does not repeat them (ADR-0223)", "[app][tooltip]")
{
    using namespace ui::tooltip;
    juce::TextButton m ("M");
    CHECK (describe (m, "Mute. Right-click or Ctrl-click: solo this channel.") == Text { "Mute", "Right-click or Ctrl-click: solo this channel." });
    CHECK (describe (m, "Solo (Ctrl-click: exclusive). Buses keep playing.") == Text { "Solo", "Ctrl-click: exclusive. Buses keep playing." });
    CHECK (describe (m, "Volume (double-click for 0 dB)") == Text { "Volume", "Double-click for 0 dB" });
    CHECK (describe (m, "Mono: sum left and right") == Text { "Mono", "Sum left and right" });
    CHECK (describe (m, "Smart tool (1): move, trim") == Text { "Smart tool", "Move, trim (1)" });
    CHECK (describe (m, "Save the state (effects, EQ) to a file").title.isEmpty());
    CHECK (describe (m, "Pattern length") == Text { "Pattern length", {} });
    CHECK (describe (m, "Click to select (Ctrl adds). F2 renames.") == Text { {}, "Click to select (Ctrl adds). F2 renames." });
    CHECK (describe (m, {}) == Text {});

    juce::TextButton restore ("Restore");
    CHECK (describe (restore, "Restores the active bank only, and keeps the other one as it is") == Text { "Restore", "Restores the active bank only, and keeps the other one as it is" });
    restore.setTitle ("Restore preset");
    CHECK (describe (restore, "Restore preset: undo your changes").title == "Restore preset");
    CHECK (describe (restore, "Restore preset: undo your changes").body == "Undo your changes");

    CHECK (split (join ({ "File", "one\ntwo" })) == Text { "File", "one\ntwo" });
    CHECK (split ("No title\nhere") == Text { {}, "No title\nhere" });
}

TEST_CASE ("Tooltip cards stay in the window, wrap long text and keep clear of the mouse (ADR-0223)", "[app][tooltip]")
{
    using namespace ui::tooltip;
    const juce::Rectangle<int> window (0, 0, 1200, 700);
    const Text longText { "Timeline", juce::String::repeatedString ("Drag the top strip to set the loop. ", 9) };
    const Text shortText { "Mute", {} };
    for (const auto& text : { longText, shortText })
        for (int x = 0; x <= 1200; x += 60)
            for (int y = 0; y <= 700; y += 50)
            {
                const auto p = place (text, { x, y }, window);
                const auto card = p.bounds.reduced (shadow);
                CHECK (window.contains (card));
                CHECK_FALSE (card.contains (x, y));
                CHECK (card.getWidth() <= maxTextWidth + 2 * padX);
                CHECK (p.pointerX > static_cast<float> (shadow));
                CHECK (p.pointerX < static_cast<float> (p.bounds.getWidth() - shadow));
            }
    CHECK (place (longText, { 600, 650 }, window).below == false);
    CHECK (place (longText, { 600, 10 }, window).below == true);
}

TEST_CASE ("The app shows titled cards for tabs and mixer channels (ADR-0223)", "[app][tooltip]")
{
    ui::StudioLookAndFeel laf;
    ui::applyLook ("studio-night");
    laf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);
    {
        app::MainComponent app;
        app.setSize (1500, 900);
        auto* window = dynamic_cast<ui::tooltip::Window*> (findNamed (app, [] (auto& c) { return dynamic_cast<ui::tooltip::Window*> (&c) != nullptr; }));
        REQUIRE (window != nullptr);
        CHECK_FALSE (window->isOpaque());

        const auto describeAt = [] (juce::Component& c)
        {
            auto* client = dynamic_cast<juce::TooltipClient*> (&c);
            return client != nullptr ? ui::tooltip::describe (c, client->getTooltip()) : Text {};
        };
        /** Finds the place in a component whose card has this title, moving the mouse over it. */
        const auto find = [&] (const juce::String& title, juce::Point<int>& where) -> Text
        {
            Text found;
            findNamed (app, [&] (juce::Component& c)
            {
                if (dynamic_cast<ui::tooltip::Titled*> (&c) == nullptr || ! c.isVisible() || c.getWidth() == 0)
                    return false;
                for (int y = 4; y < c.getHeight(); y += 6)
                    for (int x = 4; x < c.getWidth(); x += 12)
                    {
                        moveOver (c, { static_cast<float> (x), static_cast<float> (y) });
                        if (const auto t = describeAt (c); t.title == title)
                        {
                            found = t;
                            where = app.getLocalPoint (&c, juce::Point<int> (x + 4, y + 2));
                            return true;
                        }
                    }
                return false;
            });
            return found;
        };
        const auto show = [&] (const juce::String& title, const juce::String& shot)
        {
            juce::Point<int> at;
            const auto t = find (title, at);
            INFO (title.toStdString());
            CHECK (t.title == title);
            CHECK (t.body.isNotEmpty());
            window->displayTip (app.localPointToGlobal (at), ui::tooltip::join (t));
            CHECK (app.getLocalBounds().contains (window->getBounds().reduced (ui::tooltip::shadow)));
            shoot (app, shot);
            window->hideTip();
        };
        show ("Routing", "tip-routing");
        juce::Point<int> at;
        if (find ("Mixer", at).title.isNotEmpty())
            if (auto* tabs = dynamic_cast<ui::Segmented*> (findNamed (app, [&] (auto& c) { auto* s = dynamic_cast<ui::Segmented*> (&c); return s != nullptr && s->getTooltipTitle() == "Mixer"; })))
                tabs->setSelected (5, true);
        show ("Open hat", "tip-open-hat");
        show ("Add an effect", "tip-add-effect");
        show ("Timeline", "tip-timeline");
        ui::applyLook ("linen");
        laf.applyTokens();
        show ("Open hat", "tip-light");

        // Every tooltip built with the main window, for reading through the titles.
        juce::StringArray lines;
        int tips = 0, untitled = 0;
        findNamed (app, [&] (juce::Component& c)
        {
            if (const auto t = describeAt (c); t.title.isNotEmpty() || t.body.isNotEmpty())
            {
                ++tips;
                untitled += t.title.isEmpty() ? 1 : 0;
                lines.addIfNotAlreadyThere ((t.title.isEmpty() ? juce::String ("(none)") : t.title) + "  |  " + t.body);
            }
            return false;
        });
        CHECK (tips > 50);
        CHECK (untitled == 0);
        WARN (tips << " tooltips, " << untitled << " without a title");
        if (const auto folder = juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {}); folder.isNotEmpty())
            juce::File (folder).getChildFile ("tips.txt").replaceWithText (lines.joinIntoString ("\n"));
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Every instrument and built-in effect in the browser shows its card (ADR-0227)", "[app][tooltip][itemtips]")
{
    ui::StudioLookAndFeel laf;
    ui::applyLook ("studio-night");
    laf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);
    {
        app::MainComponent app;
        app.setSize (1500, 900);
        auto* browser = dynamic_cast<app::BrowserPanel*> (findNamed (app, [] (auto& c) { return dynamic_cast<app::BrowserPanel*> (&c) != nullptr; }));
        REQUIRE (browser != nullptr);
        auto* list = findNamed (*browser, [] (auto& c) { return c.getTitle() == "Browser items"; });
        REQUIRE (list != nullptr);
        auto* client = dynamic_cast<juce::TooltipClient*> (list);
        REQUIRE (client != nullptr);

        /** The cards met when the mouse goes down the whole list. */
        const auto cards = [&]
        {
            std::set<juce::String> out;
            for (int y = 2; y < list->getHeight(); y += 8)
            {
                moveOver (*list, { 60.0f, static_cast<float> (y) });
                if (const auto tip = client->getTooltip(); tip.isNotEmpty())
                    out.insert (tip);
            }
            return out;
        };

        const auto all = cards();
        for (const auto& sound : app::builtinSounds())
            CHECK (all.count (app::itemtips::tooltipText (app::itemtips::forSound (sound.spec))) == 1);
        for (const auto& lead : model::instruments::leads())
            CHECK (all.count (app::itemtips::tooltipText (app::itemtips::forSound ("mr:" + juce::String (lead.familyId)))) == 1);
        for (const auto type : dsp::allEffectTypes)
            CHECK (all.count (app::itemtips::tooltipText (app::itemtips::forEffect (type))) == 1);

        // A search lists the drum styles too.
        browser->setSearchText ("kick");
        const auto kicks = cards();
        for (const auto& style : app::builtinDrumStyles())
            if (style.spec.startsWith ("kick:"))
                CHECK (kicks.count (app::itemtips::tooltipText (app::itemtips::forSound (style.spec))) == 1);
        browser->setSearchText ({});

        // Section headers have no card.
        moveOver (*list, { 60.0f, 12.0f });
        CHECK (client->getTooltip().isEmpty());
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Cards for a call-out open in front of it (ADR-0227)", "[app][tooltip][itemtips]")
{
    juce::Component frame, content, callOut, inContent, inCallOut;
    frame.addAndMakeVisible (content);
    frame.addAndMakeVisible (callOut);
    content.addAndMakeVisible (inContent);
    callOut.addAndMakeVisible (inCallOut);

    ui::tooltip::Window window (&content);
    window.shareWindowWith (inContent);
    CHECK (window.getParentComponent() == &content);
    window.shareWindowWith (inCallOut);
    CHECK (window.getParentComponent() == &frame);
    window.toFront (false);
    CHECK (frame.getIndexOfChildComponent (&window) > frame.getIndexOfChildComponent (&callOut));
    window.shareWindowWith (inContent);
    CHECK (window.getParentComponent() == &frame);
}
