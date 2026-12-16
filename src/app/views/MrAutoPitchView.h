#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrAutoPitch.h>
#include <ms/model/Scales.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native Live editor for Mr Vocal PitchTune (evolved from B1 Mr AutoPitch, ADR-0140).
        680x336 logical base (50%-200% aspect-locked across all docs/DESIGN.md looks):
          - Automatic Song Info -> Key sync toggle (Follow Song Info / Manual) with sharp/flat spelling
          - Key & Scale selectors plus interactive clickable 12-note Allowed-Note Keyboard
          - Rolling real-time Measured Input (dashed) vs Target (solid) pitch trace & Voice Range selector
          - 8 vocal controls: Retune, Amount, Free Zone, Sustain Release, Slide Protection, Vibrato Keep, Ref A4, Out Trim
          - Live <-> Note Editor switch, key-preserving Presets button, and single host ACTIVE/BYPASSED pill. */
    class MrAutoPitchView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrAutoPitchView (Studio&, model::Id effectId);
        ~MrAutoPitchView() override;

        static constexpr int baseWidth = 680;
        static constexpr int baseHeight = 336;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct ResizeHandle;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
        void showScaleMenu (juce::Point<int> screenPoint);
        void openNoteEditorFromLive();
        [[nodiscard]] int hitTestKey (juce::Point<int> p) const noexcept;
        [[nodiscard]] juce::String spellPitchClass (int pc) const;
        [[nodiscard]] juce::String spellMidiNote (int midi) const;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool followSongKey = true;
        std::optional<model::scale::SongKey> linkedSongKey;
        int currentKey = 0;
        int currentScaleIdx = 1;
        int currentVoiceRange = 0;
        std::uint16_t activeMask = 0b101010110101u;
        dsp::mrAutoPitch::Telemetry tel;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        ui::PillToggle followButton { "Follow Song Info", ui::colour::accent };
        ui::PillToggle formantKeepButton { "Formant", ui::colour::success };
        juce::TextButton noteEditorButton { "Note Editor" };
        juce::TextButton presetsButton { "Presets" };
        juce::ComboBox keyBox;
        juce::ComboBox scaleBox;
        juce::ComboBox rangeBox;

        ui::Knob retuneKnob   { 0.0, 400.0, 65.0, ui::colour::accent };
        ui::Knob strengthKnob { 0.0, 1.0, 0.70, ui::colour::success };
        ui::Knob tolKnob      { 0.0, 50.0, 10.0, ui::colour::accent };
        ui::Knob sustainKnob  { 0.0, 1.0, 0.45, ui::colour::accent };
        ui::Knob smoothKnob   { 0.0, 1.0, 0.55, ui::colour::accent };
        ui::Knob vibratoKnob  { 0.0, 1.0, 0.85, ui::colour::success };
        ui::Knob formantKnob  { -6.0, 6.0, 0.0, ui::colour::accent };
        ui::Knob refKnob      { 430.0, 450.0, 440.0, ui::colour::accent };
        ui::Knob outputKnob   { -12.0, 12.0, 0.0, ui::colour::accent };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrAutoPitchView)
    };
}
