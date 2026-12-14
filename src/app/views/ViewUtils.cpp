#include "ViewUtils.h"

#include <ms/model/GeneralMidi.h>
#include <ms/model/Routing.h>
#include <ms/dsp/Effects.h>

#include <set>

#include <cmath>
#include <map>

namespace ms::app
{
    namespace
    {
        std::map<engine::HostedPlugin*, std::unique_ptr<PluginWindow>>& windows()
        {
            static std::map<engine::HostedPlugin*, std::unique_ptr<PluginWindow>> w;
            return w;
        }

        /** Each plugin's spare state (FL's "store in spare state"), while its window exists. */
        std::map<engine::HostedPlugin*, std::vector<std::uint8_t>>& spares()
        {
            static std::map<engine::HostedPlugin*, std::vector<std::uint8_t>> s;
            return s;
        }

        /** The preset bar above a plugin's own editor (ADR-0066). */
        class PluginFrame final : public juce::Component, private juce::ComponentListener
        {
        public:
            static constexpr int barHeight = 40;
            static constexpr int minWidth = 440;

            PluginFrame (engine::HostedPlugin& p, std::unique_ptr<juce::Component> ed, Studio& s, const juce::String& path)
                : plugin (p), editor (std::move (ed)), studio (s), pluginPath (path)
            {
                const auto info = plugin.info();
                pluginName = info.name.empty() ? juce::File (path).getFileNameWithoutExtension() : juce::String (info.name);
                pluginFormat = info.format;
                instrument = info.isInstrument;

                for (auto* b : { &presetsButton, &saveButton, &storeButton, &swapButton })
                    addAndMakeVisible (b);
                presetsButton.setTooltip ("Load a preset saved for this plugin");
                saveButton.setTooltip ("Save these settings as a preset; it shows in the browser under Presets");
                storeButton.setTooltip ("Keep a copy of these settings as the spare, to come back to or compare");
                swapButton.setTooltip ("Swap the settings with the spare: press again to swap back");
                presetsButton.onClick = [this] { showPresets(); };
                saveButton.onClick = [this] { askPresetName(); };
                storeButton.onClick = [this] { storeSpare(); };
                swapButton.onClick = [this] { swapWithSpare(); };
                updateButtons();

                addAndMakeVisible (*editor);
                editor->addComponentListener (this);
                fitToEditor();
            }

            ~PluginFrame() override
            {
                editor->removeComponentListener (this);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (ui::colour::panel);
                auto bar = getLocalBounds().removeFromTop (barHeight);
                g.setColour (ui::colour::raised);
                g.fillRect (bar);
                g.setColour (ui::colour::hairline);
                g.fillRect (bar.removeFromBottom (1));
            }

            void resized() override
            {
                auto bar = getLocalBounds().removeFromTop (barHeight).reduced (ui::space::sm, 6);
                presetsButton.setBounds (bar.removeFromLeft (84));
                bar.removeFromLeft (ui::space::xs);
                saveButton.setBounds (bar.removeFromLeft (100));
                swapButton.setBounds (bar.removeFromRight (124));
                bar.removeFromRight (ui::space::xs);
                storeButton.setBounds (bar.removeFromRight (100));
                editor->setTopLeftPosition (0, barHeight);
            }

        private:
            void componentMovedOrResized (juce::Component&, bool, bool wasResized) override
            {
                if (wasResized)
                    fitToEditor();
            }

            void fitToEditor()
            {
                setSize (std::max (minWidth, editor->getWidth()), editor->getHeight() + barHeight);
            }

            void updateButtons()
            {
                swapButton.setEnabled (spares().count (&plugin) > 0);
            }

            void showPresets()
            {
                const auto list = browser::findPresets (studio.presetsFolder(), pluginPath);
                juce::PopupMenu menu;
                if (list.empty())
                    menu.addItem ("No presets for " + pluginName + " yet", false, false, [] {});
                for (const auto& p : list)
                    menu.addItem (p.name, [this, file = p.file] { loadPreset (file); });
                menu.addSeparator();
                menu.addItem ("Show presets folder", [folder = studio.presetsFolder()]
                              {
                                  (void) folder.createDirectory();
                                  folder.revealToUser();
                              });
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetsButton));
            }

            void loadPreset (const juce::File& file)
            {
                std::vector<std::uint8_t> state;
                juce::String error;
                const auto preset = browser::readPreset (file, state, error);
                if (! preset)
                    studio.setMessage (error);
                else if (! plugin.loadState (state))
                    studio.setMessage (pluginName + " refused the preset " + preset->name + ".");
                else
                {
                    studio.syncPluginStates();
                    studio.setMessage ("Preset " + preset->name + " loaded.");
                }
            }

