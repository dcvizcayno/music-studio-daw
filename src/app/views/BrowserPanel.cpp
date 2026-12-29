#include "BrowserPanel.h"
#include "InstrumentBrand.h"
#include "../ItemTips.h"
#include "PatternActions.h"
#include "../ui/InstrumentIcons.h"

#include "InstrumentPicker.h"

#include <ms/dsp/Effects.h>
#include <ms/model/DrumStyles.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/MrInstruments.h>
#include <ms/model/SampleLibrary.h>

#include <map>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int tabsHeight = 36;
        constexpr int searchHeight = 40;
        constexpr int rowHeight = 26;
        constexpr int sectionHeight = 30;
        constexpr int starZone = 22;   // the star at the right end of a row
        constexpr int maxAudioEntries = 1000;

        const char* searchHelp = "Search the browser (Ctrl+F).\n"
                                 "kick 808  both words\n"
                                 "snare OR clap  either\n"
                                 "kick -loop  or  kick NOT loop  leaves loops out\n"
                                 "kick*  starts with kick;  *.wav  ends in .wav;  hat_0?  one character\n"
                                 "\"open hat\"  the words together\n"
                                 "Names, types, tags and folder names are searched.";

        juce::Colour drumColour() { return juce::Colour (model::paletteColour (3)); }
    }

    const std::vector<BuiltinSound>& builtinSounds()
    {
        static const std::vector<BuiltinSound> sounds = []
        {
            std::vector<BuiltinSound> s {
                { "Mr Drummer", "drummer:studio", "drum pads", true },
                { "Kick", "kick", "drum", true }, { "Snare", "snare", "drum", true }, { "Clap", "clap", "drum", true },
                { "Closed hat", "hat", "drum", true }, { "Open hat", "openHat", "drum", true }, { "Tom", "tom", "drum", true },
                { "Bass synth", "synth:bass", "synth", false }, { "Keys", "synth:keys", "synth", false },
                { "Lead", "synth:lead", "synth", false }, { "Pad", "synth:pad", "synth", false } };
            for (const auto p : { 0, 4, 24, 33, 48, 52, 65, 73, 89 })
                s.push_back ({ juce::String (model::gm::soundName (0, p)), "gm:0:" + juce::String (p), "GM", false });
            s.push_back ({ juce::String (model::gm::soundName (model::gm::drumBank, 0)), "gm:" + juce::String (model::gm::drumBank) + ":0", "kit", true });
            return s;
        }();
        return sounds;
    }

    const std::vector<BuiltinSound>& builtinDrumStyles()
    {
        static const std::vector<BuiltinSound> sounds = []
        {
            std::vector<BuiltinSound> s;
            for (const auto kind : { model::InstrumentKind::kick, model::InstrumentKind::snare })
                for (const auto& style : model::drums::stylesFor (kind))
                    if (juce::String (style.id) != "standard")
                    {
                        const juce::String base = kind == model::InstrumentKind::kick ? "Kick" : "Snare";
                        s.push_back ({ base + " " + juce::String (style.name).toLowerCase(),
                                       juce::String (model::toString (kind)) + ":" + style.id, style.description, true });
                    }
            return s;
        }();
        return sounds;
    }

    juce::String builtinLabel (const juce::String& spec)
    {
        for (const auto& b : builtinSounds())
            if (b.spec == spec)
                return b.label;
        for (const auto& b : builtinDrumStyles())
            if (b.spec == spec)
                return b.label;
        if (spec.startsWith ("gm:"))
        {
            const auto parts = juce::StringArray::fromTokens (spec.substring (3), ":", {});
            if (parts.size() == 2)
                return juce::String (model::gm::soundName (parts[0].getIntValue(), juce::jlimit (0, 127, parts[1].getIntValue())));
        }
        return {};
    }

    juce::String loadPresetIntoSong (Studio& studio, const juce::File& file)
    {
        std::vector<std::uint8_t> state;
        juce::String error;
        const auto preset = browser::readPreset (file, state, error);
        if (! preset)
            return error;
        const juce::File pluginFile (preset->pluginPath);
        if (! pluginFile.exists())
            return "The preset's plugin is not installed here: " + preset->pluginPath;
        if (engine::isDetectedOnlyPluginFormat (pluginFile))
            return preset->pluginName + ": AAX hosting is unavailable in Mr Music Studio.";
        if (studio.isSafeModeThirdParty())
            return "Safe Recovery Mode is active. Re-enable third-party plugins before loading presets.";
        const auto* cat = studio.pluginCatalog().find (pluginFile.getFullPathName());
        const auto sid = cat != nullptr ? cat->stableId : juce::String();
        if (studio.pluginPolicy().isQuarantined (pluginFile.getFullPathName(), sid))
            return preset->pluginName + " is quarantined. Retest or restore it in Setup > Third-party plugins.";
        if (studio.pluginPolicy().isDisabled (pluginFile.getFullPathName(), sid))
            return preset->pluginName + " is disabled in Setup > Third-party plugins.";

        auto& song = studio.project();
        engine::HostedPlugin* plugin = nullptr;
        juce::String where;
        const auto* selected = song.findInstrument (studio.selectedInstrument());
        if (preset->instrument)
        {
            auto id = model::invalidId;
            if (selected != nullptr && selected->kind == model::InstrumentKind::plugin
                && juce::File (juce::String::fromUTF8 (selected->pluginPath.c_str())) == pluginFile)
                id = selected->id;
            else
            {
                studio.checkpoint();
                id = instrumentpicker::addFromSpec (studio, "plugin:" + pluginFile.getFullPathName());
                if (id != model::invalidId)
                    studio.selectInstrument (id);
            }
            plugin = studio.player().instrumentPlugin (id);
            if (const auto* inst = song.findInstrument (id))
                where = juce::String::fromUTF8 (inst->name.c_str());
        }
        else
        {
            const auto channel = selected != nullptr ? selected->mixerChannel : 0;
            auto effectId = model::invalidId;
            if (channel >= 0 && channel < static_cast<int> (song.mixer.size()))
                for (const auto& e : song.mixer[static_cast<size_t> (channel)].effects)
                    if (e.type == "plugin" && juce::File (juce::String::fromUTF8 (e.pluginPath.c_str())) == pluginFile)
                    {
                        effectId = e.id;
                        break;
                    }
            if (effectId == model::invalidId)
            {
                const auto result = studio.addPluginEffect (channel, pluginFile.getFullPathName());
                if (result.effect == model::invalidId)
                    return result.message;
                effectId = result.effect;
            }
            plugin = studio.player().effectPlugin (effectId);
            where = channel == 0 ? juce::String ("the master") : juce::String::fromUTF8 (song.mixer[static_cast<size_t> (channel)].name.c_str());
        }

        if (plugin == nullptr)
            return preset->pluginName + " did not load, so the preset could not be applied.";
        if (! plugin->loadState (state))
            return preset->pluginName + " refused the preset " + preset->name + ".";
        studio.syncPluginStates();
        return "Preset " + preset->name + " loaded into " + where + ".";
    }

    // =================================================================================
    class BrowserPanel::List final : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit List (BrowserPanel& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Browser items");
        }

        void setItems (std::vector<Item> newItems)
        {
            // Keep the selection on the same item when it is still listed.
            const auto selectedKey = selectedIdentity();
            items = std::move (newItems);
            selected = -1;
            for (size_t i = 0; i < items.size(); ++i)
                if (selectedKey.isNotEmpty() && identity (items[i]) == selectedKey)
                    selected = static_cast<int> (i);
            hover = -1;
            setSize (getWidth(), totalHeight());
            repaint();
        }

        [[nodiscard]] const Item* selectedItem() const
        {
            return selected >= 0 && selected < static_cast<int> (items.size()) ? &items[static_cast<size_t> (selected)] : nullptr;
        }

        int totalHeight() const
        {
            int h = space::xs;
            for (const auto& i : items)
                h += heightOf (i);
            return h + space::lg;
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            const auto& lib = owner.studio.browserLibrary();
            int y = space::xs;
            for (size_t i = 0; i < items.size(); ++i)
            {
                const auto& item = items[i];
                const auto h = heightOf (item);
                auto r = juce::Rectangle<int> (0, y, getWidth(), h);
                y += h;

                if (item.type == Item::Type::header)
                {
                    paintHeader (g, item, r);
                    continue;
                }
                if (item.type == Item::Type::hint)
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (type::caption));
                    g.drawFittedText (item.label, r.reduced (space::md, 2), juce::Justification::centredLeft, 3);
                    continue;
                }

                const bool isSelected = static_cast<int> (i) == selected;
                const bool hovered = static_cast<int> (i) == hover;
                if (isSelected || hovered)
                {
                    g.setColour (isSelected ? colour::accentSoft : colour::control);
                    g.fillRoundedRectangle (r.reduced (space::xs, 1).toFloat(), size::radiusSmall);
                }
                if (isSelected && hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (space::xs, 1).toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                }

                auto content = r.reduced (space::md, 0);
                content.removeFromLeft (8);

                // Star: filled when starred; an outline on hover shows it can be starred.
                if (item.key.isNotEmpty())
                {
                    const auto starBox = content.removeFromRight (starZone).withSizeKeepingCentre (14, 14).toFloat();
                    if (lib.isStarred (item.key))
                        drawIcon (g, icons::star(), starBox, colour::accent);
                    else if (hovered || isSelected)
                        drawIcon (g, icons::star(), starBox, colour::textFaint, false);
                }

                {
                    const auto box = content.removeFromLeft (16).withSizeKeepingCentre (16, 16).toFloat();
                    if (! ui::drawInstrumentIcon (g, model::icons::find (item.instrumentIcon.toStdString()), box))
                        drawIcon (g, item.icon, box, item.colour);
                }
                content.removeFromLeft (8);

                const bool playing = item.type == Item::Type::audio && item.payload == owner.previewingPath && owner.studio.isPreviewing();
                if (item.detail.isNotEmpty())
                {
                    g.setColour (playing ? colour::accent : colour::textFaint);
                    g.setFont (font (type::caption));
                    const auto detail = playing ? juce::String ("Playing") : item.detail;
                    const auto w = std::min (content.getWidth() / 2,
                                             static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), detail)) + 6);
                    g.drawText (detail, content.removeFromRight (w), juce::Justification::centredRight, true);
                }
                g.setColour (item.type == Item::Type::folderAction ? colour::textDim : colour::text);
                g.setFont (font (type::label));
                g.drawText (item.label, content, juce::Justification::centredLeft, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto i = indexAt (e.y);
            if (i != hover)
            {
                hover = i;
                repaint();
            }
            const auto* item = itemAt (i);
            setMouseCursor (item != nullptr && isUsable (*item) ? juce::MouseCursor::DraggingHandCursor
                                                                : juce::MouseCursor::PointingHandCursor);
        }

        /** The row under the mouse: what the sound or effect is for and how to start with it (ADR-0227). */
        juce::String getTooltip() override
        {
            const auto* item = itemAt (hover);
            if (item == nullptr)
                return {};
            if (item->type == Item::Type::builtin)
                return itemtips::tooltipText (itemtips::forSound (item->payload));
            if (item->type == Item::Type::plugin && item->payload.startsWith ("builtin:"))
                if (const auto type = dsp::effectTypeFromString (item->payload.substring (8).toStdString()))
                    return itemtips::tooltipText (itemtips::forEffect (*type));
            return {};
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hover = -1;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            stepping = false;
            pressed = indexAt (e.y);
            const auto* item = itemAt (pressed);
            if (item == nullptr)
                return;

            if (item->type == Item::Type::header)
            {
                const auto name = item->label;
                if (! owner.collapsed.erase (name))
                    owner.collapsed.insert (name);
                pressed = -1;
                owner.rebuildItems();
                return;
            }
            if (item->type == Item::Type::hint)
            {
                pressed = -1;
                return;
            }
            if (item->type == Item::Type::folderAction)
            {
                pressed = -1;
                folderAction (*item, e);
                return;
            }

            select (pressed);
            if (item->key.isNotEmpty() && e.x >= getWidth() - space::md - starZone && ! e.mods.isPopupMenu())
            {
                const auto copy = *item;
                pressed = -1;
                owner.toggleStar (copy);
                return;
            }
            if (e.mods.isPopupMenu())
            {
                const auto copy = *item;
                pressed = -1;
                owner.showItemMenu (copy);
                return;
            }
            if (item->type == Item::Type::audio)
                preview (*item, e.mods.isAltDown());
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pressed < 0 || e.getDistanceFromDragStart() < 4)
                return;
            const auto* found = itemAt (pressed);
            if (found == nullptr)
                return;
            const auto item = *found;
            juce::String description;
            switch (item.type)
            {
                case Item::Type::builtin: description = "builtin:" + item.payload; break;
                case Item::Type::pattern: description = "pattern:" + item.payload; break;
                case Item::Type::plugin:
                    if (item.failed) return;
                    description = "plugin:" + item.payload;
                    break;
                case Item::Type::audio:   description = "audio:" + item.payload; break;
                case Item::Type::midi:    description = "midi:" + item.payload; break;
                case Item::Type::preset:
                case Item::Type::rackInstrument:
                case Item::Type::header:
                case Item::Type::folderAction:
                case Item::Type::hint: return;
            }

            if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
            {
                const auto f = font (type::label, Weight::medium);
                const auto w = static_cast<int> (juce::GlyphArrangement::getStringWidth (f, item.label)) + 36;
                juce::Image image (juce::Image::ARGB, w, 26, true);
                {
                    juce::Graphics g (image);
                    g.setColour (colour::raised.withAlpha (0.95f));
                    g.fillRoundedRectangle (image.getBounds().toFloat(), 5.0f);
                    g.setColour (item.colour);
                    g.drawRoundedRectangle (image.getBounds().toFloat().reduced (0.5f), 5.0f, 1.0f);
                    drawIcon (g, item.icon, { 6.0f, 5.0f, 16.0f, 16.0f }, item.colour);
                    g.setColour (colour::text);
                    g.setFont (f);
                    g.drawText (item.label, image.getBounds().withTrimmedLeft (28), juce::Justification::centredLeft);
                }
                container->startDragging (description, this, juce::ScaledImage (image), true);
            }
            pressed = -1;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (const auto* item = itemAt (indexAt (e.y)); item != nullptr && isUsable (*item)
                && ! (item->key.isNotEmpty() && e.x >= getWidth() - space::md - starZone))
            {
                const auto copy = *item;
                owner.activate (copy);
            }
        }

        void mouseUp (const juce::MouseEvent&) override { pressed = -1; }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (owner.studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
                return true;
            if (const auto action = owner.studio.keyAction (keys::Scope::browser, key))
            {
                if (*action == keys::Action::nextSampleToChannel || *action == keys::Action::previousSampleToChannel)
                {
                    stepSample (*action == keys::Action::nextSampleToChannel ? 1 : -1);
                    return true;
                }
            }
            if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
            {
                moveSelection (key == juce::KeyPress::upKey ? -1 : 1);
                return true;
            }
            if (key == juce::KeyPress::returnKey)
            {
                if (const auto* item = selectedItem(); item != nullptr && isUsable (*item))
                {
                    const auto copy = *item;
                    owner.activate (copy);
                }
                return true;
            }
            if (key == juce::KeyPress::escapeKey && owner.studio.isPreviewing())
            {
                owner.studio.stopPreview();
                repaint();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        static int heightOf (const Item& i)
        {
            return i.type == Item::Type::header ? sectionHeight : i.type == Item::Type::hint ? rowHeight * 2 : rowHeight;
        }

        static bool isUsable (const Item& i)
        {
            return i.type != Item::Type::header && i.type != Item::Type::folderAction && i.type != Item::Type::hint;
        }

        static juce::String identity (const Item& i)
        {
            return juce::String (static_cast<int> (i.type)) + ":" + i.payload;
        }

        juce::String selectedIdentity() const
        {
            const auto* item = selectedItem();
            return item != nullptr ? identity (*item) : juce::String();
        }

        int indexAt (int y) const
        {
            int top = space::xs;
            for (size_t i = 0; i < items.size(); ++i)
            {
                const auto h = heightOf (items[i]);
                if (y >= top && y < top + h)
                    return static_cast<int> (i);
                top += h;
            }
            return -1;
        }

        const Item* itemAt (int index) const
        {
            return index >= 0 && index < static_cast<int> (items.size()) ? &items[static_cast<size_t> (index)] : nullptr;
        }

        juce::Rectangle<int> rowBounds (int index) const
        {
            int top = space::xs;
            for (int i = 0; i < index; ++i)
                top += heightOf (items[static_cast<size_t> (i)]);
            return { 0, top, getWidth(), heightOf (items[static_cast<size_t> (index)]) };
        }

        void select (int index)
        {
            selected = index;
            if (index >= 0)
                if (auto* vp = findParentComponentOfClass<juce::Viewport>())
                {
                    const auto row = rowBounds (index);
                    auto view = vp->getViewPosition();
                    if (row.getY() < view.y)
                        view.y = row.getY();
                    else if (row.getBottom() > view.y + vp->getMaximumVisibleHeight())
                        view.y = row.getBottom() - vp->getMaximumVisibleHeight();
                    vp->setViewPosition (view);
                }
            repaint();
        }

        void moveSelection (int direction)
        {
            stepping = false;
            for (int i = selected + direction; i >= 0 && i < static_cast<int> (items.size()); i += direction)
                if (isUsable (items[static_cast<size_t> (i)]))
                {
                    select (i);
                    if (items[static_cast<size_t> (i)].type == Item::Type::audio)
                        preview (items[static_cast<size_t> (i)], false);
                    return;
                }
        }

        /** FL's Shift+Up/Down: the next or previous audio file goes to the selected instrument. */
        void stepSample (int direction)
        {
            std::vector<int> audioRows;
            int current = -1;
            for (size_t i = 0; i < items.size(); ++i)
                if (items[i].type == Item::Type::audio)
                {
                    if (static_cast<int> (i) == selected)
                        current = static_cast<int> (audioRows.size());
                    audioRows.push_back (static_cast<int> (i));
                }
            const auto next = browser::stepIndex (current, direction, static_cast<int> (audioRows.size()));
            if (next < 0)
            {
                owner.studio.setMessage ("No audio files in this list to send to the instrument.");
                return;
            }
            const auto row = audioRows[static_cast<size_t> (next)];
            select (row);
            const auto item = items[static_cast<size_t> (row)];
            const bool newStep = ! stepping || owner.studio.selectedInstrument() != steppedInstrument;
            steppedInstrument = owner.studio.sendSampleToSelected (juce::File (item.payload), newStep);
            stepping = steppedInstrument != model::invalidId;
            preview (item, false);
        }

        void preview (const Item& item, bool wholeFile)
        {
            const auto problem = owner.studio.previewAudioFile (juce::File (item.payload), wholeFile);
            owner.previewingPath = problem.isEmpty() ? item.payload : juce::String();
            if (problem.isNotEmpty())
                owner.studio.setMessage (problem);
            repaint();
        }

        void folderAction (const Item& item, const juce::MouseEvent& e)
        {
            if (item.payload == "scanning")
            {
                if (e.mods.isPopupMenu())
                {
                    juce::PopupMenu menu;
                    menu.addItem ("Stop scanning", [this] { owner.studio.stopPluginScan(); });
                    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
                }
                return;
            }
            if (item.payload == "audio")
            {
                owner.rescan();
                return;
            }
            if (item.payload == "samplesScanning")
            {
                if (e.mods.isPopupMenu())
                {
                    juce::PopupMenu menu;
                    menu.addItem ("Stop sorting", [this] { owner.studio.stopSampleScan(); });
                    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
                }
                return;
            }
            if (item.payload == "similarScanning")
            {
                if (e.mods.isPopupMenu())
                {
                    juce::PopupMenu menu;
                    menu.addItem ("Cancel similar search", [this] { owner.studio.cancelSimilarSearch(); });
                    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
                }
                return;
            }
            if (item.payload == "quarantine")
            {
                if (owner.onOpenQuarantine)
                    owner.onOpenQuarantine();
                else if (owner.onOpenPluginManager)
                    owner.onOpenPluginManager();
                return;
            }
            if (item.payload == "samples")
            {
                owner.studio.scanSamples();
                return;
            }
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu menu;
                menu.addItem ("Rescan new and changed plugins", [this] { owner.rescan(); owner.studio.scanPlugins (false); });
                menu.addItem ("Rescan all plugins (ignore the cache)", [this] { owner.rescan(); owner.studio.scanPlugins (true); });
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
                return;
            }
            owner.rescan();
            owner.studio.scanPlugins (false);
        }

        void paintHeader (juce::Graphics& g, const Item& item, juce::Rectangle<int> r) const
        {
            auto text = r.reduced (space::md, 0).withTrimmedTop (6);
            juce::Path chevron;
            const auto cx = static_cast<float> (text.getX()) + 4.0f;
            const auto cy = static_cast<float> (text.getCentreY());
            if (owner.collapsed.count (item.label) > 0)
            {
                chevron.startNewSubPath (cx - 2.0f, cy - 4.0f);
                chevron.lineTo (cx + 2.0f, cy);
                chevron.lineTo (cx - 2.0f, cy + 4.0f);
            }
            else
            {
                chevron.startNewSubPath (cx - 4.0f, cy - 2.0f);
                chevron.lineTo (cx, cy + 2.0f);
                chevron.lineTo (cx + 4.0f, cy - 2.0f);
            }
            g.setColour (colour::textFaint);
            g.strokePath (chevron, juce::PathStrokeType (1.5f));
            text.removeFromLeft (16);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (item.label.toUpperCase(), text, juce::Justification::centredLeft);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption - 1.0f));
            g.drawText (item.detail, text, juce::Justification::centredRight);
        }

        BrowserPanel& owner;
        std::vector<Item> items;
        int hover = -1, pressed = -1, selected = -1;
        bool stepping = false;                       // Shift+Up/Down run in progress (one undo step)
        model::Id steppedInstrument = model::invalidId;
    };

    // =================================================================================
    BrowserPanel::BrowserPanel (Studio& s)
        : studio (s),
          tabs ({ { "All", {}, "Everything: sounds, patterns, plugins, presets and your files" },
                  { "Song", {}, "This song: its patterns, instruments and audio files" },
                  { "Samples", {}, "Your drum samples and loops, sorted into kicks, snares, hats and more (right-click a file to move it)" },
                  { "Plugins", {}, "Plugin instruments, effects and saved presets" },
                  { "Starred", {}, "What you starred" } })
    {
        list = std::make_unique<List> (*this);
        viewport.setViewedComponent (list.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);

        tabs.onChange = [this] (int index)
        {
            if (studio.hasSimilarMode())
                studio.clearSimilarSearch();
            setTab (static_cast<Tab> (index));
        };
        addAndMakeVisible (tabs);

        search.setTextToShowWhenEmpty ("Search (Ctrl+F)", colour::textFaint);
        search.setTooltip (searchHelp);
        search.setFont (font (type::body));
        search.setIndents (28, 7);
        search.onTextChange = [this] { rebuildItems(); };
        search.onEscapeKey = [this] { search.clear(); rebuildItems(); list->grabKeyboardFocus(); };
        search.onReturnKey = [this] { list->grabKeyboardFocus(); };
        addAndMakeVisible (search);

        collectionBox.setTooltip ("Plugin collection: filter third-party plugins by virtual collection (Setup > Third-party plugins)");
        collectionBox.onChange = [this] { rebuildItems(); };
        addChildComponent (collectionBox);
        managePluginsBtn.setTooltip ("Open Setup > Third-party plugins");
        managePluginsBtn.onClick = [this] { if (onOpenPluginManager) onOpenPluginManager(); };
        addChildComponent (managePluginsBtn);
        syncCollectionBox();

        similarTitle.setFont (font (type::caption, Weight::semibold));
        similarTitle.setMinimumHorizontalScale (0.75f);
        addChildComponent (similarTitle);

        similarActionBtn.setTooltip ("Cancel or close similar sound results");
        similarActionBtn.onClick = [this]
        {
            if (studio.isSearchingSimilar())
                studio.cancelSimilarSearch();
            else
                studio.clearSimilarSearch();
        };
        addChildComponent (similarActionBtn);

        similarCategoryBox.setTooltip ("Sample category: filter similar sound results by sample category");
        similarCategoryBox.addItem ("All categories", 1);
        {
            int id = 2;
            for (const auto c : model::samples::allCategories())
                similarCategoryBox.addItem (model::samples::displayName (c), id++);
        }
        similarCategoryBox.setSelectedId (1, juce::dontSendNotification);
        similarCategoryBox.onChange = [this] { rebuildItems(); };
        addChildComponent (similarCategoryBox);
        syncSimilarBar();

        studio.addListener (this);
        rescan();
        startTimer (250);
    }

    BrowserPanel::~BrowserPanel()
    {
        studio.removeListener (this);
    }

    void BrowserPanel::timerCallback()
    {
        // "Playing" on the previewed row goes away when the preview ends.
        const bool now = studio.isPreviewing();
        if (now != wasPreviewing)
            list->repaint();
        wasPreviewing = now;
        // The sample sort's or similarity search's progress line, about once a second.
        if (((studio.isScanningSamples() && currentTab == Tab::samples) || studio.isSearchingSimilar()) && ++scanTicks % 4 == 0)
            rebuildItems();
    }

    void BrowserPanel::setTab (Tab t)
    {
        tabs.setSelected (static_cast<int> (t));
        const bool showBar = t == Tab::plugins && ! studio.hasSimilarMode();
        collectionBox.setVisible (showBar);
        managePluginsBtn.setVisible (showBar);
        if (t == currentTab)
        {
            resized();
            return;
        }
        currentTab = t;
        viewport.setViewPosition (0, 0);
        resized();
        rebuildItems();
    }

    void BrowserPanel::syncSimilarBar()
    {
        const bool active = studio.hasSimilarMode();
        similarTitle.setVisible (active);
        similarActionBtn.setVisible (active);
        similarCategoryBox.setVisible (active);
        const bool showPluginBar = currentTab == Tab::plugins && ! active;
        collectionBox.setVisible (showPluginBar);
        managePluginsBtn.setVisible (showPluginBar);
        if (active)
        {
            const auto& target = studio.similarTargetFile();
            const auto name = target.getFileNameWithoutExtension().isNotEmpty() ? target.getFileNameWithoutExtension()
                                                                                : target.getFileName();
            similarTitle.setText ("Similar to: " + name, juce::dontSendNotification);
            similarTitle.setTooltip (target.getFullPathName());
            similarActionBtn.setButtonText (studio.isSearchingSimilar() ? "Cancel" : "Close");
            similarCategoryBox.setEnabled (! studio.isSearchingSimilar());
        }
    }

    void BrowserPanel::findSimilarFor (const juce::File& file)
    {
        similarCategoryBox.setSelectedId (1, juce::dontSendNotification);
        viewport.setViewPosition (0, 0);
        studio.findSimilarSamples (file);
    }

    void BrowserPanel::setSimilarCategoryFilter (std::optional<model::samples::Category> category)
    {
        if (! category.has_value())
            similarCategoryBox.setSelectedId (1, juce::dontSendNotification);
        else
        {
            const auto& all = model::samples::allCategories();
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i] == *category)
                {
                    similarCategoryBox.setSelectedId (static_cast<int> (i) + 2, juce::dontSendNotification);
                    break;
                }
        }
        rebuildItems();
    }

    void BrowserPanel::syncCollectionBox()
    {
        const auto prev = collectionBox.getText();
        collectionBox.clear (juce::dontSendNotification);
        collectionBox.addItem ("All collections", 1);
        int id = 2;
        for (const auto& c : studio.pluginPolicy().allCollections())
            collectionBox.addItem (c, id++);
        if (prev.isNotEmpty() && prev != "All collections")
            collectionBox.setText (prev, juce::dontSendNotification);
        if (collectionBox.getSelectedId() <= 0)
            collectionBox.setSelectedId (1, juce::dontSendNotification);
    }

    void BrowserPanel::focusSearch()
    {
        search.grabKeyboardFocus();
        search.selectAll();
    }

    void BrowserPanel::setSearchText (const juce::String& text)
    {
        search.setText (text, false);
        rebuildItems();
    }

    void BrowserPanel::rescan()
    {
        audioFiles.clear();
        juce::Array<juce::File> audioDirs { studio.userLibraryFolder(), studio.recordingsFolder() };
        for (const auto& extra : studio.folders().samples)   // Setup > Files
            audioDirs.addIfNotAlreadyThere (juce::File (extra));
        for (const auto& dir : audioDirs)
        {
            if (! dir.isDirectory())
                continue;
            for (const auto& entry : juce::RangedDirectoryIterator (dir, true, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.mid;*.midi"))
            {
                if (std::find (audioFiles.begin(), audioFiles.end(), entry.getFile()) == audioFiles.end())
                    audioFiles.push_back (entry.getFile());
                if (static_cast<int> (audioFiles.size()) >= maxAudioEntries)
                    break;
            }
        }
        scanPresets();
        rebuildItems();
    }

    void BrowserPanel::scanPresets()
    {
        presets = browser::findPresets (studio.presetsFolder());
    }

    void BrowserPanel::projectChanged()
    {
        rebuildItems();
    }

    void BrowserPanel::pluginsChanged()
    {
        syncCollectionBox();
        rebuildItems();
    }

    void BrowserPanel::libraryChanged()
    {
        syncSimilarBar();
        scanPresets();
        resized();
        rebuildItems();
    }

    juce::StringArray BrowserPanel::fieldsOf (const Item& item) const
    {
        juce::StringArray fields { item.label, item.detail };
        if (item.type == Item::Type::builtin || item.type == Item::Type::rackInstrument)
            instrumentBrand::addSearchTerms (fields, item.detail);
        if (item.key.isNotEmpty())
        {
            fields.addArray (studio.browserLibrary().tags (item.key));
            if (item.type == Item::Type::plugin && item.key.startsWith ("plugin:"))
                fields.addArray (studio.pluginPolicy().collectionsOf (item.payload));
        }
        if (item.type == Item::Type::audio || item.type == Item::Type::midi || item.type == Item::Type::preset)
        {
            const juce::File f (item.payload);
            fields.add (f.getFileName());
            fields.add (f.getParentDirectory().getFileName());
        }
        if (item.type == Item::Type::audio)
            if (const auto* e = studio.sampleLibrary().find (item.payload))
            {
                // Search finds samples by category and style: "kick 808", "snare brush".
                fields.add (model::samples::displayName (e->category));
                fields.add (model::samples::toString (e->category));
                for (const auto& st : e->styles)
                    fields.add (juce::String (model::samples::styleName (st)));
            }
        return fields;
    }

    void BrowserPanel::toggleStar (const Item& item)
    {
        studio.browserLibrary().toggleStarred (item.key);
        studio.setMessage ((studio.browserLibrary().isStarred (item.key) ? "Starred " : "Removed the star from ") + item.label);
        studio.saveBrowserLibrary();   // tells every listener, this panel included
    }

    void BrowserPanel::editTags (const Item& item)
    {
        auto* box = new juce::AlertWindow ("Tags for " + item.label,
                                           "Separate tags with commas. Search finds items by their tags.", juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("tags", studio.browserLibrary().tags (item.key).joinIntoString (", "), "Tags");
        if (const auto all = studio.browserLibrary().allTags(); ! all.isEmpty())
            box->addTextBlock ("In use: " + all.joinIntoString (", "));
        box->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->enterModalState (true, juce::ModalCallbackFunction::create (
                                        [safe = juce::Component::SafePointer<BrowserPanel> (this), box, key = item.key] (int result)
                                        {
                                            if (result == 1 && safe != nullptr)
                                            {
                                                safe->studio.browserLibrary().setTags (key, browser::parseTags (box->getTextEditorContents ("tags")));
                                                safe->studio.saveBrowserLibrary();
                                            }
                                        }),
                              true);
    }

    void BrowserPanel::activate (const Item& item)
    {
        switch (item.type)
        {
            case Item::Type::builtin:
                if (onAddInstrument) onAddInstrument (item.payload);
                break;
            case Item::Type::plugin:
                if (item.failed)
                    studio.setMessage (item.label + " could not be loaded: " + item.problem);
                else if (! item.instrument && onAddEffect)
                    onAddEffect (item.payload);
                else if (onAddInstrument)
                    onAddInstrument ("plugin:" + item.payload);
                break;
            case Item::Type::preset:
                studio.setMessage (loadPresetIntoSong (studio, juce::File (item.payload)));
                break;
            case Item::Type::pattern:
                studio.selectPattern (static_cast<model::Id> (item.payload.getLargeIntValue()));
                break;
            case Item::Type::rackInstrument:
            {
                const auto id = static_cast<model::Id> (item.payload.getLargeIntValue());
                studio.selectInstrument (id);
                if (onShowInstrument) onShowInstrument (id);
                break;
            }
            case Item::Type::audio:
                if (onAddAudio) onAddAudio (juce::File (item.payload));
                break;
            case Item::Type::midi:
                if (onImportMidi) onImportMidi (juce::File (item.payload));
                break;
            case Item::Type::header:
            case Item::Type::folderAction:
            case Item::Type::hint:
                break;
        }
    }

    void BrowserPanel::showItemMenu (const Item& item)
    {
        juce::PopupMenu menu;
        const auto safe = juce::Component::SafePointer<BrowserPanel> (this);
        const juce::File file (item.payload);
        switch (item.type)
        {
            case Item::Type::audio:
                menu.addItem ("Play the whole file", [safe, item]
                              {
                                  if (safe == nullptr) return;
                                  if (const auto p = safe->studio.previewAudioFile (juce::File (item.payload), true); p.isNotEmpty())
                                      safe->studio.setMessage (p);
                                  else
                                      safe->previewingPath = item.payload;
                              });
                menu.addItem (keys::withKey ("Send to the selected instrument", studio.keyLayout(), keys::Scope::browser, keys::Action::nextSampleToChannel),
                              [safe, item] { if (safe != nullptr) safe->studio.sendSampleToSelected (juce::File (item.payload), true); });
                menu.addItem ("Add to the arrangement", [safe, item] { if (safe != nullptr && safe->onAddAudio) safe->onAddAudio (juce::File (item.payload)); });
                menu.addItem ("Find similar sounds...", file.existsAsFile(), false,
                              [safe, file] { if (safe != nullptr) safe->findSimilarFor (file); });
                {
                    // Sample library (ADR-0095): the user's word wins and stays through rescans.
                    juce::PopupMenu sortInto;
                    const auto* entry = studio.sampleLibrary().find (item.payload);
                    for (const auto c : model::samples::allCategories())
                        sortInto.addItem (model::samples::displayName (c), true, entry != nullptr && entry->category == c,
                                          [safe, item, c]
                                          {
                                              if (safe == nullptr) return;
                                              safe->studio.correctSample (item.payload, c);
                                              safe->studio.setMessage ("Moved " + item.label + " to " + model::samples::displayName (c)
                                                                       + ". The sample library keeps this.");
                                          });
                    menu.addSubMenu ("Sort into", sortInto);
                }
                break;
            case Item::Type::midi:
                menu.addItem ("Import", [safe, item] { if (safe != nullptr && safe->onImportMidi) safe->onImportMidi (juce::File (item.payload)); });
                break;
            case Item::Type::preset:
                menu.addItem ("Load preset", [safe, item] { if (safe != nullptr) safe->activate (item); });
                break;
            case Item::Type::plugin:
                if (! item.failed)
                    menu.addItem (item.instrument ? "Add to the rack" : "Add to the selected instrument's mixer channel",
                                  [safe, item] { if (safe != nullptr) safe->activate (item); });
                break;
            case Item::Type::builtin:
                menu.addItem ("Add to the rack", [safe, item] { if (safe != nullptr) safe->activate (item); });
                break;
            case Item::Type::pattern:
                menu.addItem ("Select", [safe, item] { if (safe != nullptr) safe->activate (item); });
                menu.addItem ("Delete pattern...", [safe, item]
                {
                    if (safe != nullptr)
                        confirmDeletePattern (*safe, safe->studio, static_cast<model::Id> (item.payload.getLargeIntValue()));
                });
                break;
            case Item::Type::rackInstrument:
                menu.addItem ("Select", [safe, item] { if (safe != nullptr) safe->activate (item); });
                break;
            case Item::Type::header:
            case Item::Type::folderAction:
            case Item::Type::hint:
                return;
        }
        if (item.key.isNotEmpty())
        {
            menu.addSeparator();
            const bool starred = studio.browserLibrary().isStarred (item.key);
            menu.addItem (starred ? "Remove star" : "Star", [safe, item] { if (safe != nullptr) safe->toggleStar (item); });
            menu.addItem ("Tags...", [safe, item] { if (safe != nullptr) safe->editTags (item); });
        }
        if ((item.type == Item::Type::audio || item.type == Item::Type::midi || item.type == Item::Type::preset) && file.exists())
            menu.addItem ("Show in folder", [file] { file.revealToUser(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (list.get()).withMousePosition());
    }

    void BrowserPanel::rebuildItems()
    {
        const auto query = browser::Query::parse (search.getText().trim());
        const bool searching = ! query.isEmpty();
        const auto& lib = studio.browserLibrary();
        const bool starredOnly = currentTab == Tab::starred;

        std::vector<Item> items;
        auto keep = [&] (const Item& i) { return query.matches (fieldsOf (i)) && (! starredOnly || lib.isStarred (i.key)); };
        auto addSection = [&] (const juce::String& name, const std::vector<Item>& section)
        {
            if (section.empty() && (searching || starredOnly))
                return false;
            Item h;
            h.type = Item::Type::header;
            h.label = name;
            h.detail = juce::String (static_cast<int> (section.size()));
            items.push_back (h);
            if (collapsed.count (name) > 0)
                return false;
            items.insert (items.end(), section.begin(), section.end());
            return true;
        };

        // ---- Item makers
        auto builtinItem = [] (const juce::String& label, const juce::String& spec, const juce::String& detail, bool drum)
        {
            Item i;
            i.type = Item::Type::builtin;
            i.label = label;
            i.payload = spec;
            i.key = "builtin:" + spec;
            i.detail = instrumentBrand::forSound (spec, drum);
            if (i.detail.isEmpty())
                i.detail = detail;
            else if (detail == "kit")
                i.detail += " kit";
            i.icon = drum ? icons::drum() : icons::keys();
            i.colour = drum ? drumColour() : juce::Colour (model::paletteColour (spec.startsWith ("gm:") ? 5 : 0));
            return i;
        };
        auto fileItem = [] (const juce::File& f)
        {
            Item i;
            const bool isMidi = f.hasFileExtension ("mid;midi");
            i.type = isMidi ? Item::Type::midi : Item::Type::audio;
            i.label = f.getFileNameWithoutExtension();
            i.detail = isMidi ? juce::String ("MIDI") : f.getFileExtension().substring (1).toUpperCase();
            i.payload = f.getFullPathName();
            i.key = (isMidi ? "midi:" : "audio:") + i.payload;
            i.icon = isMidi ? icons::piano() : icons::wave();
            i.colour = juce::Colour (model::paletteColour (isMidi ? 4 : 1));
            return i;
        };
        auto builtinEffectItem = [] (dsp::EffectType t)
        {
            Item i;
            i.type = Item::Type::plugin;
            i.label = dsp::displayName (t);
            i.payload = "builtin:" + juce::String (dsp::toString (t));
            i.key = "builtin:fx:" + juce::String (dsp::toString (t));
            i.instrument = false;
            i.detail = "Built-in";
            i.icon = icons::eqCurve();
            i.colour = colour::textDim;
            return i;
        };
        auto pluginItem = [] (const engine::PluginEntry& e)
        {
            Item i;
            i.type = Item::Type::plugin;
            i.label = e.name;
            i.payload = e.path;
            i.key = "plugin:" + e.path;
            i.instrument = e.isInstrument;
            i.failed = ! e.usable();
            i.problem = e.error;
            i.detail = i.failed ? juce::String ("Failed") : e.format;
            i.icon = icons::plug();
            i.colour = i.failed ? colour::textFaint : (e.isInstrument ? juce::Colour (model::paletteColour (0)) : colour::textDim);
            return i;
        };
        auto presetItem = [] (const browser::Preset& p)
        {
            Item i;
            i.type = Item::Type::preset;
            i.label = p.name;
            i.detail = p.pluginName;
            i.payload = p.file.getFullPathName();
            i.key = "preset:" + i.payload;
            i.instrument = p.instrument;
            i.icon = icons::details();
            i.colour = juce::Colour (model::paletteColour (6));
            return i;
        };
        auto withTags = [&lib] (Item i)
        {
            if (const auto t = lib.tags (i.key); ! t.isEmpty())
                i.detail = "#" + t.joinIntoString (" #");
            return i;
        };
        auto collect = [&] (std::vector<Item>& section, Item i)
        {
            if (keep (i))
                section.push_back (withTags (std::move (i)));
        };

        // ---- Sections
        auto soundsSection = [&]
        {
            std::vector<Item> section;
            if (! searching && ! starredOnly)
                for (const auto& b : builtinSounds())
                    collect (section, builtinItem (b.label, b.spec, b.detail, b.drum));
            else
            {
                // Searching (or starred): every built-in sound, every General MIDI sound and kit.
                for (const auto& b : builtinSounds())
                    if (! b.spec.startsWith ("gm:"))
                        collect (section, builtinItem (b.label, b.spec, b.detail, b.drum));
                for (const auto& b : builtinDrumStyles())
                    collect (section, builtinItem (b.label, b.spec, "drum", true));
                for (int p = 0; p < 128; ++p)
                {
                    auto i = builtinItem (juce::String (model::gm::soundName (0, p)), "gm:0:" + juce::String (p), "GM", false);
                    i.detail += " GM " + juce::String (std::string (model::gm::familyName (model::gm::familyOf (p))));
                    collect (section, i);
                }
                for (const auto& kit : model::gm::kits())
                    collect (section, builtinItem (juce::String (model::gm::soundName (model::gm::drumBank, kit.program)),
                                                   "gm:" + juce::String (model::gm::drumBank) + ":" + juce::String (kit.program), "kit", true));
            }
            addSection ("Instruments", section);
            section.clear();
            for (const auto& lead : model::instruments::leads())
            {
                const bool isKit = lead.editor == model::instruments::EditorFamily::drumKit
                                || lead.editor == model::instruments::EditorFamily::percussion
                                || lead.editor == model::instruments::EditorFamily::loopSlicer;
                auto i = builtinItem (juce::String (lead.displayName) + " · " + lead.exampleName,
                                      "mr:" + juce::String (lead.familyId),
                                      juce::String (model::instruments::editorFamilyName (lead.editor)), isKit);
                i.detail = juce::String (instrumentBrand::collection) + " " + model::instruments::editorFamilyName (lead.editor)
                         + " " + lead.tags;
                i.colour = juce::Colour (lead.colour);
                collect (section, i);
            }
            addSection ("Mr Instruments", section);
        };
        auto patternsSection = [&]
        {
            std::vector<Item> section;
            for (const auto& p : studio.project().patterns)
            {
                Item i;
                i.type = Item::Type::pattern;
                i.label = juce::String::fromUTF8 (p.name.c_str());
                i.payload = juce::String (static_cast<juce::int64> (p.id));
                i.detail = juce::String (p.lengthSteps / 16) + (p.lengthSteps == 16 ? " bar" : " bars");
                i.icon = icons::steps();
                i.colour = contentColour (p.colour);
                if (query.matches (fieldsOf (i)))
                    section.push_back (i);
            }
            addSection ("Patterns", section);
        };
        auto pluginAction = [&] (bool any)
        {
            Item i;
            i.type = Item::Type::folderAction;
            i.icon = icons::search();
            i.colour = colour::textFaint;
            if (studio.isScanningPlugins())
            {
                i.label = studio.pluginScanStatus();
                i.payload = "scanning";
            }
            else
                i.label = ! any ? (searching ? "No match. Rescan" : "No plugins found. Rescan") : "Rescan plugins";
            items.push_back (i);
        };
        auto pluginsSection = [&] (bool split)
        {
            const auto selectedCollection = (split && collectionBox.getSelectedId() > 1) ? collectionBox.getText() : juce::String();
            std::vector<Item> builtInEffects, instruments, effects;
            for (const auto t : dsp::allEffectTypes)
                collect (builtInEffects, builtinEffectItem (t));
            for (const auto* e : studio.pluginCatalog().search ({}, std::nullopt, false))
            {
                if (! studio.isPluginVisibleInPickers (*e))
                    continue;
                if (selectedCollection.isNotEmpty() && ! studio.pluginPolicy().collectionsOf (e->path, e->stableId).contains (selectedCollection, true))
                    continue;
                collect (e->isInstrument ? instruments : effects, pluginItem (*e));
            }
            if (! split)
            {
                addSection ("Built-in effects", builtInEffects);
                instruments.insert (instruments.end(), effects.begin(), effects.end());
                std::sort (instruments.begin(), instruments.end(), [] (const Item& a, const Item& b) { return a.label.compareNatural (b.label) < 0; });
                if (addSection ("Plugins", instruments) && ! starredOnly)
                    pluginAction (! instruments.empty());
                return;
            }
            addSection ("Built-in effects", builtInEffects);
            const bool open = addSection ("Plugin instruments", instruments);
            if (addSection ("Plugin effects", effects) && open)
            {
                pluginAction (! instruments.empty() || ! effects.empty());
                if (const auto q = studio.pluginPolicy().quarantinedCount(); q > 0)
                {
                    Item qi;
                    qi.type = Item::Type::folderAction;
                    qi.icon = icons::plug();
                    qi.colour = colour::danger;
                    qi.payload = "quarantine";
                    qi.label = juce::String (q) + (q == 1 ? " quarantined plugin - Manage..." : " quarantined plugins - Manage...");
                    items.push_back (std::move (qi));
                }
            }
        };
        auto presetsSection = [&] (bool always)
        {
            std::vector<Item> section;
            for (const auto& p : presets)
                collect (section, presetItem (p));
            if (section.empty() && ! always)
                return;
            if (addSection ("Presets", section) && section.empty() && ! searching)
            {
                Item hint;
                hint.type = Item::Type::hint;
                hint.label = "No presets yet. Open a plugin's window and press Save preset.";
                items.push_back (hint);
            }
        };
        auto filesSection = [&]
        {
            std::vector<Item> section;
            for (const auto& f : audioFiles)
                collect (section, fileItem (f));
            if (addSection ("Audio", section) && ! starredOnly)
            {
                Item i;
                i.type = Item::Type::folderAction;
                i.label = section.empty() && ! searching ? "Put audio or MIDI files in Music/Music Studio, or add folders in Setup > Files. Rescan"
                                                         : "Rescan library";
                i.payload = "audio";
                i.icon = icons::folder();
                i.colour = colour::textFaint;
                items.push_back (i);
            }
        };

        if (studio.hasSimilarMode())
        {
            if (studio.isSearchingSimilar())
            {
                Item status;
                status.type = Item::Type::folderAction;
                status.icon = icons::search();
                status.colour = colour::accent;
                status.label = studio.similarSearchStatus();
                status.payload = "similarScanning";
                items.push_back (std::move (status));
            }
            else if (studio.similarError().isNotEmpty())
            {
                Item hint;
                hint.type = Item::Type::hint;
                hint.label = studio.similarError();
                items.push_back (std::move (hint));
            }
            else
            {
                std::optional<model::samples::Category> filterCategory;
                if (const int selId = similarCategoryBox.getSelectedId(); selId >= 2)
                {
                    const auto& all = model::samples::allCategories();
                    const auto idx = static_cast<size_t> (selId - 2);
                    if (idx < all.size())
                        filterCategory = all[idx];
                }

                std::vector<Item> ranked;
                for (const auto& match : studio.similarMatches())
                {
                    if (filterCategory.has_value() && match.category != *filterCategory)
                        continue;
                    const juce::File f (juce::String::fromUTF8 (match.path.c_str()));
                    if (! f.existsAsFile())
                        continue;
                    auto i = fileItem (f);
                    const int pct = juce::jlimit (0, 100, static_cast<int> (std::lround (match.score * 100.0)));
                    i.detail = juce::String (pct) + "% - " + model::samples::displayName (match.category);
                    i.instrumentIcon = juce::String (std::string (model::icons::forSampleCategory (match.category).id));
                    if (! query.matches (fieldsOf (i)))
                        continue;
                    if (const auto t = lib.tags (i.key); ! t.isEmpty())
                        i.detail = juce::String (pct) + "% #" + t.joinIntoString (" #");
                    ranked.push_back (std::move (i));
                }

                addSection ("Similar sounds", ranked);
                if (ranked.empty())
                {
                    Item hint;
                    hint.type = Item::Type::hint;
                    hint.label = filterCategory.has_value() || searching
                                     ? "No matching similar sounds for this filter. Try All categories or clear the search."
                                     : "No other analysed audio files found in your sample folders.";
                    items.push_back (std::move (hint));
                }
            }

            list->setSize (viewport.getMaximumVisibleWidth(), list->getHeight());
            list->setItems (std::move (items));
            return;
        }

        switch (currentTab)
        {
            case Tab::all:
                soundsSection();
                patternsSection();
                pluginsSection (false);
                presetsSection (false);
                filesSection();
                break;

            case Tab::song:
            {
                patternsSection();
                std::vector<Item> rack;
                for (const auto& inst : studio.project().instruments)
                {
                    Item i;
                    i.type = Item::Type::rackInstrument;
                    i.label = juce::String::fromUTF8 (inst.name.c_str());
                    i.payload = juce::String (static_cast<juce::int64> (inst.id));
                    using K = model::InstrumentKind;
                    i.detail = instrumentBrand::forRack (inst.kind);
                    i.icon = inst.kind == K::sampler  ? icons::wave()
                             : model::isDrum (inst.kind) || inst.kind == K::drummer ? icons::drum()
                             : inst.kind == K::plugin ? icons::plug()
                                                      : icons::keys();
                    i.colour = contentColour (inst.colour);
                    if (query.matches (fieldsOf (i)))
                        rack.push_back (i);
                }
                addSection ("Rack", rack);

                // Every audio file the song plays: clips and sampler channels, once each.
                std::vector<juce::File> used;
                auto use = [&used] (const std::string& path)
                {
                    if (path.empty())
                        return;
                    const juce::File f (juce::String::fromUTF8 (path.c_str()));
                    if (std::find (used.begin(), used.end(), f) == used.end())
                        used.push_back (f);
                };
                for (const auto& track : studio.project().tracks)
                    for (const auto& clip : track.clips)
                        if (clip.kind == model::ClipKind::audio)
                            use (clip.audioFile);
                for (const auto& inst : studio.project().instruments)
                {
                    if (inst.kind == model::InstrumentKind::sampler)
                        use (inst.sampler.file);
                    if (inst.drummer)
                        for (const auto& pad : inst.drummer->pads)
                            for (const auto& layer : pad.layers)
                                use (layer.file);
                }
                std::vector<Item> files;
                for (const auto& f : used)
                    collect (files, fileItem (f));
                addSection ("Audio in this song", files);
                break;
            }

            case Tab::samples:
            {
                // The sample library (ADR-0095), one section per category; built-in kick and
                // snare styles head their sections.
                const auto& samples = studio.sampleLibrary();
                Item status;
                status.type = Item::Type::folderAction;
                status.icon = icons::search();
                status.colour = colour::textFaint;
                if (studio.isScanningSamples())
                {
                    status.label = studio.sampleScanStatus();
                    status.payload = "samplesScanning";
                }
                else
                {
                    status.label = samples.empty() ? juce::String ("No samples yet. Put them in Music/Music Studio or add folders in Setup > Files, then click to sort")
                                                   : "Sort new samples";
                    status.payload = "samples";
                }
                items.push_back (status);

                std::map<model::samples::Category, std::vector<Item>> byCategory;
                for (const auto& [path, e] : samples.entries())
                {
                    auto i = fileItem (juce::File (juce::String::fromUTF8 (path.c_str())));
                    juce::StringArray detail;
                    for (const auto& st : e.styles)
                        detail.add (juce::String (model::samples::styleName (st)));
                    if (e.rootKey >= 0)
                        detail.add (juce::MidiMessage::getMidiNoteName (e.rootKey, true, true, 4));
                    if (detail.isEmpty())
                        detail.add (juce::String (e.lengthSec, 1) + " s");
                    i.detail = detail.joinIntoString (", ");
                    i.instrumentIcon = juce::String (std::string (model::icons::forSampleCategory (e.category).id));
                    collect (byCategory[e.category], i);
                }
                for (const auto c : model::samples::allCategories())
                {
                    std::vector<Item> section;
                    if (c == model::samples::Category::kick || c == model::samples::Category::snare)
                        for (const auto& b : builtinDrumStyles())
                            if (b.spec.startsWith (c == model::samples::Category::kick ? "kick:" : "snare:"))
                            {
                                auto item = builtinItem (b.label, b.spec, "built-in", true);
                                item.instrumentIcon = juce::String (std::string (model::icons::forSampleCategory (c).id));
                                collect (section, item);
                            }
                    auto& files = byCategory[c];
                    section.insert (section.end(), files.begin(), files.end());
                    if (! section.empty())
                        addSection (model::samples::displayName (c), section);
                }
                break;
            }

            case Tab::plugins:
                pluginsSection (true);
                presetsSection (true);
                break;

            case Tab::starred:
            {
                soundsSection();
                pluginsSection (false);
                presetsSection (false);
                // Starred files may live outside the scanned folders: list them from their keys.
                std::vector<Item> files;
                for (const auto& key : lib.starredKeys())
                {
                    const auto path = key.fromFirstOccurrenceOf (":", false, false);
                    if ((key.startsWith ("audio:") || key.startsWith ("midi:")) && juce::File (path).existsAsFile())
                        collect (files, fileItem (juce::File (path)));
                }
                addSection ("Audio", files);
                if (items.empty())
                {
                    Item hint;
                    hint.type = Item::Type::hint;
                    hint.label = searching ? "Nothing starred matches the search."
                                           : "Nothing starred yet. Click the star at the end of a row, or right-click > Star.";
                    items.push_back (hint);
                }
                break;
            }
        }

        list->setSize (viewport.getMaximumVisibleWidth(), list->getHeight());
        list->setItems (std::move (items));
    }

    void BrowserPanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), "Browser");
        if (studio.hasSimilarMode() && ! similarBarBounds.isEmpty())
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (similarBarBounds.toFloat(), size::radiusSmall);
            g.setColour (colour::accent.withAlpha (0.45f));
            g.drawRoundedRectangle (similarBarBounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
        }
        g.setColour (colour::hairline);
        g.fillRect (getWidth() - 1, 0, 1, getHeight());
    }

    void BrowserPanel::paintOverChildren (juce::Graphics& g)
    {
        drawIcon (g, icons::search(), search.getBounds().removeFromLeft (28).toFloat().withSizeKeepingCentre (15.0f, 15.0f), colour::textFaint);
    }

    void BrowserPanel::resized()
    {
        auto r = getLocalBounds().withTrimmedRight (1);
        r.removeFromTop (headerBarHeight);
        tabs.setBounds (r.removeFromTop (tabsHeight).reduced (space::sm, space::xs).withTrimmedTop (space::xs));
        search.setBounds (r.removeFromTop (searchHeight).reduced (space::sm, space::xs));
        similarBarBounds = {};
        if (studio.hasSimilarMode())
        {
            similarBarBounds = r.removeFromTop (60).reduced (space::sm, 2);
            auto inner = similarBarBounds.reduced (6, 4);
            auto topRow = inner.removeFromTop (22);
            similarActionBtn.setBounds (topRow.removeFromRight (58));
            topRow.removeFromRight (4);
            similarTitle.setBounds (topRow);
            inner.removeFromTop (4);
            similarCategoryBox.setBounds (inner);
        }
        else if (currentTab == Tab::plugins)
        {
            auto bar = r.removeFromTop (30).reduced (space::sm, 2);
            managePluginsBtn.setBounds (bar.removeFromRight (74));
            bar.removeFromRight (space::xs);
            collectionBox.setBounds (bar);
        }
        viewport.setBounds (r);
        list->setSize (viewport.getMaximumVisibleWidth(), list->totalHeight());
    }
}
