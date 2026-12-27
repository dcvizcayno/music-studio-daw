#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>

#include <map>
#include <optional>

namespace ms::app
{
    /** The preset browser for a built-in effect (ADR-0098), opened from the effect window's Presets
        button or the Frequency view. Cards show each preset's name, group, description and, for the
        Studio EQ, its curve. Hovering a card plays it on the effect (Hear on hover); moving off puts
        the settings back. Clicking applies it as one undo step. "Save as preset" keeps the current
        settings as a file in the user's library; those show under Yours, for every built-in effect. */
    class EffectPresetView final : public juce::Component,
                                   private Studio::Listener
    {
    public:
        EffectPresetView (Studio&, model::Id effectId);
        ~EffectPresetView() override;

        static void open (Studio&, model::Id effectId, juce::Component& anchor);
        /** Closes the preset browser window for one effect, if open. */
        static void close (model::Id effectId);
        /** Closes every open preset browser window (song change, quit). */
        static void closeAll();
        /** True when the effect type has built-in presets (the browser still opens for Yours). */
        [[nodiscard]] static bool hasBuiltInPresets (dsp::EffectType);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        // For screenshots and tests.
        [[nodiscard]] int shownCount() const { return static_cast<int> (shown.size()); }
        [[nodiscard]] juce::String shownName (int i) const;
        void setGroup (int index);          ///< 0 All, then the groups, then Yours
        void setSearch (const juce::String&);
        void preview (int shownIndex);      ///< -1 puts the settings back
        juce::String apply (int shownIndex);
        juce::String saveCurrent (const juce::String& name);
        void setHovered (int shownIndex) { hovered = shownIndex; repaint(); }
        void scrollToShow (int shownIndex);

        static constexpr int width = 820, height = 560, minWidth = 520, minHeight = 380;

    private:
        struct Card
        {
            juce::String name, group, description;
            std::vector<float> values;   ///< in paramSpecs order
            bool keepOutput = false;     ///< built-in Studio EQ presets leave the output level alone
            bool keepPitchKey = false;   ///< built-in Mr Vocal PitchTune character presets preserve key, scale, link and refHz
            juce::File file;             ///< a user preset's file
        };

        void projectChanged() override;
        void reload();
        void filter();
        [[nodiscard]] bool groupsInBox() const noexcept { return groups.size() > 10; }
        [[nodiscard]] int selectedGroup() const;
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] std::vector<float> valuesToApply (const Card&);
        [[nodiscard]] bool inUse (const Card&);
        [[nodiscard]] int columnCount() const;
        [[nodiscard]] int cardAt (juce::Point<int>) const;
        [[nodiscard]] juce::Rectangle<int> gridArea() const;
        [[nodiscard]] juce::Rectangle<int> cardBounds (int shownIndex) const;
        [[nodiscard]] int rowsShown() const;
        void paintCard (juce::Graphics&, const Card&, juce::Rectangle<int>, bool hover, bool used);
        void showCardMenu (int shownIndex);
        void askToSave();

        Studio& studio;
        model::Id effectId;
        dsp::EffectType fxType;
        std::vector<juce::String> groups;   ///< "All", the built-in groups, "Yours"
        std::unique_ptr<ui::Segmented> groupBar;
        juce::ComboBox groupBox;            ///< takes the bar's place when there are too many groups to read on it
        juce::TextEditor search;
        ui::PillToggle hearOnHover { "Hear on hover", ui::colour::accent };
        juce::TextButton saveButton { "Save as preset..." };
        std::vector<Card> cards;
        std::vector<int> shown;              ///< indexes into cards
        int firstRow = 0, hovered = -1, previewing = -1;
        std::optional<std::map<std::string, float>> previewBase;
        juce::String status;
        bool applying = false;

        static constexpr int cardHeight = 112;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectPresetView)
    };
}