            void askPresetName()
            {
                auto* box = new juce::AlertWindow ("Save preset", "Save " + pluginName + "'s settings as a preset. It shows in the browser under Presets.",
                                                   juce::MessageBoxIconType::NoIcon, this);
                box->addTextEditor ("name", "", "Name");
                box->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
                box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                box->enterModalState (true, juce::ModalCallbackFunction::create (
                                                [safe = juce::Component::SafePointer<PluginFrame> (this), box] (int result)
                                                {
                                                    if (result == 1 && safe != nullptr)
                                                        safe->savePreset (box->getTextEditorContents ("name").trim());
                                                }),
                                      true);
            }

            void savePreset (const juce::String& name)
            {
                if (name.isEmpty())
                {
                    studio.setMessage ("The preset needs a name.");
                    return;
                }
                const auto target = studio.presetsFolder().getChildFile (browser::safeFileName (pluginName))
                                        .getChildFile (browser::safeFileName (name) + browser::Preset::extension);
                if (target.existsAsFile())
                {
                    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Replace preset?",
                                                        "A preset named " + name + " already exists for " + pluginName + ".", "Replace", "Cancel", this,
                                                        juce::ModalCallbackFunction::create (
                                                            [safe = juce::Component::SafePointer<PluginFrame> (this), name] (int ok)
                                                            {
                                                                if (ok != 0 && safe != nullptr)
                                                                    safe->writePreset (name);
                                                            }));
                    return;
                }
                writePreset (name);
            }

            void writePreset (const juce::String& name)
            {
                std::vector<std::uint8_t> state;
                if (! plugin.saveState (state))
                {
                    studio.setMessage (pluginName + " cannot save its settings.");
                    return;
                }
                browser::Preset meta;
                meta.name = name;
                meta.pluginName = pluginName;
                meta.pluginPath = pluginPath;
                meta.pluginFormat = pluginFormat;
                meta.instrument = instrument;
                juce::String error;
                if (browser::savePreset (studio.presetsFolder(), meta, state, error) == juce::File())
                {
                    studio.setMessage (error);
                    return;
                }
                studio.setMessage ("Saved the preset " + name + ".");
                studio.saveBrowserLibrary();   // the browser lists it
            }

            void storeSpare()
            {
                std::vector<std::uint8_t> state;
                if (! plugin.saveState (state))
                {
                    studio.setMessage (pluginName + " cannot save its settings.");
                    return;
                }
                spares()[&plugin] = std::move (state);
                updateButtons();
                studio.setMessage ("Stored these settings as the spare. Swap with spare compares them.");
            }

            void swapWithSpare()
            {
                const auto it = spares().find (&plugin);
                if (it == spares().end())
                    return;
                std::vector<std::uint8_t> now;
                if (! plugin.saveState (now))
                {
                    studio.setMessage (pluginName + " cannot save its settings.");
                    return;
                }
                if (! plugin.loadState (it->second))
                {
                    studio.setMessage (pluginName + " refused the spare settings.");
                    return;
                }
                it->second = std::move (now);
                studio.syncPluginStates();
                studio.setMessage ("Swapped with the spare settings. Press again to swap back.");
            }

            engine::HostedPlugin& plugin;
            std::unique_ptr<juce::Component> editor;
            Studio& studio;
            juce::String pluginPath, pluginName, pluginFormat;
            bool instrument = false;
            juce::TextButton presetsButton { "Presets" }, saveButton { "Save preset" }, storeButton { "Store spare" },
                swapButton { "Swap with spare" };
        };
    }

    void showPluginEditor (engine::HostedPlugin* plugin, const juce::String& title, Studio* studio, const juce::String& pluginPath)
    {
        if (plugin == nullptr)
            return;
        auto& all = windows();
        if (auto it = all.find (plugin); it != all.end() && it->second->getContentComponent() != nullptr)
        {
            it->second->setVisible (true);
            it->second->toFront (true);
            return;
        }

        auto editor = plugin->createEditor();
        if (editor == nullptr)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title, "This plugin has no editor window.");
            return;
        }
        std::unique_ptr<juce::Component> content;
        if (studio != nullptr)
            content = std::make_unique<PluginFrame> (*plugin, std::move (editor), *studio, pluginPath);
        else
            content = std::move (editor);
        all[plugin] = std::make_unique<PluginWindow> (title, std::move (content));
    }

    void closeAllPluginEditors()
    {
        windows().clear();
        spares().clear();
    }

    void closePluginEditorsExcept (const std::vector<engine::HostedPlugin*>& alive)
    {
        auto& all = windows();
        for (auto it = all.begin(); it != all.end();)
            it = std::find (alive.begin(), alive.end(), it->first) == alive.end() ? all.erase (it) : std::next (it);
        auto& spare = spares();
        for (auto it = spare.begin(); it != spare.end();)
            it = std::find (alive.begin(), alive.end(), it->first) == alive.end() ? spare.erase (it) : std::next (it);
    }

    void addGeneralMidiItems (juce::PopupMenu& menu, int firstId, int currentBank, int currentProgram)
    {
        for (int family = 0; family < 16; ++family)
        {
            juce::PopupMenu sub;
            bool holdsCurrent = false;
            for (int p = family * 8; p < family * 8 + 8; ++p)
            {
                const bool ticked = currentBank == 0 && currentProgram == p;
                holdsCurrent = holdsCurrent || ticked;
                sub.addItem (firstId + p, juce::String (p + 1) + "  " + juce::String (std::string (model::gm::programName (p))), true, ticked);
            }
            menu.addSubMenu (juce::String (std::string (model::gm::familyName (family))), sub, true, nullptr, holdsCurrent);
        }
        juce::PopupMenu kits;
        bool kitCurrent = false;
        for (const auto& kit : model::gm::kits())
        {
            const bool ticked = currentBank == model::gm::drumBank && currentProgram == kit.program;
            kitCurrent = kitCurrent || ticked;
            kits.addItem (firstId + 128 + kit.program, juce::String (std::string (kit.name)), true, ticked);
        }
        menu.addSeparator();
        menu.addSubMenu ("Drum kits", kits, true, nullptr, kitCurrent);
    }

    std::optional<std::pair<int, int>> generalMidiChoice (int r, int firstId) noexcept
    {
        if (r >= firstId && r < firstId + 128)
            return std::pair { 0, r - firstId };
        if (r >= firstId + 128 && r < firstId + 256)
            return std::pair { model::gm::drumBank, r - firstId - 128 };
        return std::nullopt;
    }

    void drawWaveform (juce::Graphics& g, const engine::AudioAsset& asset, const model::Clip& clip, double bpm,
                       juce::Rectangle<float> area, juce::Colour c)
    {
        if (asset.peaks.empty() || area.getWidth() < 2.0f)
            return;

        const auto numPeaks = static_cast<int> (asset.peaks.size() / 2);
        const auto secondsPerPixel = (clip.lengthBeats * 60.0 / bpm) / area.getWidth();
        const auto mid = area.getCentreY();
        const auto halfH = area.getHeight() * 0.5f;

        juce::Path wave;
        g.setColour (c.brighter (0.5f).withAlpha (0.85f));
        for (int px = 0; px < static_cast<int> (area.getWidth()); ++px)
        {
            auto t0 = clip.audioOffsetSeconds + px * secondsPerPixel;
            if (clip.loop && asset.lengthSeconds() > 0.0)   // a looping clip draws its file again and again
                t0 = std::fmod (t0, asset.lengthSeconds());
            const auto t1 = t0 + secondsPerPixel;
            auto p0 = static_cast<int> (t0 * asset.sampleRate / engine::AudioAsset::framesPerPeak);
            auto p1 = std::max (p0 + 1, static_cast<int> (t1 * asset.sampleRate / engine::AudioAsset::framesPerPeak));
            if (p0 >= numPeaks)
                break;
            p1 = std::min (p1, numPeaks);
            float lo = 0.0f, hi = 0.0f;
            for (int p = p0; p < p1; ++p)
            {
                lo = std::min (lo, asset.peaks[static_cast<size_t> (p) * 2]);
                hi = std::max (hi, asset.peaks[static_cast<size_t> (p) * 2 + 1]);
            }
            lo *= clip.gain;
            hi *= clip.gain;
            const auto x = area.getX() + static_cast<float> (px);
            g.fillRect (x, mid - std::min (1.0f, hi) * halfH, 1.0f, std::max (1.0f, (std::min (1.0f, hi) - std::max (-1.0f, lo)) * halfH));
        }
    }

    juce::Colour partColour (const model::Project& song, int channel, juce::Colour fallback)
    {
        if (channel <= 0)
            return fallback;
        for (const auto& i : song.instruments)
            if (i.mixerChannel == channel)
                return ui::contentColour (i.colour);
        for (const auto& t : song.tracks)
            if (t.mixerChannel == channel && t.kind != model::TrackKind::folder)
                return ui::contentColour (t.colour);
        return fallback;
    }

    int makeEffectsBus (model::Project& song, const std::string& effectType, const std::string& label)
    {
        const auto bus = model::routing::addEffectsBus (song, effectType, label);
        if (bus < 0)
            return bus;
        const auto t = dsp::effectTypeFromString (effectType);
        if (t && dsp::paramIndex (*t, "mix") < 0)
            song.mixer[static_cast<size_t> (bus)].effects.back().params.erase ("mix");   // no wet/dry on this effect
        return bus;
    }

    void addEffectsBusItems (juce::PopupMenu& menu, const engine::PluginCatalog* plugins,
                             std::function<void (std::string, std::string)> builtIn,
                             std::function<void (juce::String, juce::String)> plugin)
    {
        std::set<std::string> sendKinds;
        for (const auto& [type, label] : effectsBusKinds())
        {
            sendKinds.insert (type);
            menu.addItem (label, [builtIn, type = type, label = label] { builtIn (type, label); });
        }
        juce::PopupMenu others;
        for (const auto t : dsp::allEffectTypes)
            if (const std::string id = dsp::toString (t); sendKinds.count (id) == 0)
                others.addItem (dsp::displayName (t), [builtIn, id, name = std::string (dsp::displayName (t))] { builtIn (id, name); });
        menu.addSubMenu ("Other effects", others);
        if (plugins == nullptr || ! plugin)
            return;
        juce::PopupMenu pluginMenu;
        int count = 0;
        for (const auto* e : plugins->search ({}, false))
        {
            if (! e->usable() || ++count > 40)
                break;
            pluginMenu.addItem (e->name, [plugin, path = e->path, name = e->name] { plugin (path, name); });
        }
        if (count > 0)
            menu.addSubMenu ("Plugin", pluginMenu);
    }

    namespace
    {
        juce::Component::SafePointer<juce::Component>& mainWindowSlot()
        {
            static juce::Component::SafePointer<juce::Component> w;
            return w;
        }
    }

    void setAppMainWindow (juce::Component* mainWindow) noexcept
    {
        mainWindowSlot() = mainWindow;
    }

    juce::Component* appMainWindow() noexcept
    {
        return mainWindowSlot().getComponent();
    }

    juce::Rectangle<int> activeMonitorArea (const juce::Component* anchor)
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const juce::Component* ref = appMainWindow();
        if (ref == nullptr && anchor != nullptr)
            ref = anchor->getTopLevelComponent();
        if (ref != nullptr)
        {
            const auto bounds = ref->getScreenBounds();
            if (! bounds.isEmpty())
                if (const auto* d = displays.getDisplayForPoint (bounds.getCentre().toFloat()))
                    return d->userBounds.toNearestInt();
        }
        if (const auto* primary = displays.getPrimaryDisplay())
            return primary->userBounds.toNearestInt();
        return displays.getTotalBounds (true);
    }

    void centreWindowOnActiveMonitor (juce::Component& window, const juce::Component* anchor, int cascadeIndex)
    {
        const auto monitor = activeMonitorArea (anchor);
        const int step = std::max (0, cascadeIndex) * 24;
        const int w = window.getWidth();
        const int h = window.getHeight();
        const int x = juce::jlimit (monitor.getX(), std::max (monitor.getX(), monitor.getRight() - w),
                                    monitor.getCentreX() - w / 2 + step);
        const int y = juce::jlimit (monitor.getY(), std::max (monitor.getY(), monitor.getBottom() - h),
                                    monitor.getCentreY() - h / 2 + step);
        window.setTopLeftPosition (x, y);
    }

    juce::DialogWindow* launchDialogOnActiveMonitor (juce::DialogWindow::LaunchOptions& options, const juce::Component* anchor)
    {
        if (options.componentToCentreAround == nullptr)
            options.componentToCentreAround = appMainWindow();
        auto* dialog = options.launchAsync();
        if (dialog != nullptr)
            centreWindowOnActiveMonitor (*dialog, anchor);
        return dialog;
    }

    void askToRenamePattern (Studio& studio, model::Id patternId)
    {
        const auto* p = studio.project().findPattern (patternId);
        if (p == nullptr)
            return;
        auto* box = new juce::AlertWindow ("Rename pattern", {}, juce::MessageBoxIconType::NoIcon);
        box->addTextEditor ("name", juce::String::fromUTF8 (p->name.c_str()));
        box->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*box);
        box->enterModalState (true, juce::ModalCallbackFunction::create ([&studio, box, patternId] (int r)
        {
            const auto name = box->getTextEditorContents ("name").trim();
            if (r != 1 || name.isEmpty())
                return;
            if (auto* pattern = studio.project().findPattern (patternId); pattern != nullptr && pattern->name != name.toStdString())
            {
                studio.checkpoint();
                pattern->name = name.toStdString();
                studio.changed();
            }
        }), true);
    }
}
