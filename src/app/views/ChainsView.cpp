#include "ChainsView.h"

#include "EffectEditor.h"
#include "../ui/InstrumentIcons.h"

#include <ms/dsp/Effects.h>
#include <ms/model/Roles.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace ch = model::chains;

    namespace
    {
        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        juce::String roleName (const std::string& id)
        {
            if (const auto r = model::roles::fromId (id))
                return model::roles::info (*r).name;
            return utf8 (id);
        }

        juce::String busName (const ch::ChainSet& set, const ch::Chain& chain)
        {
            if (chain.bus.empty())
                return "Master";
            if (chain.bus == ch::instrumentsBus)
                return "Instruments (audio or MIDI) bus";
            const auto* b = set.bus (chain.bus);
            return b != nullptr ? utf8 (b->name) : utf8 (chain.bus);
        }

        /** "Low cut 90 Hz, Band 3 -2.5 dB" from the step's settings, in the effect's own order. */
        juce::String summary (const ch::Step& step, int maxItems = 3)
        {
            const auto type = dsp::effectTypeFromString (step.effect);
            if (! type)
                return {};
            juce::StringArray items;
            for (const auto& spec : dsp::paramSpecs (*type))
            {
                const auto it = step.params.find (spec.id);
                if (it == step.params.end())
                    continue;
                if (spec.toggle)
                {
                    if (it->second >= 0.5f)
                        items.add (spec.name);   // a switch reads as its name when on, and is left out when off
                    continue;
                }
                items.add (juce::String (spec.name) + " " + EffectEditor::formatValue (spec, it->second));
                if (items.size() >= maxItems)
                    break;
            }
            return items.isEmpty() ? juce::String ("Default settings") : items.joinIntoString (", ");
        }

        juce::String panText (float pan)
        {
            if (std::abs (pan) < 0.005f)
                return "centre";
            return juce::String (juce::roundToInt (std::abs (pan) * 100.0f)) + (pan < 0.0f ? "% left" : "% right");
        }

        /** A rounded chip with text; returns its width. */
        int chip (juce::Graphics& g, juce::Rectangle<int>& row, const juce::String& text, juce::Colour outline, juce::Colour textColour)
        {
            const auto f = font (type::caption, Weight::medium);
            const auto w = juce::GlyphArrangement::getStringWidthInt (f, text) + 18;
            const auto box = row.removeFromLeft (w).toFloat().reduced (0.0f, 2.0f);
            g.setColour (outline);
            g.drawRoundedRectangle (box.reduced (0.5f), box.getHeight() * 0.5f, 1.0f);
            g.setColour (textColour);
            g.setFont (f);
            g.drawText (text, box.toNearestInt(), juce::Justification::centred, true);
            row.removeFromLeft (space::sm);
            return w;
        }

        void sectionLabel (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& text)
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (text.toUpperCase(), r, juce::Justification::centredLeft, true);
        }
    }

    ChainsView::ChainsView (Studio& s) : studio (s), panel (s)
    {
        factoryToggle.setClickingTogglesState (false);
        factoryToggle.setTooltip ("On: new channels get the new factory chains, groups and returns. Off: they work as before. Songs made before this keep their earlier chains");
        factoryToggle.onClick = [this]
        {
            closeSwitchPanel();
            studio.setFactoryRouting (! studio.factoryRoutingOn());
            if (onFactoryRoutingChanged)
                onFactoryRoutingChanged (studio.factoryRoutingOn());
            pickedIndex = std::clamp (pickedIndex, 0, std::max (0, static_cast<int> (studio.signalChains().chains.size()) - 1));
            firstRow = 0;
            refresh();
        };
        switchButton.setTooltip ("Compare and change the selected channel's factory preset, version and routing");
        switchButton.onClick = [this] { openSwitchPanel(); };
        panel.onClose = [this] { closeSwitchPanel(); };
        panel.onApplied = [this] (int c) { if (onSelectChannel) onSelectChannel (c); };
        autoToggle.setClickingTogglesState (false);
        autoToggle.setTooltip ("On: an imported audio file, a new instrument or an imported MIDI file gets its role's chain and default bus");
        autoToggle.onClick = [this]
        {
            studio.setAutoChains (! studio.autoChainsOn());
            if (onAutoChainsChanged)
                onAutoChainsChanged (studio.autoChainsOn());
            refresh();
        };
        setUpButton.setTooltip ("Every channel with a role and nothing of its own yet gets its chain and default bus (one undo step)");
        setUpButton.onClick = [this] { studio.setUpSignalChains(); };
        busesOnlyButton.setTooltip ("Route untouched channels to the default buses without loading effects");
        busesOnlyButton.onClick = [this]
        {
            ch::Options o;
            o.loadChains = false;
            studio.setUpSignalChains (o);
        };
        editButton.setTooltip ("Opens the folder with your copy of signal_chains.json (made from the built-in file the first time)");
        editButton.onClick = [this]
        {
            const auto file = signalChains::ensureUserFile (studio.signalChainsFolder());
            file.revealToUser();
            studio.setMessage ("Your copy: " + file.getFullPathName() + ". Edit it, then press Reload.");
        };
        reloadButton.setTooltip ("Reads your signal chains file again");
        reloadButton.onClick = [this]
        {
            studio.reloadSignalChains();
            pickedIndex = std::clamp (pickedIndex, 0, std::max (0, static_cast<int> (studio.signalChains().chains.size()) - 1));
            refresh();
        };
        thisChannelButton.setTooltip ("Loads the chain and bus on the selected channel (only while it has no effects, sends or bus of its own)");
        thisChannelButton.onClick = [this]
        {
            const auto c = currentChannel ? currentChannel() : -1;
            auto before = studio.project();
            const auto report = studio.applySignalChains ({ c });
            if (report.changedSomething())
                studio.checkpointFrom (std::move (before));
        };
        addStepButton.setTooltip ("Adds a built-in effect at the end of this chain (saved in your signal chains file)");
        addStepButton.onClick = [this] { showAddMenu(); };
        takeButton.setTooltip ("Makes this chain the selected channel's built-in effects, in order, with their settings");
        takeButton.onClick = [this]
        {
            const auto c = currentChannel ? currentChannel() : -1;
            const auto* chain = picked();
            if (chain == nullptr)
                return;
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Take the chain from this channel",
                "Replace the " + roleName (chain->role) + " chain's inserts with this channel's built-in effects? Bus, pan and sends stay.",
                "Replace", "Cancel", nullptr,
                juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<ChainsView> (this), c] (int ok)
                {
                    if (ok == 1 && safe != nullptr)
                        safe->studio.setMessage (safe->takeFromChannel (c));
                }));
        };
        for (auto* b : { static_cast<juce::Component*> (&addStepButton), static_cast<juce::Component*> (&takeButton),
                         static_cast<juce::Component*> (&autoToggle), static_cast<juce::Component*> (&setUpButton),
                         static_cast<juce::Component*> (&busesOnlyButton), static_cast<juce::Component*> (&editButton),
                         static_cast<juce::Component*> (&reloadButton), static_cast<juce::Component*> (&thisChannelButton),
                         static_cast<juce::Component*> (&factoryToggle), static_cast<juce::Component*> (&switchButton) })
            addAndMakeVisible (b);
        addChildComponent (panel);
        studio.addListener (this);
        refresh();
    }

    ChainsView::~ChainsView() { studio.removeListener (this); }

    void ChainsView::projectChanged() { if (isShowing()) refresh(); }
    void ChainsView::selectionChanged() { if (isShowing()) refresh(); }

    void ChainsView::openSwitchPanel()
    {
        const auto c = currentChannel ? currentChannel() : -1;
        if (! ChainSwitchPanel::worksOn (studio.project(), c))
            return;
        panel.setBounds (getLocalBounds().withTrimmedLeft (listWidth));
        panel.open (c);
        panel.setVisible (true);
        panel.toFront (false);
        if (panel.isShowing())
            panel.grabKeyboardFocus();
    }

    void ChainsView::closeSwitchPanel()
    {
        if (! panel.isVisible())
            return;
        panel.setVisible (false);
        refresh();
        if (switchButton.isShowing())
            switchButton.grabKeyboardFocus();
    }
    void ChainsView::visibilityChanged() { if (isVisible()) refresh(); }

    void ChainsView::refresh()
    {
        autoToggle.setToggleState (studio.autoChainsOn(), juce::dontSendNotification);
        const auto c = currentChannel ? currentChannel() : -1;
        const bool factory = studio.factoryRoutingOn();
        factoryToggle.setToggleState (factory, juce::dontSendNotification);
        switchButton.setVisible (factory);
        switchButton.setEnabled (ChainSwitchPanel::worksOn (studio.project(), c));
        if (panel.isVisible() && (! factory || c != panel.channel()))
            panel.setVisible (false);   // it was about another channel
        thisChannelButton.setEnabled (studio.factoryRoutingHere() ? ch::takesFactoryChain (studio.project(), c) : ch::untouched (studio.project(), c));
        addStepButton.setVisible (picked() != nullptr);
        takeButton.setVisible (picked() != nullptr);
        takeButton.setEnabled (c > 0 && c < static_cast<int> (studio.project().mixer.size())
                               && ! studio.project().mixer[static_cast<size_t> (c)].effects.empty());
        resized();
        repaint();
    }

    void ChainsView::showRole (const std::string& roleId)
    {
        const auto& chains = studio.signalChains().chains;
        for (size_t i = 0; i < chains.size(); ++i)
            if (chains[i].role == roleId)
                pickedIndex = static_cast<int> (i);
        const auto rowsShown = std::max (1, listArea().getHeight() / rowHeight);
        if (pickedIndex < firstRow || pickedIndex >= firstRow + rowsShown)
            firstRow = std::max (0, pickedIndex - rowsShown / 2);
        repaint();
    }

    const ch::Chain* ChainsView::picked() const
    {
        const auto& chains = studio.signalChains().chains;
        return pickedIndex >= 0 && pickedIndex < static_cast<int> (chains.size()) ? &chains[static_cast<size_t> (pickedIndex)] : nullptr;
    }

    juce::Rectangle<int> ChainsView::listArea() const
    {
        // Under the heading, above the Edit file and Reload buttons.
        return getLocalBounds().removeFromLeft (listWidth).reduced (space::md).withTrimmedTop (44)
                               .withTrimmedBottom (size::controlHeight + space::sm);
    }

    void ChainsView::resized()
    {
        auto r = getLocalBounds().withTrimmedLeft (listWidth).reduced (space::md);
        panel.setBounds (getLocalBounds().withTrimmedLeft (listWidth));
        // The chain on top, then the buses card and the channel card side by side at the bottom.
        auto bottom = r.removeFromBottom (juce::jmin (150, r.getHeight() / 2));
        channelCard = bottom.removeFromRight (juce::jmin (380, bottom.getWidth() / 2));
        bottom.removeFromRight (space::md);
        busesCard = bottom;

        factoryToggle.setBounds (busesCard.reduced (space::md).removeFromTop (24).removeFromRight (juce::jmin (180, busesCard.getWidth() / 2)));
        auto buttons = busesCard.reduced (space::md).removeFromBottom (size::controlHeight);
        autoToggle.setBounds (buttons.removeFromLeft (160));
        buttons.removeFromLeft (space::sm);
        setUpButton.setBounds (buttons.removeFromLeft (150));
        buttons.removeFromLeft (space::xs);
        busesOnlyButton.setBounds (buttons.removeFromLeft (92));
        auto fileRow = getLocalBounds().removeFromLeft (listWidth).reduced (space::md).removeFromBottom (size::controlHeight);
        reloadButton.setBounds (fileRow.removeFromRight (80));
        fileRow.removeFromRight (space::xs);
        editButton.setBounds (fileRow);
        auto channelRow = channelCard.reduced (space::md).removeFromBottom (size::controlHeight);
        thisChannelButton.setBounds (channelRow.removeFromLeft (juce::jmin (170, (channelRow.getWidth() - space::sm) / 2)));
        channelRow.removeFromLeft (space::sm);
        switchButton.setBounds (channelRow.removeFromLeft (170));

        // On the "Inserts, in order" line, at the right.
        auto main = getLocalBounds().withTrimmedLeft (listWidth).reduced (space::md);
        auto insertsRow = main.withTrimmedTop (size::controlHeight + space::md).removeFromTop (16).withSizeKeepingCentre (main.getWidth(), 24);
        takeButton.setBounds (insertsRow.removeFromRight (170));
        insertsRow.removeFromRight (space::sm);
        addStepButton.setBounds (insertsRow.removeFromRight (110));
    }

    juce::String ChainsView::editPicked (const std::function<bool (ch::Chain&)>& fn, const juce::String& done)
    {
        const auto* chain = picked();
        if (chain == nullptr)
            return "Pick a chain first.";
        const auto role = chain->role;
        auto set = studio.signalChains();
        ch::Chain* target = nullptr;
        for (auto& c : set.chains)
            if (c.role == role)
                target = &c;
        if (target == nullptr || ! fn (*target))
            return {};
        // With factory routing on, the set is the factory's with the user's chains over it. Only the
        // chain that was edited belongs in the user's file.
        const auto saved = studio.factoryRoutingHere() ? signalChains::saveUserChain (studio.signalChainsFolder(), *target, set)
                                                     : signalChains::saveUserFile (studio.signalChainsFolder(), set);
        if (saved.failed())
            return saved.getErrorMessage();
        studio.reloadSignalChains();
        showRole (role);
        refresh();
        return done + ". Saved in your signal chains file.";
    }

    juce::String ChainsView::addStep (const std::string& effectId)
    {
        const auto type = dsp::effectTypeFromString (effectId);
        if (! type)
            return {};
        return editPicked ([&] (ch::Chain& c)
        {
            if (static_cast<int> (c.inserts.size()) >= model::MixerChannel::maxEffects)
                return false;
            ch::Step step;
            step.effect = effectId;
            step.label = dsp::displayName (*type);
            c.inserts.push_back (std::move (step));
            return true;
        }, "Added " + juce::String (dsp::displayName (*type)));
    }

    juce::String ChainsView::moveStep (int index, int delta)
    {
        return editPicked ([&] (ch::Chain& c)
        {
            const auto to = index + delta;
            if (index < 0 || to < 0 || index >= static_cast<int> (c.inserts.size()) || to >= static_cast<int> (c.inserts.size()))
                return false;
            std::swap (c.inserts[static_cast<size_t> (index)], c.inserts[static_cast<size_t> (to)]);
            return true;
        }, "Moved the insert");
    }

    juce::String ChainsView::toggleStep (int index)
    {
        bool nowOff = false;
        const auto line = editPicked ([&] (ch::Chain& c)
        {
            if (index < 0 || index >= static_cast<int> (c.inserts.size()))
                return false;
            auto& step = c.inserts[static_cast<size_t> (index)];
            step.bypassed = ! step.bypassed;
            nowOff = step.bypassed;
            return true;
        }, "Switched the insert");
        return line.isEmpty() ? line : (nowOff ? "The insert now loads switched off" : "The insert now loads switched on") + line.fromFirstOccurrenceOf (".", true, false);
    }

    juce::String ChainsView::removeStep (int index)
    {
        return editPicked ([&] (ch::Chain& c)
        {
            if (index < 0 || index >= static_cast<int> (c.inserts.size()))
                return false;
            c.inserts.erase (c.inserts.begin() + index);
            return true;
        }, "Removed the insert");
    }

    juce::String ChainsView::takeFromChannel (int channel)
    {
        int plugins = 0;
        auto steps = ch::stepsFrom (studio.project(), channel, &plugins);
        if (steps.empty())
            return plugins > 0 ? juce::String ("This channel has only plugin effects, which a chain file cannot hold.")
                               : juce::String ("This channel has no effects to take.");
        if (static_cast<int> (steps.size()) > model::MixerChannel::maxEffects)
            steps.resize (static_cast<size_t> (model::MixerChannel::maxEffects));
        for (auto& step : steps)
            if (const auto type = dsp::effectTypeFromString (step.effect))
            {
                step.label = dsp::displayName (*type);
                // Keep only what the file can read back: known settings inside their range.
                std::map<std::string, float> kept;
                for (const auto& spec : dsp::paramSpecs (*type))
                    if (const auto it = step.params.find (spec.id); it != step.params.end() && std::isfinite (it->second))
                        kept[spec.id] = std::clamp (it->second, spec.min, spec.max);
                step.params = std::move (kept);
            }
        const auto count = static_cast<int> (steps.size());
        auto line = editPicked ([&] (ch::Chain& c) { c.inserts = steps; return true; },
                                "The chain is now this channel's " + juce::String (count) + (count == 1 ? " effect" : " effects"));
        if (plugins > 0 && line.isNotEmpty())
            line << " " << plugins << (plugins == 1 ? " plugin was" : " plugins were") << " left out.";
        return line;
    }

    void ChainsView::showAddMenu()
    {
        juce::PopupMenu m;
        for (const auto t : dsp::allEffectTypes)
            m.addItem (dsp::displayName (t), [this, t] { studio.setMessage (addStep (dsp::toString (t))); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addStepButton));
    }

    void ChainsView::showStepMenu (int index)
    {
        const auto* chain = picked();
        if (chain == nullptr || index < 0 || index >= static_cast<int> (chain->inserts.size()))
            return;
        const auto count = static_cast<int> (chain->inserts.size());
        const auto off = chain->inserts[static_cast<size_t> (index)].bypassed;
        juce::PopupMenu m;
        m.addItem ("Move earlier", index > 0, false, [this, index] { studio.setMessage (moveStep (index, -1)); });
        m.addItem ("Move later", index < count - 1, false, [this, index] { studio.setMessage (moveStep (index, 1)); });
        m.addItem (off ? "Load switched on" : "Load switched off (until you need it)", [this, index] { studio.setMessage (toggleStep (index)); });
        m.addSeparator();
        m.addItem ("Remove from the chain", [this, index] { studio.setMessage (removeStep (index)); });
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    void ChainsView::mouseDown (const juce::MouseEvent& e)
    {
        for (size_t i = 0; i < insertCards.size(); ++i)
            if (insertCards[i].contains (e.getPosition()))
            {
                showStepMenu (static_cast<int> (i));
                return;
            }
        const auto list = listArea();
        if (! list.contains (e.getPosition()))
            return;
        const auto row = firstRow + (e.y - list.getY()) / rowHeight;
        if (row >= 0 && row < static_cast<int> (studio.signalChains().chains.size()))
        {
            pickedIndex = row;
            refresh();
        }
    }

    void ChainsView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        if (! listArea().contains (e.getPosition()) || wheel.deltaY == 0.0f)
            return;
        const auto rowsShown = listArea().getHeight() / rowHeight;
        const auto maxFirst = std::max (0, static_cast<int> (studio.signalChains().chains.size()) - rowsShown);
        firstRow = std::clamp (firstRow + (wheel.deltaY > 0.0f ? -1 : 1), 0, maxFirst);
        repaint();
    }

    void ChainsView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        auto side = getLocalBounds().removeFromLeft (listWidth);
        g.setColour (colour::panel);
        g.fillRect (side);
        g.setColour (colour::hairline);
        g.fillRect (side.removeFromRight (1));
        paintList (g, getLocalBounds().removeFromLeft (listWidth).reduced (space::md));
        auto main = getLocalBounds().withTrimmedLeft (listWidth).reduced (space::md);
        main.removeFromBottom (juce::jmin (150, main.getHeight() / 2) + space::md);
        paintChain (g, main);
        paintBuses (g, busesCard);
        paintChannel (g, channelCard);
    }

    void ChainsView::paintList (juce::Graphics& g, juce::Rectangle<int> r)
    {
        sectionLabel (g, r.removeFromTop (16), "Signal chains");
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawFittedText ("Starting chains for new channels, by role.", r.removeFromTop (28), juce::Justification::topLeft, 2);
        const auto list = listArea();
        const auto& chains = studio.signalChains().chains;
        if (chains.empty())
        {
            g.setColour (colour::textFaint);
            g.drawFittedText ("No chains loaded. Press Reload, or Edit file to make your copy.", list.withHeight (60), juce::Justification::topLeft, 3);
            return;
        }
        g.saveState();
        g.reduceClipRegion (list);
        for (size_t i = 0; i < chains.size(); ++i)
        {
            const auto row = juce::Rectangle<int> (list.getX(), list.getY() + (static_cast<int> (i) - firstRow) * rowHeight, list.getWidth(), rowHeight - 2);
            const bool on = static_cast<int> (i) == pickedIndex;
            if (on)
            {
                g.setColour (colour::accentSoft);
                g.fillRoundedRectangle (row.toFloat(), size::radiusSmall);
                g.setColour (colour::accent);
                g.drawRoundedRectangle (row.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            }
            g.setColour (on ? colour::text : colour::textDim);
            g.setFont (font (type::label, on ? Weight::medium : Weight::regular));
            auto text = row.reduced (space::sm, 0);
            {
                // The role's instrument icon (ADR-0097); a gap keeps the names in line when there is none.
                const auto role = model::roles::fromId (chains[i].role);
                ui::drawInstrumentIcon (g, model::icons::forRole (role ? *role : model::roles::Role::none),
                                        text.removeFromLeft (16).toFloat().withSizeKeepingCentre (16.0f, 16.0f));
                text.removeFromLeft (space::xs + 2);
            }
            g.drawText (roleName (chains[i].role), text, juce::Justification::centredLeft, true);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText (juce::String (chains[i].inserts.size()), row.reduced (space::sm, 0), juce::Justification::centredRight);
        }
        g.restoreState();
    }

    void ChainsView::paintChain (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto* chain = picked();
        insertCards.clear();
        if (chain == nullptr)
            return;
        const auto& set = studio.signalChains();
        auto title = r.removeFromTop (size::controlHeight);
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        const auto name = roleName (chain->role);
        const auto nameWidth = juce::GlyphArrangement::getStringWidthInt (font (type::title, Weight::semibold), name) + space::md;
        g.drawText (name, title.removeFromLeft (nameWidth), juce::Justification::centredLeft);
        chip (g, title, "To " + busName (set, *chain), colour::accent, colour::accent);
        chip (g, title, "Pan " + panText (chain->pan) + (chain->mono ? ", mono" : ", stereo"), colour::line, colour::textDim);
        chip (g, title, "Audio clips set to " + juce::String (juce::roundToInt (chain->trimTargetDb)) + " dBFS average", colour::line, colour::textDim);

        r.removeFromTop (space::md);
        sectionLabel (g, r.removeFromTop (16), "Inserts, in order. Click one to move, switch or remove it");
        r.removeFromTop (space::xs);
        const auto gap = space::sm;
        const auto count = static_cast<int> (chain->inserts.size());
        // Long chains (ADR-0103 pairs make up to seven inserts) fit by narrower, then shorter cards,
        // keeping room for the sends row below.
        const auto room = r.getHeight() - (space::sm + 16 + 24);
        auto perRow = std::max (1, std::min (count, (r.getWidth() + gap) / (170 + gap)));
        auto rows = count > 0 ? (count + perRow - 1) / perRow : 0;
        if (rows > 1 && rows * (84 + gap) > room)
        {
            perRow = std::max (1, std::min (count, (r.getWidth() + gap) / (124 + gap)));
            rows = (count + perRow - 1) / perRow;
        }
        const auto cardHeight = rows > 0 ? juce::jlimit (56, 84, (room - rows * gap) / rows) : 84;
        const auto cardWidth = count > 0 ? (r.getWidth() - (perRow - 1) * gap) / perRow : 0;
        if (count == 0)
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText ("No inserts. Add an effect, or take them from a channel you set up by hand.", r.removeFromTop (24), juce::Justification::centredLeft);
        }
        for (int i = 0; i < count; ++i)
        {
            const auto& step = chain->inserts[static_cast<size_t> (i)];
            const auto card = juce::Rectangle<int> (r.getX() + (i % perRow) * (cardWidth + gap), r.getY() + (i / perRow) * (cardHeight + gap), cardWidth, cardHeight);
            insertCards.push_back (card);
            drawCard (g, card.toFloat(), colour::line, size::radius);
            auto inner = card.reduced (space::md, space::sm);
            const auto type = dsp::effectTypeFromString (step.effect);
            const auto* retired = model::retiredNativeEffectDisplayName (step.effect);
            g.setColour (retired != nullptr ? colour::warning : step.bypassed ? colour::textFaint : colour::accent);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (juce::String (i + 1) + "  " + (step.label.empty() ? juce::String ("Step") : utf8 (step.label)).toUpperCase(), inner.removeFromTop (16), juce::Justification::centredLeft, true);
            g.setColour ((retired != nullptr || step.bypassed) ? colour::textDim : colour::text);
            g.setFont (font (type::body, Weight::medium));
            const juce::String effectLabel = type ? juce::String (dsp::displayName (*type))
                                           : retired != nullptr ? juce::String (retired)
                                                                : juce::String (step.effect.c_str());
            g.drawText (effectLabel + (step.bypassed ? " (off until you need it)" : ""),
                        inner.removeFromTop (20), juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            const auto compact = cardHeight < 84;
            g.drawFittedText (summary (step), inner.removeFromTop (compact ? 14 : 28), juce::Justification::topLeft, compact ? 1 : 2);
            g.setColour (colour::textFaint);
            if (! compact || ! step.plugin.empty())
                g.drawText (step.plugin.empty() ? juce::String ("Built-in") : "Uses " + utf8 (step.plugin) + " when installed", inner, juce::Justification::bottomLeft, true);
        }
        r.removeFromTop (rows * (cardHeight + gap) + space::sm);

        sectionLabel (g, r.removeFromTop (16), "Sends");
        auto sends = r.removeFromTop (24);
        if (chain->sends.empty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText ("None", sends, juce::Justification::centredLeft);
        }
        for (const auto& s : chain->sends)
        {
            // A return (ADR-0103) is made when first needed, so it never asks to be made first.
            const auto* ret = set.returnSpec (s.returnId);
            const auto name = ret != nullptr ? ret->name : s.bus;
            bool exists = ret != nullptr;
            for (const auto& m : studio.project().mixer)
                exists = exists || m.name == s.bus;
            const auto level = s.isThrow ? juce::String ("throw") : juce::String (s.levelDb, 0) + " dB";
            chip (g, sends, utf8 (name) + "  " + level + (s.preFader ? " pre" : "") + (exists ? "" : "  (make this bus first)"),
                  exists ? colour::lineStrong : colour::line, exists ? colour::text : colour::textFaint);
        }
    }

    void ChainsView::paintBuses (juce::Graphics& g, juce::Rectangle<int> card)
    {
        drawCard (g, card.toFloat(), colour::line, size::radius);
        auto r = card.reduced (space::md);
        const bool factory = studio.factoryRoutingHere();
        sectionLabel (g, r.removeFromTop (16).withTrimmedRight (factoryToggle.getWidth()), factory ? "Factory groups" : "Default buses for new parts");
        r.removeFromTop (factoryToggle.getHeight() - 16 + space::xs);   // the chips start below the switch
        const auto& song = studio.project();
        auto chips = r.removeFromTop (26);
        int notYet = 0;
        for (const auto& bus : studio.signalChains().buses)
        {
            if (factory)
            {
                // Seventeen groups do not fit, so only the ones this song has.
                const auto made = ch::factoryChannel (song, "bus." + bus.id);
                if (made < 0)
                    ++notYet;
                else if (chips.getWidth() > 90)
                    chip (g, chips, utf8 (song.mixer[static_cast<size_t> (made)].name), colour::accent, colour::text);
                continue;
            }
            int index = -1, feeding = 0;
            for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
                if (song.mixer[static_cast<size_t> (c)].name == bus.name)
                    index = c;
            if (index > 0)
                for (const auto& m : song.mixer)
                    feeding += m.output == index ? 1 : 0;
            chip (g, chips, utf8 (bus.name) + (index > 0 ? "  " + juce::String (feeding) : juce::String ("  (not yet)")),
                  index > 0 ? colour::accent : colour::line, index > 0 ? colour::text : colour::textFaint);
        }
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        if (factory)
        {
            g.drawFittedText (juce::String (notYet) + " more groups are made when a channel first needs one. Channels with effects are never "
                              "changed unless you ask with Change its chain. An output or sends you set stay as they are.",
                              r.removeFromTop (44), juce::Justification::topLeft, 3);
            return;
        }
        if (studio.factoryRoutingOn())
        {
            g.drawFittedText ("This song was made with the earlier chains and buses, so new channels here get those. Change its chain loads a "
                              "factory chain on one channel. New songs get the factory groups.",
                              r.removeFromTop (44), juce::Justification::topLeft, 3);
            return;
        }
        g.drawFittedText ("Drums takes kick, snare, clap, toms, hi-hats, ride, cymbals, percussion and room mics. Other audio parts go to "
                          "Instruments (audio), other MIDI parts to Instruments (MIDI). Channels with effects, sends or a bus of their own are never changed.",
                          r.removeFromTop (44), juce::Justification::topLeft, 3);
    }

    void ChainsView::paintChannel (juce::Graphics& g, juce::Rectangle<int> card)
    {
        drawCard (g, card.toFloat(), colour::line, size::radius);
        auto r = card.reduced (space::md);
        sectionLabel (g, r.removeFromTop (16), "The selected channel");
        r.removeFromTop (space::xs);
        const auto& song = studio.project();
        const auto c = currentChannel ? currentChannel() : -1;
        if (c <= 0 || c >= static_cast<int> (song.mixer.size()))
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText ("Pick a channel in the mixer.", r.removeFromTop (20), juce::Justification::centredLeft);
            return;
        }
        const auto role = model::roles::channelRole (song, c);
        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::medium));
        g.drawText (utf8 (song.mixer[static_cast<size_t> (c)].name), r.removeFromTop (20), juce::Justification::centredLeft, true);
        juce::String how;
        if (role.role == model::roles::Role::none)
            how = "No role found from its name, instrument or tracks. Pick one in the mixer's Role menu.";
        else
        {
            how = juce::String (model::roles::info (role.role).name) + (role.guessed ? " (from its name, instrument or tracks)" : " (set by you)") + ". ";
            const auto* chain = studio.signalChains().chainForRole (role.role);
            if (chain == nullptr)
                how << "No chain for this role.";
            else if (studio.factoryRoutingOn() && ! song.mixer[static_cast<size_t> (c)].factoryChain.empty())
                how << "It has a factory chain. Change its chain compares other presets and versions.";
            else if (studio.factoryRoutingHere() ? ch::takesFactoryChain (song, c) : ch::untouched (song, c))
                how << "It gets the " << roleName (chain->role) << " chain: " << juce::String (chain->inserts.size()) << " effects, to " << busName (studio.signalChains(), *chain) << ".";
            else
                how << "It has effects, sends or a bus of its own, so chains leave it alone.";
        }
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawFittedText (how, r.removeFromTop (44), juce::Justification::topLeft, 3);
    }
}
