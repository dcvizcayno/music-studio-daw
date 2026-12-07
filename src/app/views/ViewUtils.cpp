#include "ViewUtils.h"

#include <ms/model/GeneralMidi.h>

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
    }

    void showPluginEditor (engine::HostedPlugin* plugin, const juce::String& title)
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
        all[plugin] = std::make_unique<PluginWindow> (title, std::move (editor));
    }

    void closeAllPluginEditors()
    {
        windows().clear();
    }

    void closePluginEditorsExcept (const std::vector<engine::HostedPlugin*>& alive)
    {
        auto& all = windows();
        for (auto it = all.begin(); it != all.end();)
            it = std::find (alive.begin(), alive.end(), it->first) == alive.end() ? all.erase (it) : std::next (it);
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
}
