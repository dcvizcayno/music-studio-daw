#include "BrowserPanel.h"

#include <ms/model/GeneralMidi.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int rowHeight = 26;
        constexpr int sectionHeight = 30;
        constexpr int maxPluginEntries = 2000;
        constexpr int maxAudioEntries = 1000;

        const char* sectionNames[] { "Instruments", "Patterns", "Plugins", "Audio" };

        juce::Array<juce::File> pluginFolders()
        {
            juce::Array<juce::File> dirs;
            const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
#if JUCE_MAC
            for (const auto* sub : { "VST3", "CLAP", "Components" })
            {
                dirs.add (juce::File ("/Library/Audio/Plug-Ins").getChildFile (sub));
                dirs.add (home.getChildFile ("Library/Audio/Plug-Ins").getChildFile (sub));
            }
#elif JUCE_WINDOWS
            const auto common = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files");
            dirs.add (common.getChildFile ("VST3"));
            dirs.add (common.getChildFile ("CLAP"));
            const auto local = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
            dirs.add (local.getChildFile ("Programs/Common/VST3"));
            dirs.add (local.getChildFile ("Programs/Common/CLAP"));
#else
            for (const auto* sub : { ".vst3", ".clap", ".lv2" })
                dirs.add (home.getChildFile (sub));
            for (const auto* sys : { "/usr/lib/vst3", "/usr/local/lib/vst3", "/usr/lib/clap", "/usr/local/lib/clap", "/usr/lib/lv2", "/usr/local/lib/lv2" })
                dirs.add (juce::File (sys));
#endif
            return dirs;
        }
    }

    // =================================================================================
    class BrowserPanel::List final : public juce::Component
    {
    public:
        explicit List (BrowserPanel& o) : owner (o) {}

        void setItems (std::vector<Item> newItems)
        {
            items = std::move (newItems);
            setSize (getWidth(), totalHeight());
            repaint();
        }

        int totalHeight() const
        {
            int h = space::xs;
            for (const auto& i : items)
                h += i.type == Item::Type::header ? sectionHeight : rowHeight;
            return h + space::lg;
        }

        int indexAt (int y) const
        {
            int top = space::xs;
            for (size_t i = 0; i < items.size(); ++i)
            {
                const auto h = items[i].type == Item::Type::header ? sectionHeight : rowHeight;
                if (y >= top && y < top + h)
                    return static_cast<int> (i);
                top += h;
            }
            return -1;
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            int y = space::xs;
            for (size_t i = 0; i < items.size(); ++i)
            {
                const auto& item = items[i];
                const bool isHeader = item.type == Item::Type::header;
                const auto h = isHeader ? sectionHeight : rowHeight;
                auto r = juce::Rectangle<int> (0, y, getWidth(), h);
                y += h;

                if (isHeader)
                {
                    auto text = r.reduced (space::md, 0).withTrimmedTop (6);
                    juce::Path chevron;
                    const auto cx = static_cast<float> (text.getX()) + 4.0f;
                    const auto cy = static_cast<float> (text.getCentreY());
                    if (owner.collapsed[static_cast<size_t> (item.section)])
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
                    continue;
                }

                const bool hovered = static_cast<int> (i) == hover;
                if (hovered)
                {
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (r.reduced (space::xs, 1).toFloat(), size::radiusSmall);
                }

                auto content = r.reduced (space::md, 0);
                content.removeFromLeft (8);
                drawIcon (g, item.icon, content.removeFromLeft (16).withSizeKeepingCentre (16, 16).toFloat(), item.colour);
                content.removeFromLeft (8);
                g.setColour (item.type == Item::Type::folderAction ? colour::textDim : colour::text);
                g.setFont (font (type::label));
                if (item.detail.isNotEmpty())
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (type::caption));
                    g.drawText (item.detail, content, juce::Justification::centredRight, true);
                    content.removeFromRight (static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), item.detail)) + 6);
                    g.setColour (colour::text);
                    g.setFont (font (type::label));
                }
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
            setMouseCursor (i >= 0 && items[static_cast<size_t> (i)].type != Item::Type::header
                                ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::PointingHandCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hover = -1;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            pressed = indexAt (e.y);
            if (pressed < 0)
                return;
            const auto& item = items[static_cast<size_t> (pressed)];
            if (item.type == Item::Type::header)
            {
                auto& flag = owner.collapsed[static_cast<size_t> (item.section)];
                flag = ! flag;
                owner.rebuildItems();
                pressed = -1;
            }
            else if (item.type == Item::Type::folderAction)
            {
                owner.rescan();
                pressed = -1;
            }
            else if (item.type == Item::Type::builtin)
            {
                // Audition the sound.
                previewing = true;
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pressed < 0 || e.getDistanceFromDragStart() < 4)
                return;
            const auto& item = items[static_cast<size_t> (pressed)];
            juce::String description;
            switch (item.type)
            {
                case Item::Type::builtin: description = "builtin:" + item.payload; break;
                case Item::Type::pattern: description = "pattern:" + item.payload; break;
                case Item::Type::plugin:  description = "plugin:" + item.payload; break;
                case Item::Type::audio:   description = "audio:" + item.payload; break;
                case Item::Type::midi:    description = "midi:" + item.payload; break;
                case Item::Type::header:
                case Item::Type::folderAction: return;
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
            const auto i = indexAt (e.y);
            if (i < 0)
                return;
            const auto& item = items[static_cast<size_t> (i)];
            if (item.type == Item::Type::builtin && owner.onAddInstrument)
                owner.onAddInstrument (item.payload);
            else if (item.type == Item::Type::plugin && owner.onAddInstrument)
                owner.onAddInstrument ("plugin:" + item.payload);
            else if (item.type == Item::Type::pattern)
                owner.studio.selectPattern (static_cast<model::Id> (item.payload.getLargeIntValue()));
            else if (item.type == Item::Type::audio && owner.onAddAudio)
                owner.onAddAudio (juce::File (item.payload));
            else if (item.type == Item::Type::midi && owner.onImportMidi)
                owner.onImportMidi (juce::File (item.payload));
        }

        void mouseUp (const juce::MouseEvent&) override { pressed = -1; previewing = false; }

    private:
        BrowserPanel& owner;
        std::vector<Item> items;
        int hover = -1, pressed = -1;
        bool previewing = false;
    };

    // =================================================================================
    BrowserPanel::BrowserPanel (Studio& s) : studio (s)
    {
        list = std::make_unique<List> (*this);
        viewport.setViewedComponent (list.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);

        search.setTextToShowWhenEmpty ("Search library", colour::textFaint);
        search.setFont (font (type::body));
        search.setIndents (28, 7);
        search.onTextChange = [this] { rebuildItems(); };
        search.onEscapeKey = [this] { search.clear(); rebuildItems(); };
        addAndMakeVisible (search);

        studio.addListener (this);
        rescan();
    }

    BrowserPanel::~BrowserPanel()
    {
        studio.removeListener (this);
    }

    void BrowserPanel::rescan()
    {
        pluginFiles.clear();
        for (const auto& dir : pluginFolders())
        {
            if (! dir.isDirectory())
                continue;
            for (const auto& entry : juce::RangedDirectoryIterator (dir, true, "*.vst3;*.clap;*.component;*.lv2",
                                                                     juce::File::findFilesAndDirectories))
            {
                const auto f = entry.getFile();
                // Skip files nested inside a bundle we already listed.
                if (f.getParentDirectory().getParentDirectory().hasFileExtension ("vst3;component;lv2")
                    || f.getParentDirectory().hasFileExtension ("vst3;component;lv2;clap"))
                    continue;
                pluginFiles.push_back (f);
                if (static_cast<int> (pluginFiles.size()) >= maxPluginEntries)
                    break;
            }
        }
        std::sort (pluginFiles.begin(), pluginFiles.end(), [] (const auto& a, const auto& b)
                   { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });

        audioFiles.clear();
        juce::Array<juce::File> audioDirs { studio.userLibraryFolder(), studio.recordingsFolder() };
        for (const auto& extra : extraFolders)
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
        rebuildItems();
    }

    void BrowserPanel::projectChanged()
    {
        rebuildItems();
    }

    void BrowserPanel::rebuildItems()
    {
        const auto filter = search.getText().trim();
        auto matches = [&filter] (const juce::String& s) { return filter.isEmpty() || s.containsIgnoreCase (filter); };

        std::vector<Item> items;
        auto addSection = [&] (int section, int count)
        {
            Item h;
            h.type = Item::Type::header;
            h.section = section;
            h.label = sectionNames[section];
            h.detail = juce::String (count);
            items.push_back (h);
            return ! collapsed[static_cast<size_t> (section)];
        };

        // Instruments
        struct Builtin { const char* label; const char* spec; bool drum; };
        static const Builtin builtins[] {
            { "Kick", "kick", true }, { "Snare", "snare", true }, { "Clap", "clap", true },
            { "Closed hat", "hat", true }, { "Open hat", "openHat", true }, { "Tom", "tom", true },
            { "Bass synth", "synth:bass", false }, { "Keys", "synth:keys", false },
            { "Lead", "synth:lead", false }, { "Pad", "synth:pad", false } };
        std::vector<Item> section;
        for (const auto& b : builtins)
            if (matches (b.label))
            {
                Item i;
                i.type = Item::Type::builtin;
                i.label = b.label;
                i.payload = b.spec;
                i.detail = b.drum ? "drum" : "synth";
                i.icon = b.drum ? icons::drum() : icons::keys();
                i.colour = b.drum ? juce::Colour (model::paletteColour (3)) : juce::Colour (model::paletteColour (0));
                section.push_back (i);
            }
        // General MIDI sounds: a few favourites, and every sound and kit when searching.
        {
            static const int favourites[] { 0, 4, 24, 33, 48, 52, 65, 73, 89 };
            auto addGm = [&] (int bank, int program)
            {
                const auto label = juce::String (model::gm::soundName (bank, program));
                if (! matches (label) && ! (filter.isNotEmpty() && bank == 0 && juce::String (std::string (model::gm::familyName (model::gm::familyOf (program)))).containsIgnoreCase (filter)))
                    return;
                Item i;
                i.type = Item::Type::builtin;
                i.label = label;
                i.payload = "gm:" + juce::String (bank) + ":" + juce::String (program);
                i.detail = bank == model::gm::drumBank ? "kit" : "GM";
                i.icon = bank == model::gm::drumBank ? icons::drum() : icons::keys();
                i.colour = juce::Colour (model::paletteColour (bank == model::gm::drumBank ? 3 : 5));
                section.push_back (i);
            };
            if (filter.isEmpty())
            {
                for (const auto p : favourites)
                    addGm (0, p);
                addGm (model::gm::drumBank, 0);
            }
            else
            {
                for (int p = 0; p < 128; ++p)
                    addGm (0, p);
                for (const auto& kit : model::gm::kits())
                    addGm (model::gm::drumBank, kit.program);
            }
        }
        if (addSection (0, static_cast<int> (section.size())))
            items.insert (items.end(), section.begin(), section.end());

        // Patterns
        section.clear();
        for (const auto& p : studio.project().patterns)
        {
            const auto name = juce::String::fromUTF8 (p.name.c_str());
            if (! matches (name))
                continue;
            Item i;
            i.type = Item::Type::pattern;
            i.label = name;
            i.payload = juce::String (static_cast<juce::int64> (p.id));
            i.detail = juce::String (p.lengthSteps / 16) + (p.lengthSteps == 16 ? " bar" : " bars");
            i.icon = icons::steps();
            i.colour = contentColour (p.colour);
            section.push_back (i);
        }
        if (addSection (1, static_cast<int> (section.size())))
            items.insert (items.end(), section.begin(), section.end());

        // Plugins
        section.clear();
        for (const auto& f : pluginFiles)
        {
            if (! matches (f.getFileName()))
                continue;
            Item i;
            i.type = Item::Type::plugin;
            i.label = f.getFileNameWithoutExtension();
            i.detail = f.getFileExtension().substring (1).toUpperCase();
            i.payload = f.getFullPathName();
            i.icon = icons::plug();
            i.colour = colour::textDim;
            section.push_back (i);
        }
        if (addSection (2, static_cast<int> (section.size())))
        {
            items.insert (items.end(), section.begin(), section.end());
            if (section.empty())
            {
                Item i;
                i.type = Item::Type::folderAction;
                i.label = filter.isEmpty() ? "No plugins found. Rescan" : "No match";
                i.icon = icons::search();
                i.colour = colour::textFaint;
                items.push_back (i);
            }
        }

        // Audio
        section.clear();
        for (const auto& f : audioFiles)
        {
            if (! matches (f.getFileName()))
                continue;
            Item i;
            const bool isMidi = f.hasFileExtension ("mid;midi");
            i.type = isMidi ? Item::Type::midi : Item::Type::audio;
            i.label = f.getFileNameWithoutExtension();
            i.detail = isMidi ? juce::String ("MIDI") : f.getFileExtension().substring (1).toUpperCase();
            i.payload = f.getFullPathName();
            i.icon = isMidi ? icons::piano() : icons::wave();
            i.colour = juce::Colour (model::paletteColour (isMidi ? 4 : 1));
            section.push_back (i);
        }
        if (addSection (3, static_cast<int> (section.size())))
        {
            items.insert (items.end(), section.begin(), section.end());
            Item i;
            i.type = Item::Type::folderAction;
            i.label = section.empty() ? "Put audio or MIDI files in Music/Music Studio. Rescan" : "Rescan library";
            i.icon = icons::folder();
            i.colour = colour::textFaint;
            items.push_back (i);
        }

        list->setSize (viewport.getMaximumVisibleWidth(), list->getHeight());
        list->setItems (std::move (items));
    }

    void BrowserPanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), "Browser");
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
        search.setBounds (r.removeFromTop (44).reduced (space::sm, space::sm));
        viewport.setBounds (r);
        list->setSize (viewport.getMaximumVisibleWidth(), list->totalHeight());
    }
}
