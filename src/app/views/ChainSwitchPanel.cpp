#include "ChainSwitchPanel.h"

#include "../SignalChainFile.h"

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
        juce::String text8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        juce::String roleText (const std::string& id)
        {
            const auto role = model::roles::fromId (id);
            return role ? juce::String (model::roles::info (*role).name) : text8 (id);
        }

        juce::String chainText (const ch::Chain& c) { return roleText (c.role) + (c.name.empty() ? juce::String() : ": " + text8 (c.name)); }

        juce::String effectText (const model::Effect& e)
        {
            if (const auto type = dsp::effectTypeFromString (e.type))
                return dsp::displayName (*type);
            return e.pluginPath.empty() ? text8 (e.type) : juce::File (text8 (e.pluginPath)).getFileNameWithoutExtension();
        }

        juce::String levelText (float level)
        {
            return level <= 0.0f ? juce::String ("silent") : juce::String (20.0 * std::log10 (static_cast<double> (level)), 1) + " dB";
        }

        juce::String panText (float pan)
        {
            return std::abs (pan) < 0.005f ? juce::String ("centre")
                                           : juce::String (juce::roundToInt (std::abs (pan) * 100.0f)) + (pan < 0.0f ? "% left" : "% right");
        }

        /** Why a source the approved list mentions cannot be picked. Empty when none applies. */
        juce::String notAvailable (const std::string& roleId)
        {
            for (const auto* drum : { "kick", "snare", "toms", "hiHat", "openHat", "ride", "cymbals", "room", "drumBus" })
                if (roleId == drum)
                    return "Separate microphones: not available, the drum instruments have no separate outputs";
            for (const auto* guitar : { "acousticGuitar", "classicalNylon", "dreadnoughtSteel", "auditoriumGuitar", "concertGuitar", "parlorGuitar" })
                if (roleId == guitar)
                    return "Guitar body or pickup: not available, the instruments have no such choice";
            return {};
        }
    }

    class ChainSwitchPanel::Body final : public juce::Component
    {
    public:
        explicit Body (const ChainSwitchPanel& p) : panel (p) {}

        int layout (int width)
        {
            const auto columns = std::max (panel.before.size(), panel.after.size());
            split = width >= 460;
            const auto rows = (split ? columns : panel.before.size() + panel.after.size() + 1);
            int h = static_cast<int> (rows) * rowHeight + space::md;
            for (const auto& line : panel.notes)
                h += heightOf (line, width) + space::xs;
            return h + space::sm;
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            const auto column = [&g] (juce::Rectangle<int> area, const std::vector<Line>& lines)
            {
                for (const auto& line : lines)
                    draw (g, area.removeFromTop (rowHeight), line, 1);
            };
            if (split)
            {
                const auto rows = static_cast<int> (std::max (panel.before.size(), panel.after.size()));
                auto top = r.removeFromTop (rows * rowHeight + space::md);
                column (top.removeFromLeft ((top.getWidth() - space::lg) / 2), panel.before);
                top.removeFromLeft (space::lg);
                column (top, panel.after);
            }
            else
            {
                column (r.removeFromTop (static_cast<int> (panel.before.size() + 1) * rowHeight), panel.before);
                column (r.removeFromTop (static_cast<int> (panel.after.size()) * rowHeight + space::md), panel.after);
            }
            for (const auto& line : panel.notes)
            {
                draw (g, r.removeFromTop (heightOf (line, getWidth())), line, 12);
                r.removeFromTop (space::xs);
            }
        }

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::staticText);
        }

    private:
        static juce::Font fontOf (const Line& line)
        {
            return line.style == 1 ? font (type::caption, Weight::semibold) : font (type::label, line.style == 3 ? Weight::medium : Weight::regular);
        }

        static int heightOf (const Line& line, int width)
        {
            juce::AttributedString s;
            s.append (line.text, fontOf (line));
            juce::TextLayout layout;
            layout.createLayout (s, static_cast<float> (std::max (60, width - space::sm)));
            return std::max (rowHeight, static_cast<int> (std::ceil (layout.getHeight())) + 4);
        }

        static void draw (juce::Graphics& g, juce::Rectangle<int> r, const Line& line, int maxLines)
        {
            // A changed line also carries a mark, so the colour is never the only cue.
            if (line.style == 3)
            {
                g.setColour (colour::accent);
                g.fillRect (r.withWidth (2).reduced (0, 3));
            }
            g.setColour (line.style == 1 || line.style == 2 ? colour::textDim : colour::text);
            g.setFont (fontOf (line));
            const auto area = r.withTrimmedLeft (space::sm);
            if (maxLines == 1) g.drawText (line.text, area, juce::Justification::centredLeft, true);
            else               g.drawFittedText (line.text, area, juce::Justification::topLeft, maxLines, 1.0f);
        }

        const ChainSwitchPanel& panel;
        bool split = true;
        static constexpr int rowHeight = 20;
    };

    ChainSwitchPanel::ChainSwitchPanel (Studio& s)
        : studio (s),
          partSwitch ({ { "Both", {}, "Changes the effects and sends, and the group the channel feeds" },
                        { "Chain only", {}, "Changes the effects and sends, and leaves the output alone" },
                        { "Routing only", {}, "Changes only the group the channel feeds" } }),
          body (std::make_unique<Body> (*this))
    {
        setTitle ("Change the chain");
        setWantsKeyboardFocus (true);
        setFocusContainerType (FocusContainerType::keyboardFocusContainer);
        const auto label = [this] (juce::Label& l, const juce::String& text, juce::Component& forBox)
        {
            l.setText (text, juce::dontSendNotification);
            l.setFont (font (type::caption));
            l.setBorderSize ({});
            forBox.setTitle (text);
            addAndMakeVisible (l);
            addAndMakeVisible (forBox);
        };
        label (presetLabel, "Factory preset", presetBox);
        label (versionLabel, "Version", versionBox);
        label (choiceLabel, "Which one", choiceBox);
        label (partLabel, "Change", partSwitch);
        partSwitch.setAccentSelected (true);
        partSwitch.setWantsKeyboardFocus (true);
        for (size_t i = 0; i < keyBoxes.size(); ++i)
        {
            label (keyLabels[i], "Key", keyBoxes[i]);
            keyBoxes[i].onChange = [this, i]
            {
                if (i < keyRoles.size())
                    chooseKey (keyRoles[i], keyBoxes[i].getSelectedId() - 1);
            };
        }
        presetBox.onChange = [this]
        {
            if (const auto id = presetBox.getSelectedId(); id > 0 && id <= static_cast<int> (presetIds.size()))
                choose (presetIds[static_cast<size_t> (id - 1)]);
        };
        versionBox.onChange = [this]
        {
            const auto* list = variants();
            const auto id = versionBox.getSelectedId();
            if (list != nullptr && id >= 1 && id <= static_cast<int> (list->size()) + 1)
                choose (chainId, id == 1 ? std::string() : (*list)[static_cast<size_t> (id - 2)].id);
        };
        choiceBox.onChange = [this]
        {
            if (const auto* list = variants())
                for (const auto& v : *list)
                    if (v.id == variantId && choiceBox.getSelectedId() > 0)
                        choose (chainId, variantId, v.choices[static_cast<size_t> (choiceBox.getSelectedId() - 1)].id);
        };
        partSwitch.onChange = [this] (int i) { setPart (static_cast<Part> (i)); };
        view.setViewedComponent (body.get(), false);
        view.setScrollBarsShown (true, false);
        addAndMakeVisible (view);
        applyButton.onClick = [this] { doApply(); };
        cancelButton.onClick = [this] { close(); };
        addAndMakeVisible (applyButton);
        addAndMakeVisible (cancelButton);
        lookAndFeelChanged();
        studio.addListener (this);
    }

    void ChainSwitchPanel::lookAndFeelChanged()
    {
        for (auto* l : { &presetLabel, &versionLabel, &choiceLabel, &partLabel })
            l->setColour (juce::Label::textColourId, colour::textDim);
        for (auto& l : keyLabels)
            l.setColour (juce::Label::textColourId, colour::textDim);
    }

    ChainSwitchPanel::~ChainSwitchPanel() { studio.removeListener (this); }

    bool ChainSwitchPanel::worksOn (const model::Project& p, int c)
    {
        if (c <= 0 || c >= static_cast<int> (p.mixer.size()))
            return false;
        const auto& id = p.mixer[static_cast<size_t> (c)].factoryId;
        if (id.empty())
            return ch::sourceOf (p, c) != ch::Source::none;
        const auto* spec = id.rfind ("return.", 0) == 0 ? signalChains::factory().returnSpec (id.substr (7)) : nullptr;
        return spec != nullptr && ! spec->variants.empty();
    }

    void ChainSwitchPanel::open (int c)
    {
        target = c;
        keys.clear();
        part = both;
        partSwitch.setSelected (both);
        chainId.clear();
        variantId.clear();
        choiceId.clear();
        if (! worksOn (studio.project(), c))
            return;
        // Start at what the channel has, or at the chain its role would get.
        const auto& ref = studio.project().mixer[static_cast<size_t> (c)].factoryChain;
        const auto colon = ref.variantId.find (':');
        variantId = ref.variantId.substr (0, colon);
        choiceId = colon == std::string::npos ? std::string() : ref.variantId.substr (colon + 1);
        if (! isReturn())
        {
            chainId = ref.chainId;
            if (chain() == nullptr)
            {
                const auto* own = signalChains::factory().chainForRole (model::roles::channelRole (studio.project(), c).role);
                chainId = own != nullptr ? own->id : std::string();
                variantId.clear();
                choiceId.clear();
            }
        }
        fillPresets();
        fillVersions();
        refresh();
    }

    bool ChainSwitchPanel::isReturn() const
    {
        const auto& p = studio.project();
        return target > 0 && target < static_cast<int> (p.mixer.size()) && p.mixer[static_cast<size_t> (target)].factoryId.rfind ("return.", 0) == 0;
    }

    const ch::Chain* ChainSwitchPanel::chain() const
    {
        for (const auto& c : signalChains::factory().chains)
            if (! chainId.empty() && c.id == chainId)
                return &c;
        return nullptr;
    }

    const std::vector<ch::Variant>* ChainSwitchPanel::variants() const
    {
        if (isReturn())
        {
            const auto* spec = signalChains::factory().returnSpec (studio.project().mixer[static_cast<size_t> (target)].factoryId.substr (7));
            return spec != nullptr ? &spec->variants : nullptr;
        }
        const auto* c = chain();
        return c != nullptr ? &c->variants : nullptr;
    }

    ch::Options ChainSwitchPanel::options() const
    {
        ch::Options o;
        o.loadChains = part != routingOnly;
        o.routeToBuses = part != chainOnly;
        for (const auto& [role, c] : keys)
            if (c > 0)
                o.keys[role] = c;
        return o;
    }

    void ChainSwitchPanel::choose (const std::string& chainWanted, const std::string& variant, const std::string& choice)
    {
        chainId = chainWanted;
        variantId = variant;
        choiceId = choice;
        fillPresets();
        fillVersions();
        refresh();
    }

    void ChainSwitchPanel::setPart (Part p)
    {
        part = p;
        partSwitch.setSelected (p);
        refresh();
    }

    void ChainSwitchPanel::chooseKey (const std::string& roleId, int c)
    {
        keys[roleId] = c;
        refresh();
    }

    void ChainSwitchPanel::fillPresets()
    {
        presetBox.clear (juce::dontSendNotification);
        presetIds.clear();
        presetBox.setEnabled (! isReturn());
        if (isReturn())
        {
            presetIds.push_back ({});
            presetBox.addItem (text8 (studio.project().mixer[static_cast<size_t> (target)].name), 1);
            presetBox.setSelectedId (1, juce::dontSendNotification);
            return;
        }
        const auto add = [this] (const std::string& id, const juce::String& name)
        {
            presetIds.push_back (id);
            presetBox.addItem (name, static_cast<int> (presetIds.size()));
            if (id == chainId)
                presetBox.setSelectedId (static_cast<int> (presetIds.size()), juce::dontSendNotification);
        };
        const auto role = model::roles::channelRole (studio.project(), target).role;
        const auto* mine = signalChains::factory().chainForRole (role);
        presetBox.addSectionHeading ("For this role");
        if (mine != nullptr)
            add (mine->id, chainText (*mine));
        const auto& personal = studio.personalChainRoles();
        if (std::find (personal.begin(), personal.end(), std::string (model::roles::info (role).id)) != personal.end())
            add (ownChain, juce::String (model::roles::info (role).name) + ": your own chain");
        presetBox.addSectionHeading ("Other roles");
        for (const auto& c : signalChains::factory().chains)
            if (&c != mine)
                add (c.id, chainText (c));
        presetBox.setTextWhenNothingSelected ("Choose a preset");
    }

    void ChainSwitchPanel::fillVersions()
    {
        versionBox.clear (juce::dontSendNotification);
        choiceBox.clear (juce::dontSendNotification);
        const auto* list = variants();
        versionBox.addItem ("Standard", 1);
        versionBox.setSelectedId (1, juce::dontSendNotification);
        const ch::Variant* picked = nullptr;
        if (list != nullptr)
            for (size_t i = 0; i < list->size(); ++i)
            {
                const auto& v = (*list)[i];
                versionBox.addItem (text8 (v.name), static_cast<int> (i) + 2);
                if (v.id == variantId)
                {
                    picked = &v;
                    versionBox.setSelectedId (static_cast<int> (i) + 2, juce::dontSendNotification);
                }
            }
        if (const auto* c = chain())
            if (const auto why = notAvailable (c->role); why.isNotEmpty())
            {
                versionBox.addSeparator();
                versionBox.addItem (why, 900);
                versionBox.setItemEnabled (900, false);
            }
        const bool choices = picked != nullptr && ! picked->choices.empty();
        choiceBox.setVisible (choices);
        choiceLabel.setVisible (choices);
        choiceBox.setTextWhenNothingSelected ("Choose one");
        if (choices)
            for (size_t i = 0; i < picked->choices.size(); ++i)
            {
                choiceBox.addItem (text8 (picked->choices[i].name), static_cast<int> (i) + 1);
                if (picked->choices[i].id == choiceId)
                    choiceBox.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
            }
    }

    namespace
    {
        /** Where the changed channel is now. */
        int channelAfter (const ch::Report& r, int channel) { return ! r.chained.empty() ? r.chained.back() : ! r.routed.empty() ? r.routed.back() : channel; }
    }

    std::vector<ChainSwitchPanel::Line> ChainSwitchPanel::describe (const model::Project& p, int channel) const
    {
        std::vector<Line> out;
        if (channel < 0 || channel >= static_cast<int> (p.mixer.size()))
            return out;
        const auto& m = p.mixer[static_cast<size_t> (channel)];
        for (size_t i = 0; i < m.effects.size(); ++i)
        {
            const auto& e = m.effects[i];
            auto line = juce::String (static_cast<int> (i) + 1) + "  " + effectText (e);
            if (! e.keyRole.empty())
                line << (e.sidechain > 0 && e.sidechain < static_cast<int> (p.mixer.size())
                             ? ", keyed by " + text8 (p.mixer[static_cast<size_t> (e.sidechain)].name) : ", needs a " + roleText (e.keyRole) + " key");
            out.push_back ({ line + (e.bypassed ? ", off" : ", on") });
        }
        if (m.effects.empty())
            out.push_back ({ "No effects" });
        out.push_back ({ "Pan " + panText (m.pan) + (m.mono ? ", mono" : ", stereo") });
        juce::StringArray path;
        size_t steps = 0;
        for (auto c = m.output; c > 0 && c < static_cast<int> (p.mixer.size()) && ++steps <= p.mixer.size(); c = p.mixer[static_cast<size_t> (c)].output)
            path.add (text8 (p.mixer[static_cast<size_t> (c)].name));
        path.add (m.directOut != 0 ? "a direct output" : "Master");
        out.push_back ({ "Goes to " + path.joinIntoString (" > ") });
        for (const auto& s : m.sends)
            if (s.target >= 0 && s.target < static_cast<int> (p.mixer.size()))
                out.push_back ({ "Sends to " + text8 (p.mixer[static_cast<size_t> (s.target)].name) + ", " + levelText (s.level) });
        if (m.sends.empty())
            out.push_back ({ "No sends" });
        return out;
    }

    void ChainSwitchPanel::refresh()
    {
        const auto& song = studio.project();
        before.clear();
        after.clear();
        notes.clear();
        keyRoles.clear();
        status.clear();
        facts.clear();
        applyButton.setButtonText ("Apply");
        applyButton.setEnabled (false);
        if (! worksOn (song, target))
        {
            status = "Pick a channel that an instrument or a track plays through.";
            resized();
            repaint();
            return;
        }
        const auto role = model::roles::channelRole (song, target);
        juce::StringArray instruments;
        for (const auto& i : song.instruments)
            if (i.mixerChannel == target)
                instruments.add (text8 (i.name));
        if (isReturn())
            facts = "A shared return";
        else
            facts = "Instrument: " + (instruments.isEmpty() ? juce::String (ch::sourceOf (song, target) == ch::Source::audio ? "audio track" : "none") : instruments.joinIntoString (", "))
                  + "     Role: " + (role.role == model::roles::Role::none ? juce::String ("none yet")
                                                                            : juce::String (model::roles::info (role.role).name) + (role.guessed ? " (worked out)" : " (set by you)"));

        const auto* list = variants();
        const ch::Variant* version = nullptr;
        if (list != nullptr)
            for (const auto& v : *list)
                if (v.id == variantId)
                    version = &v;
        if (const auto* c = chain(); c != nullptr && part != routingOnly)
            if (const auto full = version != nullptr ? ch::withVariant (*c, variantId, choiceId) : std::optional<ch::Chain> (*c))
                for (const auto& s : full->inserts)
                    if (! s.keyRole.empty() && std::find (keyRoles.begin(), keyRoles.end(), s.keyRole) == keyRoles.end() && keyRoles.size() < keyBoxes.size())
                        keyRoles.push_back (s.keyRole);
        for (size_t i = 0; i < keyRoles.size(); ++i)
        {
            auto& box = keyBoxes[i];
            const auto name = roleText (keyRoles[i]);
            keyLabels[i].setText (name + " key", juce::dontSendNotification);
            box.setTitle (name + " key");
            box.clear (juce::dontSendNotification);
            const auto found = ch::keyCandidates (song, keyRoles[i]);
            box.addItem (found.empty() ? "No " + name + " channel yet" : juce::String ("Leave it off"), 1);
            for (const auto c : found)
                if (c != target)
                    box.addItem (text8 (song.mixer[static_cast<size_t> (c)].name), c + 1);
            const auto wanted = keys.find (keyRoles[i]);
            box.setSelectedId (wanted == keys.end() || wanted->second <= 0 ? 1 : wanted->second + 1, juce::dontSendNotification);
        }

        before = describe (song, target);
        const auto say = [this] (const juce::String& heading, const std::vector<std::string>& lines)
        {
            if (lines.empty())
                return;
            notes.push_back ({ heading, 1 });
            for (const auto& l : lines)
                notes.push_back ({ text8 (l) });
        };
        std::optional<Studio::SwitchPreview> preview;
        const bool waiting = version != nullptr && ! version->choices.empty() && choiceId.empty();
        if (waiting)
            status = "Choose which " + text8 (version->name) + " first.";
        else if (isReturn())
            preview = studio.previewReturn (song.mixer[static_cast<size_t> (target)].factoryId.substr (7), variantId);
        else if (chainId == ownChain)
            preview = studio.previewOwnChain (target, options());
        else if (chainId.empty())
            status = role.role == model::roles::Role::none ? "This channel has no role yet, so it has no default. Set one in the mixer's Role menu, or choose a preset."
                                                           : "Choose a preset.";
        else
            preview = studio.previewSwitch (target, { chainId, variantId, choiceId }, options());

        if (preview && preview->report.refused)
        {
            status = preview->report.notices.empty() ? juce::String ("This cannot be done here.") : text8 (preview->report.notices.front());
            preview.reset();
        }
        const auto& shown = preview ? preview->after : song;
        const auto place = preview ? channelAfter (preview->report, target) : target;
        after = describe (shown, place);
        for (auto& line : after)
            if (std::none_of (before.begin(), before.end(), [&line] (const Line& b) { return b.text == line.text; }))
                line.style = 3;
        if (preview)
        {
            const auto& r = preview->report;
            const bool asks = ! r.edits.empty() || ! r.automation.empty();
            const bool same = preview->after.mixer == song.mixer;
            status = same ? "This is what the channel has now." : asks ? "Applying replaces the changes of yours listed above." : "Nothing of yours is replaced.";
            applyButton.setEnabled (! same);
            applyButton.setButtonText (asks ? "Replace and apply" : "Apply");
            say ("REPLACES YOUR CHANGES", r.edits);
            say ("REMOVES AUTOMATION", r.automation);
            say ("ALSO CHANGES THESE CHANNELS", r.alsoChanges);
            std::vector<std::string> made;
            for (const auto c : r.busesMade)
                if (c >= 0 && c < static_cast<int> (shown.mixer.size()))
                    made.push_back (shown.mixer[static_cast<size_t> (c)].name);
            if (! made.empty())
            {
                juce::StringArray names;
                for (const auto& n : made)
                    names.add (text8 (n));
                notes.push_back ({ "MAKES THESE CHANNELS", 1 });
                notes.push_back ({ names.joinIntoString (", ") });
            }
            say ("ALSO", r.notices);
        }
        if (version != nullptr && ! version->notes.empty())
            say ("ADVICE, NOT DONE FOR YOU", { version->notes });
        const auto& effects = shown.mixer.at (static_cast<size_t> (place)).effects;
        if (std::any_of (effects.begin(), effects.end(), [] (const model::Effect& e) { return e.type == "mrAutoPitch" && e.bypassed; }))
        {
            status += " Vocal PitchTune is off until you turn it on.";
            notes.push_back ({ "VOCAL PITCHTUNE IS OFF", 1 });
            notes.push_back ({ Studio::pitchTuneHint (studio.songKey().has_value()) });
        }
        before.insert (before.begin(), Line { "NOW", 1 });
        after.insert (after.begin(), Line { "AFTER", 1 });
        body->setTitle (spokenText());
        resized();
        repaint();
        body->repaint();
    }

    juce::String ChainSwitchPanel::spokenText() const
    {
        juce::StringArray all { facts, status };
        for (const auto* lines : { &before, &after, &notes })
            for (const auto& l : *lines)
                all.add (l.text);
        return all.joinIntoString ("\n");
    }

    void ChainSwitchPanel::doApply()
    {
        // The preview is redone after every change to the song, so what was shown is what is agreed to.
        const auto done = isReturn() ? studio.switchReturn (studio.project().mixer[static_cast<size_t> (target)].factoryId.substr (7), variantId, true)
                        : chainId == ownChain ? studio.applyOwnChain (target, options())
                                              : studio.switchChain (target, { chainId, variantId, choiceId }, true, options());
        if (done.refused)
            return;
        target = channelAfter (done, target);
        if (onApplied)
            onApplied (target);
        close();
    }

    void ChainSwitchPanel::close()
    {
        if (onClose)
            onClose();
    }

    bool ChainSwitchPanel::keyPressed (const juce::KeyPress& k)
    {
        if (k != juce::KeyPress::escapeKey)
            return false;
        close();
        return true;
    }

    void ChainSwitchPanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        auto r = getLocalBounds().reduced (space::md);
        auto top = r.removeFromTop (size::controlHeight);
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        const auto& mixer = studio.project().mixer;
        const auto name = target > 0 && target < static_cast<int> (mixer.size()) ? text8 (mixer[static_cast<size_t> (target)].name) : juce::String ("No channel");
        const auto width = std::min (top.getWidth() / 2, juce::GlyphArrangement::getStringWidthInt (font (type::title, Weight::semibold), name) + space::lg);
        g.drawText (name, top.removeFromLeft (width), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (facts, top, juce::Justification::centredLeft, true);

        auto foot = r.removeFromBottom (size::controlHeight);
        foot.removeFromRight (150 + 84 + space::sm * 2);
        g.setColour (colour::text);
        g.drawFittedText (status, foot, juce::Justification::centredLeft, 2, 0.9f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (view.getBounds().expanded (0, space::xs).toFloat(), size::radiusSmall);
    }

    void ChainSwitchPanel::resized()
    {
        auto r = getLocalBounds().reduced (space::md);
        r.removeFromTop (size::controlHeight + space::xs);
        auto foot = r.removeFromBottom (size::controlHeight);
        applyButton.setBounds (foot.removeFromRight (150));
        foot.removeFromRight (space::sm);
        cancelButton.setBounds (foot.removeFromRight (84));
        r.removeFromBottom (space::sm);

        // The menus flow into as many rows as the width needs, and narrow before they take another row.
        partSwitch.setVisible (! isReturn());
        partLabel.setVisible (! isReturn());
        struct Item { juce::Component* label; juce::Component* box; int width, least; };
        std::vector<Item> items { { &presetLabel, &presetBox, 240, 160 }, { &versionLabel, &versionBox, 210, 160 } };
        if (choiceBox.isVisible())
            items.push_back ({ &choiceLabel, &choiceBox, 130, 110 });
        for (size_t i = 0; i < keyBoxes.size(); ++i)
        {
            keyLabels[i].setVisible (i < keyRoles.size());
            keyBoxes[i].setVisible (i < keyRoles.size());
            if (i < keyRoles.size())
                items.push_back ({ &keyLabels[i], &keyBoxes[i], 170, 150 });
        }
        if (! isReturn())
            items.push_back ({ &partLabel, &partSwitch, 270, 270 });
        constexpr int rowHeight = 14 + size::controlHeight + space::xs;
        for (size_t first = 0; first < items.size();)
        {
            size_t end = first;
            int least = 0, wanted = 0;
            while (end < items.size() && (end == first || least + space::sm + items[end].least <= r.getWidth()))
            {
                const int gap = end == first ? 0 : space::sm;
                least += gap + items[end].least;
                wanted += gap + items[end].width;
                ++end;
            }
            const auto row = r.removeFromTop (rowHeight);
            const int spare = std::max (0, row.getWidth() - least), more = std::max (1, wanted - least);
            int x = row.getX();
            for (; first < end; ++first)
            {
                const auto& item = items[first];
                const int w = std::min (row.getWidth(), item.least + std::min (item.width - item.least, (item.width - item.least) * spare / more));
                item.label->setBounds (x, row.getY(), w, 14);
                item.box->setBounds (x, row.getY() + 14, w, size::controlHeight);
                x += w + space::sm;
            }
        }
        r.removeFromTop (space::sm);
        view.setBounds (r);
        const auto width = std::max (0, r.getWidth() - view.getScrollBarThickness());
        body->setSize (width, std::max (body->layout (width), 1));
    }
}
