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

        std::map<engine::HostedPlugin*, juce::String>& windowPaths()
        {
            static std::map<engine::HostedPlugin*, juce::String> p;
            return p;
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

            /** Updates ONLY the DAW-owned header bar and buttons; never touches the third-party editor (UI-06). */
            void refreshHostFrameOnly()
            {
                for (auto* b : { &presetsButton, &saveButton, &storeButton, &swapButton })
                {
                    b->sendLookAndFeelChange();
                    b->repaint();
                }
                repaint (0, 0, getWidth(), barHeight);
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

        engine::PendingPluginLoad pending;
        pending.path = pluginPath;
        pending.name = title;
        pending.stage = "editor";
        if (studio != nullptr)
            pending.song = studio->songTitle();
        const engine::PluginLoadMarker::ScopedGuard editorGuard (
            pluginPath.isNotEmpty() ? engine::PluginLoadMarker::defaultMarkerFile() : juce::File(), pending);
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
        windowPaths()[plugin] = engine::normalizePluginPathKey (pluginPath);
    }

    void closeAllPluginEditors()
    {
        windows().clear();
        windowPaths().clear();
        spares().clear();
    }

    void closePluginEditorsExcept (const std::vector<engine::HostedPlugin*>& alive)
    {
        auto& all = windows();
        auto& paths = windowPaths();
        for (auto it = all.begin(); it != all.end();)
        {
            if (std::find (alive.begin(), alive.end(), it->first) == alive.end())
            {
                paths.erase (it->first);
                it = all.erase (it);
            }
            else
                ++it;
        }
        auto& spare = spares();
        for (auto it = spare.begin(); it != spare.end();)
            it = std::find (alive.begin(), alive.end(), it->first) == alive.end() ? spare.erase (it) : std::next (it);
    }

    void refreshPluginWindowHostFrames()
    {
        auto& all = windows();
        for (auto& [ptr, win] : all)
        {
            if (win == nullptr || ! win->isVisible())
                continue;
            win->setBackgroundColour (ui::colour::panel);
            if (auto* frame = dynamic_cast<PluginFrame*> (win->getContentComponent()))
                frame->refreshHostFrameOnly();
        }
    }

    bool hasOpenPluginEditorForPath (const juce::String& normalizedPathKey)
    {
        if (normalizedPathKey.isEmpty())
            return false;
        const auto& all = windows();
        const auto& paths = windowPaths();
        for (const auto& [ptr, win] : all)
        {
            if (win == nullptr || ! win->isVisible())
                continue;
            if (const auto it = paths.find (ptr); it != paths.end() && it->second == normalizedPathKey)
                return true;
        }
        return false;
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

    void drawTakeLane (juce::Graphics& g, Studio& studio, const model::TakeGroup& group, size_t takeIndex, juce::Rectangle<int> row,
                       const std::function<float (double)>& beatToX)
    {
        const auto& song = studio.project();
        const auto& take = group.takes[takeIndex];
        const bool excluded = model::isTakeExcluded (group, take.id);
        const auto c = excluded ? ui::colour::textFaint : takeColour (takeIndex);
        const auto box = [&] (double from, double to)
        {
            const auto x0 = beatToX (from), x1 = beatToX (to);
            return juce::Rectangle<float> (x0, static_cast<float> (row.getY()) + 4.0f, x1 - x0, static_cast<float> (row.getHeight()) - 8.0f);
        };
        const auto visible = g.getClipBounds().toFloat();
        for (const auto& clip : take.clips)
        {
            const auto area = box (clip.startBeat, clip.endBeat());
            if (area.getRight() < visible.getX() || area.getX() > visible.getRight())
                continue;
            g.setColour (c.withAlpha (excluded ? 0.08f : 0.14f));
            g.fillRoundedRectangle (area, 3.0f);
            if (clip.kind == model::ClipKind::audio)
            {
                if (const auto asset = studio.player().loadAudio (clip.audioFile))
                    drawWaveform (g, *asset, clip, song.tempoAt (clip.startBeat), area.reduced (0.0f, 2.0f), c.withAlpha (excluded ? 0.30f : 0.55f));
            }
            else if (const auto* pattern = song.findPattern (clip.patternId))
            {
                g.setColour (c.withAlpha (0.7f));
                for (const auto& [inst, list] : pattern->notes)
                    for (const auto& n : list)
                    {
                        const auto start = clip.startBeat + n.startBeat - clip.patternOffsetBeats;
                        if (start < clip.startBeat || start >= clip.endBeat())
                            continue;
                        const auto y = area.getBottom() - 3.0f - (static_cast<float> (n.key % 36) / 36.0f) * (area.getHeight() - 6.0f);
                        g.fillRect (beatToX (start), y, std::max (2.0f, beatToX (start + n.lengthBeats) - beatToX (start)), 2.0f);
                    }
            }
        }
        for (const auto& seg : group.comp)
            if (seg.takeId == take.id)
            {
                const auto area = box (seg.fromBeat, seg.toBeat);
                g.setColour (c.withAlpha (0.22f));
                g.fillRoundedRectangle (area, 3.0f);
                g.setColour (c);
                g.drawRoundedRectangle (area.reduced (0.75f), 3.0f, 1.5f);
            }
    }

    void drawWaveform (juce::Graphics& g, const engine::AudioAsset& asset, const model::Clip& clip, double bpm,
                       juce::Rectangle<float> area, juce::Colour c, WaveformOptions options)
    {
        if (asset.channelPeaks[0].empty() || area.getWidth() < 2.0f || area.getHeight() < 2.0f || bpm <= 0.0 || asset.sampleRate <= 0.0)
            return;

        // Viewport-cull horizontal pixels against the current clip bounds so deeply zoomed
        // multi-minute stems only touch pixels actually on screen (ADR-0129).
        const auto clipRect = g.getClipBounds().toFloat();
        const auto totalPx = static_cast<int> (std::ceil (area.getWidth()));
        const auto firstPx = std::max (0, static_cast<int> (std::floor (clipRect.getX() - area.getX())) - 1);
        const auto lastPx = std::min (totalPx, static_cast<int> (std::ceil (clipRect.getRight() - area.getX())) + 1);
        if (lastPx <= firstPx)
            return;

        const auto totalFrames = asset.buffer.getNumSamples();
        const auto numChannels = asset.buffer.getNumChannels();
        const auto numPeaks = static_cast<int> (asset.channelPeaks[0].size());
        const bool hasStereoPeaks = asset.channelPeaks[1].size() == static_cast<size_t> (numPeaks);
        const auto fileSeconds = asset.lengthSeconds();
        const auto clipSeconds = clip.lengthBeats * 60.0 / bpm;
        const auto secondsPerPixel = clipSeconds / static_cast<double> (area.getWidth());
        const auto beatsPerPixel = clip.lengthBeats / static_cast<double> (area.getWidth());
        const auto samplesPerPixel = secondsPerPixel * asset.sampleRate;

        const bool dark = ui::currentLook().dark;
        const float baseAlpha = c.getFloatAlpha();
        const auto peakColour = (dark ? c.brighter (0.45f) : c.darker (0.20f)).withAlpha (std::min (1.0f, baseAlpha * 0.72f));
        const auto rmsColour = (dark ? c.brighter (0.15f) : c.darker (0.45f)).withAlpha (std::min (1.0f, baseAlpha * 0.92f));
        const auto lineColour = (dark ? c.brighter (0.55f) : c.darker (0.35f)).withAlpha (std::min (1.0f, baseAlpha * 0.95f));
        const auto zeroColour = (dark ? ui::colour::text : ui::colour::onContent).withAlpha (0.14f);

        const bool useStereo = options.splitStereo && numChannels >= 2 && area.getHeight() >= 42.0f;
        const int laneCount = useStereo ? 2 : 1;

        auto envelopeAt = [&] (double localBeat) noexcept -> float
        {
            if (! options.applyEnvelope)
                return 1.0f;
            float env = clip.gain;
            if (clip.fadeInBeats > 1.0e-6 && localBeat < clip.fadeInBeats)
                env *= model::fadeCurve (clip.fadeInShape, localBeat / clip.fadeInBeats);
            if (clip.fadeOutBeats > 1.0e-6 && localBeat > clip.lengthBeats - clip.fadeOutBeats)
                env *= model::fadeCurve (clip.fadeOutShape, (clip.lengthBeats - localBeat) / clip.fadeOutBeats);
            if (options.crossfadeInBeats > 1.0e-6 && localBeat < options.crossfadeInBeats)
                env *= model::crossfadeCurve (localBeat / options.crossfadeInBeats);
            if (options.crossfadeOutBeats > 1.0e-6 && localBeat > clip.lengthBeats - options.crossfadeOutBeats)
                env *= model::crossfadeCurve ((clip.lengthBeats - localBeat) / options.crossfadeOutBeats);
            return std::max (0.0f, env);
        };

        auto readSample = [&] (int lane, int frame) noexcept -> float
        {
            if (frame < 0 || frame >= totalFrames || numChannels <= 0)
                return 0.0f;
            if (useStereo)
                return asset.buffer.getSample (lane, frame);
            if (numChannels == 1)
                return asset.buffer.getSample (0, frame);
            return 0.5f * (asset.buffer.getSample (0, frame) + asset.buffer.getSample (1, frame));
        };

        // Divider between L and R lanes when stereo-split.
        if (useStereo)
        {
            g.setColour (zeroColour.withMultipliedAlpha (1.3f));
            g.fillRect (area.getX() + static_cast<float> (firstPx), area.getCentreY() - 0.5f,
                        static_cast<float> (lastPx - firstPx), 1.0f);
        }

        const bool samplePolyline = totalFrames > 0 && samplesPerPixel < 2.0;
        const bool directSamples = totalFrames > 0 && samplesPerPixel < static_cast<double> (engine::AudioAsset::framesPerPeak);

        for (int lane = 0; lane < laneCount; ++lane)
        {
            const float laneH = useStereo ? (area.getHeight() - 2.0f) * 0.5f : area.getHeight();
            const float laneTop = area.getY() + static_cast<float> (lane) * (laneH + 2.0f);
            const float mid = laneTop + laneH * 0.5f;
            const float halfH = std::max (1.0f, laneH * 0.5f - 0.5f);

            // Subtle zero-crossing hairline.
            g.setColour (zeroColour);
            g.fillRect (area.getX() + static_cast<float> (firstPx), mid - 0.5f,
                        static_cast<float> (lastPx - firstPx), 1.0f);

            if (samplePolyline)
            {
                // Deep sample-level zoom: smooth connected polyline (+ dots below 0.25 smp/px).
                juce::Path poly;
                bool started = false;
                const bool showDots = samplesPerPixel < 0.25;
                std::vector<juce::Point<float>> dots;
                if (showDots)
                    dots.reserve (static_cast<size_t> (lastPx - firstPx));

                const double startSec = clip.audioOffsetSeconds + firstPx * secondsPerPixel;
                const double endSec = clip.audioOffsetSeconds + lastPx * secondsPerPixel;
                if (fileSeconds > 0.0)
                {
                    const auto firstSample = static_cast<int> (std::floor (startSec * asset.sampleRate));
                    const auto lastSample = static_cast<int> (std::ceil (endSec * asset.sampleRate));
                    for (int s = firstSample; s <= lastSample; ++s)
                    {
                        const double sec = static_cast<double> (s) / asset.sampleRate;
                        const double relSec = sec - clip.audioOffsetSeconds;
                        const double localBeat = relSec * bpm / 60.0;
                        int srcIdx = s;
                        if (clip.loop && totalFrames > 0)
                            srcIdx = ((s % totalFrames) + totalFrames) % totalFrames;
                        if (srcIdx < 0 || srcIdx >= totalFrames)
                        {
                            started = false;
                            continue;
                        }
                        const float x = area.getX() + static_cast<float> (relSec / secondsPerPixel);
                        const float env = envelopeAt (localBeat);
                        const float v = std::clamp (readSample (lane, srcIdx) * env, -1.0f, 1.0f);
                        const float y = mid - v * halfH;
                        if (! started) { poly.startNewSubPath (x, y); started = true; }
                        else poly.lineTo (x, y);
                        if (showDots)
                            dots.emplace_back (x, y);
                    }
                }
                g.setColour (lineColour);
                g.strokePath (poly, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                if (showDots && ! dots.empty())
                {
                    for (const auto& pt : dots)
                        g.fillEllipse (pt.x - 1.5f, pt.y - 1.5f, 3.0f, 3.0f);
                }
                continue;
            }

            const auto& ch0Peaks = asset.channelPeaks[0];
            const auto& ch1Peaks = asset.channelPeaks[1];

            const int cols = lastPx - firstPx;
            std::vector<float> topY (static_cast<size_t> (cols), mid);
            std::vector<float> botY (static_cast<size_t> (cols), mid);
            std::vector<float> rmsH (static_cast<size_t> (cols), 0.0f);
            std::vector<uint8_t> valid (static_cast<size_t> (cols), 0);
            std::vector<uint8_t> clipped (static_cast<size_t> (cols), 0);

            for (int px = firstPx; px < lastPx; ++px)
            {
                auto t0 = clip.audioOffsetSeconds + px * secondsPerPixel;
                if (clip.loop && fileSeconds > 0.0)
                    t0 = std::fmod (t0, fileSeconds);
                if (t0 < 0.0 || (! clip.loop && fileSeconds > 0.0 && t0 >= fileSeconds))
                    continue;
                const auto t1 = t0 + secondsPerPixel;

                float lo = 0.0f, hi = 0.0f, rms = 0.0f;
                if (directSamples)
                {
                    auto s0 = std::max (0, static_cast<int> (t0 * asset.sampleRate));
                    auto s1 = std::min (totalFrames, std::max (s0 + 1, static_cast<int> (t1 * asset.sampleRate)));
                    if (s0 >= totalFrames)
                        continue;
                    double sumSq = 0.0;
                    for (int s = s0; s < s1; ++s)
                    {
                        const float v = readSample (lane, s);
                        lo = std::min (lo, v);
                        hi = std::max (hi, v);
                        sumSq += static_cast<double> (v) * v;
                    }
                    rms = static_cast<float> (std::sqrt (sumSq / std::max (1, s1 - s0)));
                }
                else
                {
                    auto p0 = std::max (0, static_cast<int> (t0 * asset.sampleRate / engine::AudioAsset::framesPerPeak));
                    auto p1 = std::min (numPeaks, std::max (p0 + 1, static_cast<int> (t1 * asset.sampleRate / engine::AudioAsset::framesPerPeak)));
                    if (p0 >= numPeaks)
                        continue;
                    double rmsSq = 0.0;
                    if (useStereo && hasStereoPeaks)
                    {
                        const auto& vec = lane == 0 ? ch0Peaks : ch1Peaks;
                        for (int p = p0; p < p1; ++p)
                        {
                            const auto& st = vec[static_cast<size_t> (p)];
                            lo = std::min (lo, st.lo());
                            hi = std::max (hi, st.hi());
                            const double r = st.rms();
                            rmsSq += r * r;
                        }
                    }
                    else if (hasStereoPeaks)
                    {
                        // Combined stereo envelope on compact tracks: keeps hard-panned content clearly visible.
                        for (int p = p0; p < p1; ++p)
                        {
                            const auto& l = ch0Peaks[static_cast<size_t> (p)];
                            const auto& r = ch1Peaks[static_cast<size_t> (p)];
                            lo = std::min (lo, std::min (l.lo(), r.lo()));
                            hi = std::max (hi, std::max (l.hi(), r.hi()));
                            const double rl = l.rms(), rr = r.rms();
                            rmsSq += 0.5 * (rl * rl + rr * rr);
                        }
                    }
                    else
                    {
                        for (int p = p0; p < p1; ++p)
                        {
                            const auto& st = ch0Peaks[static_cast<size_t> (p)];
                            lo = std::min (lo, st.lo());
                            hi = std::max (hi, st.hi());
                            const double r = st.rms();
                            rmsSq += r * r;
                        }
                    }
                    rms = static_cast<float> (std::sqrt (rmsSq / std::max (1, p1 - p0)));
                }

                const float env = envelopeAt ((static_cast<double> (px) + 0.5) * beatsPerPixel);
                lo *= env;
                hi *= env;
                rms *= env;

                const auto ci = static_cast<size_t> (px - firstPx);
                valid[ci] = 1;
                if (options.showClipCaps && (hi > 1.0f || lo < -1.0f))
                    clipped[ci] = 1;
                topY[ci] = mid - std::min (1.0f, hi) * halfH;
                botY[ci] = mid - std::max (-1.0f, lo) * halfH;
                if (botY[ci] - topY[ci] < 1.0f)
                {
                    topY[ci] = mid - 0.5f;
                    botY[ci] = mid + 0.5f;
                }
                rmsH[ci] = std::min (1.0f, rms) * halfH;
            }

            // Pass 1: Peak silhouette.
            g.setColour (peakColour);
            for (int i = 0; i < cols; ++i)
            {
                if (! valid[static_cast<size_t> (i)])
                    continue;
                const float x = area.getX() + static_cast<float> (firstPx + i);
                g.fillRect (x, topY[static_cast<size_t> (i)], 1.0f, botY[static_cast<size_t> (i)] - topY[static_cast<size_t> (i)]);
            }

            // Pass 2: Richer inner RMS core (immediately shows loudness density vs transients).
            if (laneH >= 14.0f)
            {
                g.setColour (rmsColour);
                for (int i = 0; i < cols; ++i)
                {
                    const auto idx = static_cast<size_t> (i);
                    if (! valid[idx] || rmsH[idx] < 0.75f)
                        continue;
                    const float x = area.getX() + static_cast<float> (firstPx + i);
                    g.fillRect (x, mid - rmsH[idx], 1.0f, rmsH[idx] * 2.0f);
                }
            }

            // Pass 3: Clip-overload warning caps when clip.gain drives peaks past 0 dBFS.
            if (options.showClipCaps)
            {
                g.setColour (ui::colour::danger.withAlpha (0.9f));
                for (int i = 0; i < cols; ++i)
                {
                    if (! clipped[static_cast<size_t> (i)])
                        continue;
                    const float x = area.getX() + static_cast<float> (firstPx + i);
                    g.fillRect (x, laneTop, 1.0f, 2.0f);
                    g.fillRect (x, laneTop + laneH - 2.0f, 1.0f, 2.0f);
                }
            }
        }

        // Audio loop-cycle seams: subtle vertical marks where a looping audio clip wraps.
        if (clip.loop && options.showLoopSeams && fileSeconds > 1.0e-4)
        {
            const double firstCycle = std::floor (clip.audioOffsetSeconds / fileSeconds) + 1.0;
            g.setColour (zeroColour.withMultipliedAlpha (2.2f));
            for (double k = firstCycle;; ++k)
            {
                const double relSec = k * fileSeconds - clip.audioOffsetSeconds;
                if (relSec >= clipSeconds - 1.0e-6)
                    break;
                const float x = area.getX() + static_cast<float> (relSec / secondsPerPixel);
                if (x < clipRect.getX() - 2.0f)
                    continue;
                if (x > clipRect.getRight() + 2.0f)
                    break;
                for (float y = area.getY(); y < area.getBottom(); y += 5.0f)
                    g.fillRect (x, y, 1.0f, std::min (2.5f, area.getBottom() - y));
            }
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
                             std::function<void (juce::String, juce::String)> plugin,
                             const engine::PluginPolicy* policy)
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
            if (! e->usable())
                continue;
            if (policy != nullptr && ! policy->isVisibleInPickers (e->path, e->stableId))
                continue;
            if (++count > 40)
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
