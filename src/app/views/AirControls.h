#pragma once

#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/Loudness.h>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

/** Controls shared by the Mr Air and Mr ClarAir editors: the dial, buttons, typed values, Help window and Match. */
namespace ms::app
{
    /** What the shared controls ask of the editor they sit in. */
    struct AirFace
    {
        virtual ~AirFace() = default;
        [[nodiscard]] virtual float faceScale() const = 0;
        [[nodiscard]] virtual bool faceCompact() const = 0;
        [[nodiscard]] virtual bool faceBypassed() const = 0;
    };

    inline juce::Colour airEdge() noexcept { return ui::colour::raised.interpolatedWith (ui::colour::text, 0.19f); }
    inline juce::Colour airButtonEdge() noexcept { return ui::colour::raised.interpolatedWith (ui::colour::text, 0.27f); }
    [[nodiscard]] juce::String airMinus();
    /** One decimal with a real minus sign, and "0.0" for anything that rounds to it. */
    [[nodiscard]] juce::String airNumber (float v, bool plus);
    /** The number in typed text, or nothing. Takes a comma, a real minus sign and a unit. */
    [[nodiscard]] std::optional<float> airTyped (const juce::String&);

    /** Opens a guide in the one Help window the two editors share. False when the build has no such guide. */
    bool showAirGuide (juce::Component& over, const char* guideId, const juce::String& title);

    struct AirKnobLook final : public juce::LookAndFeel_V4
    {
        explicit AirKnobLook (AirFace& v) : owner (v) {}
        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float from, float to, juce::Slider&) override;
        AirFace& owner;
    };

    /** The rate to draw a response at. With no audio device open there is none, so use a common one. */
    [[nodiscard]] constexpr double airGraphRate (double inUse) noexcept { return inUse >= 8000.0 ? inUse : 48000.0; }

    struct AirButton final : public juce::Button
    {
        AirButton (AirFace&, const juce::String& label, const juce::String& tip);
        void setText (const juce::String&);
        void setWarning (bool);
        void paintButton (juce::Graphics&, bool over, bool down) override;
        bool keyPressed (const juce::KeyPress&) override;
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        AirFace& owner;
        juce::String text;
        std::optional<ui::tabler::Icon> icon;
        bool warning = false;
    };

    struct AirReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        /** `name` is what it sets, `shown` the text at rest, `typed` the text to start editing from. */
        AirReadout (AirFace&, const juce::String& name, std::function<juce::String()> shown, std::function<juce::String()> typed,
                    std::function<void (const juce::String&)> commit);
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void open();
        void close (bool keep);

        AirFace& owner;
        std::function<juce::String()> shownText, typedText;
        std::function<void (const juce::String&)> onCommit;
        juce::String opened;
        std::unique_ptr<juce::TextEditor> editor;
    };

    /** Listens to 3 seconds of sound going into and out of an effect, to level the two. Message thread. */
    class LoudnessMatch
    {
    public:
        enum class State { idle, listening, done, gaveUp };

        void start (const dsp::Effect&, double sampleRate);
        void stop() noexcept { listening = false; }
        [[nodiscard]] bool active() const noexcept { return listening; }
        /** Call from a timer. done: inputLufs() and outputLufs() are ready. */
        State pump (const dsp::Effect*, double sampleRate);
        [[nodiscard]] float inputLufs() const { return in.reading().integrated; }
        [[nodiscard]] float outputLufs() const { return out.reading().integrated; }
        /** The gain that makes the output as loud as the input, in 0.1 dB steps, -12 .. +12. */
        [[nodiscard]] static float matchedGain (float gainDb, float inputLufs, float outputLufs) noexcept;

    private:
        bool listening = false;
        std::int64_t from = 0;
        double heard = 0.0, startedMs = 0.0;
        dsp::LoudnessMeter in, out;
        std::array<std::vector<float>, 4> buffer;
    };
}
