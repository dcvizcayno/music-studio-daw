#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>

namespace ms::app
{
    /** "Add effect" with search (ADR-0042): type to filter the built-in effects by name or
        description, Up/Down and Enter to pick, or browse for a plugin file. Opens as a call-out. */
    class EffectPicker final : public juce::Component, private juce::KeyListener
    {
    public:
        struct Choice
        {
            std::optional<dsp::EffectType> builtIn;   ///< a built-in effect
            juce::String pluginPath;                  ///< a scanned plugin effect (ADR-0050)
            /** Neither: browse for a plugin file. */
            [[nodiscard]] bool browse() const { return ! builtIn && pluginPath.isEmpty(); }
        };

        /** Scanned plugin effects from `plugins` (when given) are listed after the built-in ones. */
        explicit EffectPicker (std::function<void (Choice)> onPick, const engine::PluginCatalog* plugins = nullptr,
                               const engine::PluginPolicy* policy = nullptr);
        ~EffectPicker() override;

        static void open (juce::Component& anchor, juce::Rectangle<int> areaInAnchor, std::function<void (Choice)> onPick,
                          const engine::PluginCatalog* plugins = nullptr,
                          const engine::PluginPolicy* policy = nullptr);

        static constexpr int maxPluginRows = 6;

        /** Built-in effects whose name or description contains every word of `query`, in
            catalogue order (names that start with the query first). */
        [[nodiscard]] static std::vector<dsp::EffectType> matching (const juce::String& query);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        bool keyPressed (const juce::KeyPress&, juce::Component*) override;
        void refilter();
        void pick (int row);
        [[nodiscard]] int rowAt (juce::Point<int>) const;
        [[nodiscard]] juce::Rectangle<int> rowBounds (int row) const;
        [[nodiscard]] int rowCount() const { return static_cast<int> (shown.size() + shownPlugins.size()) + 1; }   // + "Plugin file..."

        std::function<void (Choice)> onPick;
        juce::TextEditor search;
        std::vector<dsp::EffectType> shown;
        const engine::PluginCatalog* catalog = nullptr;
        const engine::PluginPolicy* pluginPolicy = nullptr;
        std::vector<engine::PluginEntry> shownPlugins;
        int pluginMatches = 0;   // all matches, shownPlugins holds the first few
        int selected = 0, hover = -1;
        bool done = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectPicker)
    };
}
