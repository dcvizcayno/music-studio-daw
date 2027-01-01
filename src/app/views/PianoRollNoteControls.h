#pragma once

#include "PianoRollView.h"

#include <ms/model/NoteShape.h>

#include <array>

namespace ms::app
{
    /** Note controls (ADR-0230): a panel beside the piano roll's keys with sliders for the velocity,
        time and length of the selected notes, or of all notes when none is selected.

        The panel keeps the notes as they were when it last met them (`base`) and applies its whole
        NoteShape to that copy on every move, so a slider can always go back to where it started.
        One drag, typed value or click is one undo step. When the notes change in any other way
        (an edit, undo, another selection, pattern or instrument) it starts again from the new
        notes with every control at rest. */
    class PianoRollView::NoteControls final : public juce::Component
    {
    public:
        static constexpr int openWidth = 236, foldedWidth = 26;

        explicit NoteControls (PianoRollView&);
        ~NoteControls() override;

        /** Starts again from the notes as they are now, unless they are the ones this panel made. */
        void sync();
        /** The same for the selection, pattern and instrument only: cheap enough for a timer. */
        void syncSelection();

        void setFolded (bool shouldFold);
        [[nodiscard]] bool isFolded() const noexcept { return folded; }
        std::function<void()> onFold;   ///< the fold button was clicked

        /** Header controls shown here because the header has no room for them; the others stay there. */
        struct Hosted
        {
            bool lane = false;      ///< the lane box, typing and step record
            bool actions = false;   ///< Scale and Quantize
            bool snap = false;      ///< the snap box
            [[nodiscard]] bool operator== (const Hosted&) const = default;
        };
        void hostHeaderControls (Hosted);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

    private:
        struct Body;
        struct FoldButton;

        void slider (juce::Slider&, juce::Label&, const juce::String& name, const juce::String& tip, double lo, double hi, double step, double rest);
        void beginGesture();
        void endGesture (const juce::String& what);
        void changedByUser (const juce::String& what);
        void rebase();
        void showAtRest();
        void refreshTexts();
        void chooseStyle();
        void showTechniques();
        void giveFocusBack();
        [[nodiscard]] model::notes::NoteShape currentShape() const;
        [[nodiscard]] bool sameSelection() const;
        [[nodiscard]] bool sameNotes() const;
        void layoutBody();

        PianoRollView& owner;
        bool folded = false;
        Hosted hosted;

        // What the controls work from.
        std::vector<model::Note> base, shown;
        std::set<model::Id> ids;
        model::Id patternId = model::invalidId, instrumentId = model::invalidId;
        int restVelocity = 100;            ///< the velocity slider at rest: the average, 1..127
        bool even = false;                 ///< Make even: every note at the slider's value
        std::uint32_t seed = 1;

        // One gesture.
        std::optional<model::Project> before;
        size_t undoPosition = 0;   ///< where its undo step goes
        std::vector<model::Note> gestureStart;
        bool dragging = false, lost = false;
        bool updating = false;

        juce::Viewport viewport;
        std::unique_ptr<Body> body;
        std::unique_ptr<FoldButton> foldButton;
        juce::Label scopeLabel, velocityTitle, timeTitle, lengthTitle;
        juce::Slider velocity, strength, swing, length, gap, variation;
        juce::Label velocityName, strengthName, swingName, lengthName, gapName, variationName;
        juce::Label gridName, styleName, techniqueName, laneName, snapName;
        juce::ComboBox gridBox, styleBox;
        juce::TextButton evenButton { "Make even" }, resetButton { "Reset" }, seedButton { "New" }, techniqueButton { "None" };
        juce::ToggleButton stopAtNext { "Stop at the next note" };
    };
}
