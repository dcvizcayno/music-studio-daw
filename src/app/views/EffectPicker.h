#pragma once

#include "../Theme.h"

#include <ms/dsp/Effects.h>
#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginPolicy.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
#include <vector>

namespace ms::app
{
    /** "Add effect" with search and scrollable results (ADR-0042, ADR-0167): type to filter
        built-in effects and every eligible third-party plugin by name, vendor, format or
        description, browse with wheel/scrollbar or keyboard, or explicitly open a plugin file.
        Opens as a host-bounded asynchronous call-out shared by MixerView and FloatingStrip. */
    class EffectPicker final : public juce::Component,
                               private juce::ListBoxModel,
                               private juce::KeyListener,
                               private juce::ComponentListener
    {
    public:
        struct Choice
        {
            std::optional<dsp::EffectType> builtIn;   ///< a built-in effect
            juce::String pluginPath;                  ///< a scanned plugin effect (ADR-0050)
            /** Neither: browse for a plugin file. */
            [[nodiscard]] bool browse() const { return ! builtIn && pluginPath.isEmpty(); }
        };

        /** One displayable row in the scrollable results list (built-in or eligible plugin). */
        struct Item
        {
            std::optional<dsp::EffectType> builtIn;
            engine::PluginEntry plugin;
            juce::String stableKey;   ///< unique identity across filtering & duplicate display names

            [[nodiscard]] bool isBuiltIn() const noexcept { return builtIn.has_value(); }
            [[nodiscard]] juce::String displayTitle() const
            {
                return builtIn ? juce::String (dsp::displayName (*builtIn)) : plugin.name;
            }
        };

        /** Computed popup geometry in the top-level host's local coordinate space. */
        struct PopupLayout
        {
            int contentWidth = 320;
            int contentHeight = 400;
            int rowHeight = 40;
            bool compact = false;
            bool repositionedWithinHost = false;
            juce::Rectangle<int> effectiveAnchorInHost;
        };

        static constexpr int preferredWidth = 320;
        static constexpr int normalMaxHeight = 600;
        static constexpr int normalRowHeight = 40;
        static constexpr int compactRowHeight = 34;

        /** Scanned plugin effects from `plugins` (when given) are listed after the built-in ones,
            filtered through `policy` (when given) with no artificial row cap. */
        explicit EffectPicker (std::function<void (Choice)> onPick, const engine::PluginCatalog* plugins = nullptr,
                               const engine::PluginPolicy* policy = nullptr);
        ~EffectPicker() override;

        static void open (juce::Component& anchor, juce::Rectangle<int> areaInAnchor, std::function<void (Choice)> onPick,
                          const engine::PluginCatalog* plugins = nullptr,
                          const engine::PluginPolicy* policy = nullptr);

        /** Pure geometry solver used both at open time and on host resize / scale changes. */
        [[nodiscard]] static PopupLayout computePopupLayout (juce::Rectangle<int> hostBounds,
                                                             juce::Rectangle<int> anchorInHost,
                                                             int itemCount,
                                                             int callOutBorder = 20,
                                                             int arrowSize = 16) noexcept;

        /** Built-in effects whose name or description contains every word of `query`, in
            catalogue order (names that start with the query first). */
        [[nodiscard]] static std::vector<dsp::EffectType> matching (const juce::String& query);

        // Layout & interaction helpers (also used by automated UI regression tests).
        void attachHost (juce::Component* host, juce::Component* anchor, juce::Rectangle<int> areaInAnchor);
        void recalculateLayout();
        void setQuery (const juce::String& query);
        void setInvokeAsync (bool async) noexcept { invokeAsync = async; }
        void scrollToRow (int row);
        bool activateSelection();
        bool activateFileButton();
        bool handleKey (const juce::KeyPress&, juce::Component* target);
        void dismissWithoutPicking();

        [[nodiscard]] int resultCount() const noexcept { return static_cast<int> (items.size()); }
        [[nodiscard]] const Item* itemAt (int row) const noexcept;
        [[nodiscard]] int selectedRow() const noexcept { return selected; }
        [[nodiscard]] int hoveredRow() const noexcept { return hover; }
        [[nodiscard]] bool isCompactLayout() const noexcept { return compact; }
        [[nodiscard]] bool isScrollableOverflow() const noexcept;
        [[nodiscard]] juce::TextEditor& searchEditor() noexcept { return search; }
        [[nodiscard]] juce::ListBox& resultsList() noexcept { return list; }
        [[nodiscard]] juce::TextButton& pluginFileButton() noexcept { return fileButton; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void parentHierarchyChanged() override;

    private:
        // juce::ListBoxModel
        int getNumRows() override;
        void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool rowIsSelected) override;
        juce::String getTooltipForRow (int row) override;
        void selectedRowsChanged (int lastRowSelected) override;
        void listBoxItemClicked (int row, const juce::MouseEvent&) override;
        void returnKeyPressed (int lastRowSelected) override;

        // juce::KeyListener
        bool keyPressed (const juce::KeyPress&, juce::Component*) override;

        // juce::ComponentListener (top-level host resize / deletion)
        void componentMovedOrResized (juce::Component&, bool wasMoved, bool wasResized) override;
        void componentBeingDeleted (juce::Component&) override;

        struct HoverTracker final : public juce::MouseListener
        {
            explicit HoverTracker (EffectPicker& o) : owner (o) {}
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override;
            EffectPicker& owner;
        };

        void refilter();
        void moveSelectionBy (int delta);
        void selectRowAndReveal (int row);
        void pickItem (int row);
        void fireChoice (Choice c);
        void applyCompactState (bool useCompact);
        void updateHoverFromMouse (const juce::MouseEvent&);
        [[nodiscard]] int currentPad() const noexcept { return compact ? 6 : 12; }
        [[nodiscard]] int currentGap() const noexcept { return compact ? 4 : ui::space::sm; }
        [[nodiscard]] int currentHeaderHeight() const noexcept { return compact ? 26 : ui::size::controlHeight; }
        [[nodiscard]] int currentRowHeight() const noexcept { return compact ? compactRowHeight : normalRowHeight; }
        [[nodiscard]] int currentFooterHeight() const noexcept { return compact ? 28 : 34; }
        [[nodiscard]] int visibleRowStep() const noexcept;

        std::function<void (Choice)> onPick;
        juce::TextEditor search;
        juce::ListBox list { "Effects list", nullptr };
        juce::TextButton fileButton { "Plugin file..." };
        HoverTracker hoverTracker { *this };

        const engine::PluginCatalog* catalog = nullptr;
        const engine::PluginPolicy* pluginPolicy = nullptr;
        std::vector<Item> items;
        int selected = -1;
        int hover = -1;
        bool compact = false;
        bool done = false;
        bool invokeAsync = true;
        bool updatingSelection = false;
        bool updatingLayout = false;

        juce::Component::SafePointer<juce::Component> hostSafe;
        juce::Component::SafePointer<juce::Component> anchorSafe;
        juce::Rectangle<int> anchorAreaInAnchor;
        juce::Rectangle<int> lastAnchorInHost;
        juce::Rectangle<int> emptyStateBounds;
        double lastDesktopScale = 1.0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectPicker)
    };
}
