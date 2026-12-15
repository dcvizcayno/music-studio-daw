#pragma once

#include "../KeyMap.h"
#include "../Studio.h"
#include "../ui/Widgets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Setup > Shortcuts page (ADR-0182).
        Lists every bindable action across all scopes with base layout selector, search/scope
        filters, current active shortcut badge, interactive "Rebind..." key-capture prompt,
        live conflict detection warning with override confirmation, per-action "Reset", and
        "Reset All to Defaults". Persists custom overrides to shortcuts.json beside app.settings. */
    class ShortcutsPage final : public juce::Component
    {
    public:
        ShortcutsPage (Studio& studio, juce::File overridesFile, std::function<void()> onShortcutsChanged);
        ~ShortcutsPage() override;

        void refresh();

        /** Computes layout height for SetupWindow's Viewport at `width` (supports 760..1400). */
        int layout (int width);

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        std::function<void()> onNeedsLayout;

    private:
        struct RowItem
        {
            keys::Scope scope = keys::Scope::global;
            keys::Action action = keys::Action::play;
            juce::String category;
            juce::String scopeLabel;
            juce::String title;
            juce::String activeKey;
            juce::String defaultKey;
            bool overridden = false;
        };

        struct CaptureState
        {
            keys::Scope scope = keys::Scope::global;
            keys::Action action = keys::Action::play;
            juce::String title;
        };

        struct PendingConflict
        {
            keys::Scope scope = keys::Scope::global;
            keys::Action action = keys::Action::play;
            juce::String targetTitle;
            juce::KeyPress candidateKey;
            keys::Conflict conflict;
        };

        class ShortcutListModel;
        class ShortcutRowComponent;

        void rebuildRows();
        void beginCapture (keys::Scope, keys::Action, const juce::String& title);
        void cancelCapture();
        void commitOverride (keys::Scope, keys::Action, const juce::KeyPress&);
        void resetSingle (keys::Scope, keys::Action);
        void resetAll();
        void persistAndNotify();
        void syncButtons();

        Studio& studio;
        juce::File overridesFile;
        std::function<void()> shortcutsChanged;

        juce::ComboBox layoutBox;
        juce::TextEditor filterBox;
        juce::ComboBox scopeBox;
        juce::TextButton resetAllBtn { "Reset All to Defaults" };

        // Live conflict / capture banner controls
        juce::TextButton assignConflictBtn { "Assign Anyway" };
        juce::TextButton cancelCaptureBtn { "Cancel" };
        juce::Rectangle<int> bannerBounds;

        std::unique_ptr<ShortcutListModel> listModel;
        juce::ListBox listBox;

        std::vector<RowItem> filteredRows;
        std::optional<CaptureState> capturing;
        std::optional<PendingConflict> pendingConflict;
        bool suppressLayoutChange = false;
        int cachedHeight = 560;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShortcutsPage)
    };
}
