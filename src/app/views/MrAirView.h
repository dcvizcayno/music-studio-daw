#pragma once

#include "AirControls.h"
#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrAir.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** The Mr Air editor (ADR-0216): PluginChrome around an Added lift display, an output meter and four dials.
        The display draws the lift as it is now, the most the dials allow, and the sound coming in.
        Link, Match and Hear added are editor tools, not parameters: a song never stores them. */
    class MrAirView final : public juce::Component,
                            public AirFace,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        MrAirView (Studio&, model::Id effectId);
        ~MrAirView() override;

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

        /** How far `wanted` may move when linked, so that both dials stop when either reaches an end. */
        [[nodiscard]] static float linkedMove (float wanted, float a, float b) noexcept;

        // For tests and screenshots.
        void setPreviewTelemetry (const dsp::mrAir::Telemetry&);
        void applyMatch (float inputLufs, float outputLufs);
        [[nodiscard]] ui::Knob& knob (int index) noexcept { return *knobs[static_cast<size_t> (index)]; }
        [[nodiscard]] juce::Button& linkButton() noexcept;
        [[nodiscard]] juce::Button& matchButton() noexcept;
        [[nodiscard]] juce::Button& hearButton() noexcept;
        [[nodiscard]] juce::Button& clipButton() noexcept;
        [[nodiscard]] juce::Button& helpButton() noexcept;
        [[nodiscard]] juce::Rectangle<int> readoutBounds (int index) const;
        [[nodiscard]] bool isMatching() const noexcept { return matcher.active(); }
        [[nodiscard]] juce::String heldText() const;
        [[nodiscard]] PluginChrome& pluginChrome() noexcept { return *chrome; }
        bool commitText (int index, const juce::String&);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void visibilityChanged() override { showingChanged(); }
        void parentHierarchyChanged() override { showingChanged(); }

        [[nodiscard]] float currentScale() const noexcept { return juce::jmax (0.1f, static_cast<float> (getWidth()) / static_cast<float> (baseWidth)); }

    private:
        float faceScale() const override { return currentScale(); }
        bool faceCompact() const override { return compact(); }
        bool faceBypassed() const override { return bypassed; }

        void projectChanged() override { refresh(); }
        void timerCallback() override;
        void refresh();
        void showingChanged();
        void showValue (int index, float v);
        void dialMoved (int index);
        void write (const std::vector<std::pair<int, float>>&, bool checkpoint);
        void gesture (int index, bool begin);
        void startMatch();
        void stopMatch();
        void pumpMatch();
        void setHearAdded (bool);
        void resetClip();
        void showHelp();
        [[nodiscard]] dsp::Effect* liveEffect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] bool compact() const noexcept { return currentScale() < 0.75f; }
        [[nodiscard]] juce::Rectangle<float> area (float x, float y, float w, float h) const;
        [[nodiscard]] juce::Rectangle<float> plotArea() const;
        [[nodiscard]] juce::String valueText (int index) const;
        void paintLift (juce::Graphics&);
        void paintOutput (juce::Graphics&);

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<AirKnobLook> knobLook;
        std::unique_ptr<PluginChrome> chrome;
        std::array<std::unique_ptr<ui::Knob>, dsp::mrAir::paramCount> knobs;
        std::array<std::unique_ptr<AirReadout>, dsp::mrAir::paramCount> readouts;
        std::unique_ptr<AirButton> link, match, hear, clip, help;

        std::array<float, dsp::mrAir::paramCount> values {};
        bool bypassed = false, preview = false;
        bool inGesture = false, gestureSaved = false, gestureLinked = false;

        dsp::mrAir::Telemetry telemetry;
        float shownPresenceHeld = 0.0f, shownAirHeld = 0.0f;
        ui::LiveSpectrum spectrum { ui::LiveSpectrum::Side::input };

        LoudnessMatch matcher;
    };
}
