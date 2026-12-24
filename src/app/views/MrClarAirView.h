#pragma once

#include "../ui/LiveSpectrum.h"
#include "AirControls.h"
#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrClarAir.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** The Mr ClarAir editor (ADR-0217): PluginChrome around a response graph, a pad that moves both bands, a card
        for each band, and levels. One lane is edited at a time in Dual mono and Mid-Side.
        The lane shown, Graph, Fine and the VU reference belong to the window, not the song. */
    class MrClarAirView final : public juce::Component,
                                public AirFace,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrClarAirView (Studio&, model::Id effectId);
        ~MrClarAirView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        enum Dial { contourDial, shineDial, inputDial, outputDial, dialCount };

        /** Pad travel 0..1 to a share of the range: with Fine on, half way gives a quarter. */
        [[nodiscard]] static float padShare (float travel, bool fine) noexcept;
        [[nodiscard]] static float padTravel (float share, bool fine) noexcept;

        // Actions, also used by tests and screenshots.
        void setMode (int mode);
        void selectLane (int lane);
        void setContourShape (int shape);
        void setCut (bool cut);
        void setShineShape (int shape);
        void setShineIn (bool in);
        void halve();
        void setGraphShown (bool);
        void setFine (bool);
        void setVuReference (int dbfs);
        void padDrag (juce::Point<float> travel, bool first);   ///< x, y in 0..1, up is 1
        void padEnd (bool keep);
        bool commitText (Dial, const juce::String&);
        void applyMatch (float inputLufs, float outputLufs);
        void setPreviewTelemetry (const dsp::mrClarAir::Telemetry&);

        [[nodiscard]] int lane() const noexcept;
        [[nodiscard]] ui::Knob& knob (Dial d) noexcept { return *knobs[static_cast<size_t> (d)]; }
        [[nodiscard]] juce::Button& matchButton() noexcept { return *match; }
        [[nodiscard]] juce::Button& clipButton() noexcept { return *clip; }
        [[nodiscard]] juce::Component& padComponent() noexcept;
        [[nodiscard]] juce::String dialText (Dial) const;
        [[nodiscard]] juce::String contourCaption() const;
        [[nodiscard]] juce::String vuText() const;
        [[nodiscard]] bool isMatching() const noexcept { return matcher.active(); }
        /** The curve the graph draws at `hz`, in dB. */
        [[nodiscard]] double shownResponseDb (double hz) const;
        [[nodiscard]] const ui::LiveSpectrum& soundShown (bool output) const noexcept { return output ? soundOut : soundIn; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void visibilityChanged() override { showingChanged(); }
        void parentHierarchyChanged() override { showingChanged(); }

        [[nodiscard]] float currentScale() const noexcept { return juce::jmax (0.1f, static_cast<float> (getWidth()) / static_cast<float> (baseWidth)); }

    private:
        struct Pad;
        /** A few choices side by side, or one button with a menu when the window is small. */
        struct Choice
        {
            std::vector<std::unique_ptr<AirButton>> buttons;
            std::unique_ptr<AirButton> menu;
            std::function<void (int)> choose;
            juce::StringArray names;
            int chosen = 0;
        };

        float faceScale() const override { return currentScale(); }
        bool faceCompact() const override { return compact(); }
        bool faceBypassed() const override { return bypassed; }

        void projectChanged() override { refresh(); }
        void timerCallback() override;
        void refresh();
        void showingChanged();
        void showValue (int index, float v);
        void showLane();
        void dialMoved (Dial);
        void write (const std::vector<std::pair<int, float>>&, bool checkpoint);
        void tell (int index, bool begin);
        void edit (const std::vector<std::pair<int, float>>&);   ///< one whole change: gesture, one undo step
        void startMatch();
        void stopMatch();
        void showVuMenu();
        void makeChoice (Choice&, const juce::StringArray& names, const juce::StringArray& tips, const juce::String& title, std::function<void (int)>);
        void showChoice (Choice&, int index);
        [[nodiscard]] dsp::Effect* liveEffect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] int indexOf (Dial) const noexcept;
        [[nodiscard]] float value (int index) const noexcept { return values[static_cast<size_t> (index)]; }
        [[nodiscard]] dsp::mrClarAir::Settings settings() const noexcept { return dsp::mrClarAir::settingsFrom (values); }
        [[nodiscard]] juce::String laneName (int lane) const;
        [[nodiscard]] bool compact() const noexcept { return currentScale() < 0.75f; }
        [[nodiscard]] juce::Rectangle<float> area (float x, float y, float w, float h) const;
        [[nodiscard]] juce::Rectangle<float> levelArea() const;
        void paintGraph (juce::Graphics&);
        void paintLevels (juce::Graphics&);
        void showClip();

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<AirKnobLook> knobLook;
        std::unique_ptr<PluginChrome> chrome;
        std::array<std::unique_ptr<ui::Knob>, dialCount> knobs;
        std::array<std::unique_ptr<AirReadout>, dialCount> readouts;
        std::array<std::unique_ptr<AirButton>, 2> lanes;
        Choice mode, contourShape, polarity, shineShape;
        std::unique_ptr<AirButton> shineSwitch, match, halveButton, graphButton, fineButton, help, clip, vuButton;
        std::unique_ptr<Pad> pad;

        std::array<float, dsp::mrClarAir::paramCount> values {};
        int selectedLane = 0, vuReference = -18;
        bool graphShown = true, fine = true;
        ui::LiveSpectrum soundIn { ui::LiveSpectrum::Side::input }, soundOut;   // behind the response curves
        bool bypassed = false, preview = false;
        bool inGesture = false, gestureSaved = false, padActive = false;
        std::array<std::pair<int, float>, 2> padBefore {};
        dsp::mrClarAir::Telemetry telemetry;
        LoudnessMatch matcher;
    };
}
