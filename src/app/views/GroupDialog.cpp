#include "GroupDialog.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int dialogWidth = 560;
        constexpr int introHeight = 76;
        constexpr int nameHeight = size::controlHeight + 2 * space::md;
        constexpr int partHeight = 56;
        constexpr int footerHeight = size::controlHeight + 2 * space::lg;

        const char* const details[] {
            "Route them into one new bus with the group's name, with its own fader and effects.",
            "Volume, mute, solo and arm move together. Offsets between faders are kept.",
            "Select, move, cut and delete their clips that overlap in time together, so multi-mic takes stay in phase.",
            "Put them in a folder track named after the group. No change to the sound.",
        };

        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    }

    void GroupDialog::show (Studio& studio, std::vector<model::Id> tracks)
    {
        int usable = 0;
        for (const auto id : tracks)
            if (const auto* t = studio.project().findTrack (id); t != nullptr && (t->kind == model::TrackKind::audio || t->kind == model::TrackKind::midi))
                ++usable;
        if (usable < 2)
        {
            studio.setMessage ("Ctrl-click two or more track headers (audio or MIDI), or select clips on them, then press Ctrl+G.");
            return;
        }
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (new GroupDialog (studio, std::move (tracks)));
        options.dialogTitle = "Group tracks";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
    }

    GroupDialog::GroupDialog (Studio& s, std::vector<model::Id> t) : studio (s), tracks (std::move (t))
    {
        // The default name: what create() would pick, shown so it can be changed.
        {
            auto preview = studio.project();
            model::groups::Options o;
            o.sum = o.fold = false;
            if (const auto id = model::groups::create (preview, tracks, o); id != model::invalidId)
                name.setText (u (model::groups::find (preview, id)->name), false);
        }
        name.setTitle ("Group name");
        name.setTooltip ("The name of the group, its bus and its folder");
        addAndMakeVisible (name);

        for (size_t i = 0; i < parts.size(); ++i)
        {
            parts[i].setToggleState (true, juce::dontSendNotification);
            parts[i].setTooltip (details[i]);
            addAndMakeVisible (parts[i]);
        }

        groupButton.setLabel ("Group");
        groupButton.onClick = [this] { (void) confirm(); };
        cancelButton.setLabel ("Cancel");
        cancelButton.onClick = [this] { close(); };
        for (auto* b : { &groupButton, &cancelButton })
            addAndMakeVisible (*b);

        setSize (dialogWidth, introHeight + nameHeight + static_cast<int> (parts.size()) * partHeight + footerHeight);
        setWantsKeyboardFocus (true);
    }

    model::groups::Options GroupDialog::currentOptions() const
    {
        model::groups::Options o;
        o.sum = parts[0].getToggleState();
        o.linkControls = parts[1].getToggleState();
        o.linkEdits = parts[2].getToggleState();
        o.fold = parts[3].getToggleState();
        o.name = name.getText().trim().substring (0, 64).toStdString();
        return o;
    }

    core::Result GroupDialog::confirm()
    {
        auto before = studio.project();
        const auto options = currentOptions();
        const auto group = model::groups::create (studio.project(), tracks, options);
        if (group == model::invalidId)
        {
            const auto why = juce::String (options.sum ? "The mixer may be full, or a route would loop. " : "")
                           + "Group needs two or more audio or MIDI tracks.";
            studio.setMessage (why);
            return core::Result::failure (why.toStdString());
        }
        studio.checkpointFrom (std::move (before));
        studio.changed();
        const auto* g = model::groups::find (studio.project(), group);
        studio.setMessage ("Grouped " + juce::String (static_cast<int> (model::groups::members (studio.project(), group).size())) + " tracks as "
                           + u (g->name) + ". Ctrl+Shift+G ungroups.");
        close();
        return core::Result::success();
    }

    bool GroupDialog::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::returnKey)
        {
            (void) confirm();
            return true;
        }
        return false;
    }

    void GroupDialog::close()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
    }

    void GroupDialog::resized()
    {
        auto area = getLocalBounds().reduced (space::xl, 0);
        area.removeFromTop (introHeight);
        name.setBounds (area.removeFromTop (nameHeight).withSizeKeepingCentre (area.getWidth(), size::controlHeight));
        for (auto& part : parts)
        {
            auto row = area.removeFromTop (partHeight);
            part.setBounds (row.removeFromTop (size::controlHeight + space::xs).removeFromLeft (220).withTrimmedTop (space::sm));
        }
        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::xl, space::lg);
        groupButton.setBounds (footer.removeFromRight (110));
        footer.removeFromRight (space::sm);
        cancelButton.setBounds (footer.removeFromRight (100));
    }

    void GroupDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto area = getLocalBounds().reduced (space::xl, 0);
        auto intro = area.removeFromTop (introHeight).withTrimmedTop (space::lg);
        g.setColour (colour::text);
        g.setFont (currentLook().editorialHeadings ? displayFont (type::display) : font (type::title, Weight::semibold));
        g.drawText ("Group " + juce::String (static_cast<int> (tracks.size())) + " tracks", intro.removeFromTop (24), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText ("Pick what the group does. Link controls and link edits can be turned off later in the track menu.",
                    intro.removeFromTop (18), juce::Justification::centredLeft, true);

        area.removeFromTop (nameHeight);
        g.setFont (font (type::label));
        for (size_t i = 0; i < parts.size(); ++i)
        {
            auto row = area.removeFromTop (partHeight);
            row.removeFromTop (size::controlHeight + space::xs);
            g.setColour (colour::textDim);
            g.drawFittedText (details[i], row.withTrimmedLeft (space::xs), juce::Justification::topLeft, 2);
            g.setColour (colour::hairline);
            g.fillRect (row.getX(), row.getBottom() - 1, row.getWidth(), 1);
        }

        auto footer = getLocalBounds().removeFromBottom (footerHeight);
        g.setColour (colour::hairline);
        g.fillRect (0, footer.getY(), getWidth(), 1);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText ("Ctrl+G group, Ctrl+Shift+G ungroup", footer.reduced (space::xl, 0), juce::Justification::centredLeft, true);
    }
}
