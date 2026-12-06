#include "ViewUtils.h"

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
}
