#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The clip launcher (ADR-0086), shown in the looper's dock: a row per track with its eight
        slots, a scene button over each slot column and a stop button per track. Click a slot to
        launch it at the next launch point, click it again to stop; click an empty slot to put the
        arrangement's selected clip there. What plays is written into the arrangement, so the
        song keeps it once the transport stops (or not, see Keep performance). */
    class LaunchView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        explicit LaunchView (Studio&);
        ~LaunchView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

        /** Back to the looper pads. */
        std::function<void()> onShowPads;

        /** The tracks shown, top to bottom (tracks that hold clips). */
        [[nodiscard]] std::vector<model::Id> rows() const;
        /** What sits under a point: a slot (row and slot >= 0), a scene button (row -1), or a
            track's stop button (slot -1). Returns false outside the grid. */
        [[nodiscard]] bool hit (juce::Point<int>, int& row, int& slot) const;
        [[nodiscard]] juce::Rectangle<int> cellBounds (int row, int slot) const;

    private:
        void projectChanged() override { repaint(); }
        void transportChanged() override { repaint(); }
        void timerCallback() override;
        void refresh();
        void showOptionsMenu();
        void showSlotMenu (model::Id track, int slot);
        void paintSlot (juce::Graphics&, const model::Track&, int row, int slot);
        [[nodiscard]] juce::Rectangle<int> gridArea() const;
        [[nodiscard]] int visibleRows() const;

        Studio& studio;
        juce::ComboBox syncBox;
        ui::IconButton padsButton { "Back to the looper pads", ui::icons::pads() };
        ui::IconButton stopAllButton { "Stop all slots: stop every slot at the next launch point (Esc)", ui::icons::stop() };
        ui::IconButton optionsButton { "Launcher options: fill slots, keep the performance", ui::icons::gear() };
        int firstRow = 0;
        int hoverRow = -2, hoverSlot = -2;
        bool blink = false;
        int blinkCounter = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaunchView)
    };
}
