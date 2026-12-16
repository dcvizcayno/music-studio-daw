#pragma once

#include "../Theme.h"
#include "../ui/Widgets.h"

#include <ms/model/Palette.h>

#include <functional>

namespace ms::app
{
    /** Looks (ADR-0097): every look as a card (click to use it), "Make your own" from a canvas and
        one signal colour or five hex codes with the contrast checks shown live, and the gallery of
        the owner's 48 instrument icons in their family colours. Opened from the transport's look
        button and View > Look. */
    class LooksView final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        LooksView();

        std::function<void (const juce::String& lookId)> onUseLook;
        /** Saves the user's look: its name and the five codes (canvas, panel, control, text, signal). */
        std::function<void (const juce::String& name, const juce::String& codes)> onSaveLook;
        std::function<void()> onRemoveLook;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void lookAndFeelChanged() override;

        /** Opens it in a call-out next to `anchor`. */
        static void open (juce::Component& anchor, std::function<void (LooksView&)> wire);

        /** Fills the "Make your own" fields (screenshots and tests). */
        void setDraft (const juce::String& name, const juce::String& codes);
        /** The five codes the draft works out to, canvas, panel, control, text, signal; empty when
            the colours field does not parse. */
        [[nodiscard]] juce::String draftCodes() const;

        static constexpr int width = 1000, height = 700;

    private:
        void updateDraft();
        [[nodiscard]] juce::Rectangle<int> cardArea (size_t index) const;
        [[nodiscard]] juce::Rectangle<int> iconCell (size_t index) const;
        void paintCard (juce::Graphics&, const ui::Look&, juce::Rectangle<int>) const;

        juce::TextEditor nameField, coloursField;
        juce::TextButton saveButton { "Save look" }, removeButton { "Remove my look" };
        std::optional<model::palette::Result> draft;
        juce::Rectangle<int> cardsArea, makeArea, previewArea, iconsArea;

        static constexpr int columns = 5, rows = 3, cardHeight = 76, iconColumns = 24, iconSize = 34;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooksView)
    };
}
