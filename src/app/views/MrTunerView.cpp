#include "MrTunerView.h"

#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <numeric>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kHeaderScale = 960.0f / 860.0f; // 1.11627907f matching v5.1 960x560 spec
        constexpr double kArcCenterX = 480.0;
        constexpr double kArcCenterY = 1005.0;
        constexpr double kArcRadius = 880.0;
        constexpr double kDegPerCent = 0.54;
        constexpr double kStrobeCyclesPerSecPerCent = 0.07;
        constexpr double kTrailIntervalSec = 0.05; // 50 ms -> 121 samples over 6 seconds
        constexpr double kAnnounceIntervalSec = 0.70;
        constexpr double kInTuneLimitCents = 2.0;

        [[nodiscard]] juce::String utf8Minus()    { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Sharp()    { return juce::String::fromUTF8 ("\xE2\x99\xAF"); }
        [[nodiscard]] juce::String utf8Middot()   { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8PlusMin()  { return juce::String::fromUTF8 ("\xC2\xB1"); }
        [[nodiscard]] juce::String utf8EnDash()   { return juce::String::fromUTF8 ("\xE2\x80\x93"); }
        [[nodiscard]] juce::String utf8LeftArr()  { return juce::String::fromUTF8 ("\xE2\x86\x90"); }
        [[nodiscard]] juce::String utf8RightArr() { return juce::String::fromUTF8 ("\xE2\x86\x92"); }
        [[nodiscard]] juce::String utf8Ellipsis() { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        // Token-derived palette roles (zero hardcoded hex)
        [[nodiscard]] juce::Colour cChassis() noexcept   { return colour::panel; }
        [[nodiscard]] juce::Colour cCard() noexcept      { return colour::raised; }
        [[nodiscard]] juce::Colour cPlot() noexcept      { return colour::canvas; }
        [[nodiscard]] juce::Colour cControl() noexcept   { return colour::control; }
        [[nodiscard]] juce::Colour cHair() noexcept      { return colour::raised.interpolatedWith (colour::text, 0.19f); }
        [[nodiscard]] juce::Colour cStroke() noexcept    { return colour::raised.interpolatedWith (colour::text, 0.27f); }
        [[nodiscard]] juce::Colour cFine() noexcept      { return colour::canvas.interpolatedWith (colour::text, 0.13f); }
        [[nodiscard]] juce::Colour cAxis() noexcept      { return colour::canvas.interpolatedWith (colour::text, 0.29f); }

        [[nodiscard]] juce::Colour cCool() noexcept
        {
            const auto& lk = currentLook();
            const auto teal = colour::band4.interpolatedWith (colour::band5, 0.36f);
            return lk.dark ? teal.interpolatedWith (colour::text, 0.14f)
                           : teal.darker (0.20f);
        }

        [[nodiscard]] juce::Colour cWarm() noexcept
        {
            const auto& lk = currentLook();
            return lk.dark ? colour::warning.interpolatedWith (colour::text, 0.12f)
                           : colour::warning.darker (0.14f);
        }

        [[nodiscard]] juce::Colour cSignal() noexcept
        {
            const auto& lk = currentLook();
            if (! lk.dark)
                return colour::success.darker (0.12f);
            // In dark looks, blend success slightly with meterMid so in-tune reads as crisp bright green
            return colour::success.interpolatedWith (colour::meterMid, 0.28f).interpolatedWith (colour::text, 0.08f);
        }

        [[nodiscard]] juce::Colour bestInkOn (juce::Colour bg) noexcept
        {
            const auto& lk = currentLook();
            const bool bgLight = bg.getPerceivedBrightness() > 0.52f;
            if (bgLight)
                return lk.dark ? colour::canvas : colour::text;
            return lk.dark ? colour::text : colour::onAccent;
        }

        [[nodiscard]] juce::Point<float> arcPoint (float cx, float cy, float radius, double angleDeg) noexcept
        {
            const double rad = angleDeg * (std::numbers::pi / 180.0);
            return { cx + radius * static_cast<float> (std::sin (rad)),
                     cy - radius * static_cast<float> (std::cos (rad)) };
        }

        void drawTuningForkIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sx = box.getWidth() / 24.0f;
            const float sy = box.getHeight() / 24.0f;
            const float s = std::min (sx, sy);
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;

            juce::Path p;
            // Prongs + U-bend: M6 3 v8 a6 6 0 0 0 12 0 V3
            p.startNewSubPath (ox + 6.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 6.0f * s, oy + 11.0f * s);
            p.addCentredArc (ox + 12.0f * s, oy + 11.0f * s, 6.0f * s, 6.0f * s,
                             0.0f,
                             static_cast<float> (1.5 * std::numbers::pi),
                             static_cast<float> (0.5 * std::numbers::pi),
                             false);
            p.lineTo (ox + 18.0f * s, oy + 3.0f * s);
            // Stem: M12 17 v4
            p.startNewSubPath (ox + 12.0f * s, oy + 17.0f * s);
            p.lineTo (ox + 12.0f * s, oy + 21.0f * s);

            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.0f, strokeW * s),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
            const float r = std::max (0.9f, 1.15f * s);
            g.drawEllipse (ox + 12.0f * s - r, oy + 21.0f * s - r, r * 2.0f, r * 2.0f, std::max (0.9f, strokeW * 0.85f * s));
        }

        void drawSpeakerIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, bool mutedState, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            auto pt = [ox, oy, s] (float x, float y) { return juce::Point<float> (ox + x * s, oy + y * s); };

            juce::Path body;
            body.startNewSubPath (pt (3.0f, 9.0f));
            body.lineTo (pt (7.0f, 9.0f));
            body.lineTo (pt (12.0f, 5.0f));
            body.lineTo (pt (12.0f, 19.0f));
            body.lineTo (pt (7.0f, 15.0f));
            body.lineTo (pt (3.0f, 15.0f));
            body.closeSubPath();

            if (mutedState)
            {
                body.startNewSubPath (pt (16.0f, 9.0f));
                body.lineTo (pt (22.0f, 15.0f));
                body.startNewSubPath (pt (22.0f, 9.0f));
                body.lineTo (pt (16.0f, 15.0f));
            }
            else
            {
                body.startNewSubPath (pt (16.0f, 8.0f));
                body.quadraticTo (pt (20.0f, 12.0f), pt (16.0f, 16.0f));
                body.startNewSubPath (pt (19.0f, 5.0f));
                body.quadraticTo (pt (25.5f, 12.0f), pt (19.0f, 19.0f));
            }

            g.setColour (col);
            g.strokePath (body, juce::PathStrokeType (std::max (1.0f, strokeW * s),
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        }

        void drawSineGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            auto pt = [ox, oy, s] (float x, float y) { return juce::Point<float> (ox + x * s, oy + y * s); };

            juce::Path p;
            p.startNewSubPath (pt (2.0f, 12.0f));
            p.lineTo (pt (4.5f, 12.0f));
            p.cubicTo (pt (6.5f, 12.0f), pt (7.0f, 20.0f), pt (9.0f, 20.0f));
            p.cubicTo (pt (11.2f, 20.0f), pt (11.2f, 4.0f), pt (14.0f, 4.0f));
            p.cubicTo (pt (16.8f, 4.0f), pt (17.2f, 12.0f), pt (19.5f, 12.0f));
            p.lineTo (pt (22.0f, 12.0f));

            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.0f, strokeW * s),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawChevronDown (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float hw = box.getWidth() * 0.28f;
            const float hh = box.getHeight() * 0.16f;
            juce::Path p;
            p.startNewSubPath (cx - hw, cy - hh);
            p.lineTo (cx, cy + hh);
            p.lineTo (cx + hw, cy - hh);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.0f, strokeW),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawListDetailsIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            g.setColour (col);
            const float st = std::max (1.0f, strokeW * s);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 4.0f * s, 6.0f * s, 6.0f * s, 1.0f * s, st);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 14.0f * s, 6.0f * s, 6.0f * s, 1.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 5.0f * s, ox + 21.0f * s, oy + 5.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 9.0f * s, ox + 18.0f * s, oy + 9.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 15.0f * s, ox + 21.0f * s, oy + 15.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 19.0f * s, ox + 18.0f * s, oy + 19.0f * s, st);
        }

        void drawSaveIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            auto pt = [ox, oy, s] (float x, float y) { return juce::Point<float> (ox + x * s, oy + y * s); };

            juce::Path p;
            p.startNewSubPath (pt (5.0f, 3.0f));
            p.lineTo (pt (17.0f, 3.0f));
            p.lineTo (pt (21.0f, 7.0f));
            p.lineTo (pt (21.0f, 19.0f));
            p.lineTo (pt (19.0f, 21.0f));
            p.lineTo (pt (5.0f, 21.0f));
            p.lineTo (pt (3.0f, 19.0f));
            p.lineTo (pt (3.0f, 5.0f));
            p.closeSubPath();
            p.startNewSubPath (pt (8.0f, 3.0f));
            p.lineTo (pt (8.0f, 9.0f));
            p.lineTo (pt (16.0f, 9.0f));
            p.lineTo (pt (16.0f, 3.0f));
            p.startNewSubPath (pt (7.0f, 21.0f));
            p.lineTo (pt (7.0f, 13.0f));
            p.lineTo (pt (17.0f, 13.0f));
            p.lineTo (pt (17.0f, 21.0f));

            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.0f, strokeW * s),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawInfoIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            const float st = std::max (1.0f, strokeW * s);
            g.setColour (col);
            g.drawEllipse (ox + 3.0f * s, oy + 3.0f * s, 18.0f * s, 18.0f * s, st);
            g.fillEllipse (ox + 11.2f * s, oy + 7.6f * s, 1.8f * s, 1.8f * s);
            g.drawLine (ox + 12.0f * s, oy + 12.0f * s, ox + 12.0f * s, oy + 16.5f * s, st);
        }

        [[nodiscard]] bool parseRefHzInput (const juce::String& raw, double& outHz)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("hz", "").replace ("a4", "").replace ("=", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            const double val = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (val))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            if (val < 430.0 || val > 450.0)
                return false;
            outHz = std::round (val * 10.0) / 10.0;
            return true;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a,
                                        const std::map<std::string, float>& b) noexcept
        {
            const auto getVal = [] (const std::map<std::string, float>& m, const char* key, float def)
            {
                const auto it = m.find (key);
                return it != m.end() ? it->second : def;
            };
            const float ra = getVal (a, "refHz", 440.0f);
            const float rb = getVal (b, "refHz", 440.0f);
            const float ma = getVal (a, "mute", 0.0f) >= 0.5f ? 1.0f : 0.0f;
            const float mb = getVal (b, "mute", 0.0f) >= 0.5f ? 1.0f : 0.0f;
            return std::abs (ra - rb) <= 1.0e-3f && std::abs (ma - mb) <= 1.0e-3f;
        }

        [[nodiscard]] float measureWrappedHeight (const juce::String& text, const juce::Font& f, float width)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, colour::text);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, width));
            return tl.getHeight();
        }

        void drawWrappedText (juce::Graphics& g, const juce::String& text, const juce::Font& f,
                              juce::Colour col, juce::Rectangle<float> area)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, col);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, area.getWidth()));
            tl.draw (g, area);
        }
    }

    // =========================================================================
    // Pure Math, Target Table & Formatting Helpers
    // =========================================================================
    const char* MrTunerView::instrumentName (InstrumentMode m) noexcept
    {
        switch (m)
        {
            case InstrumentMode::chromatic: return "Chromatic";
            case InstrumentMode::guitar:    return "Guitar";
            case InstrumentMode::dropD:     return "Drop D";
            case InstrumentMode::bass:      return "Bass";
            case InstrumentMode::ukulele:   return "Ukulele";
        }
        return "Chromatic";
    }

    std::vector<MrTunerView::TargetString> MrTunerView::stringsForInstrument (InstrumentMode m)
    {
        switch (m)
        {
            case InstrumentMode::guitar:
                return { { 40, "E2" }, { 45, "A2" }, { 50, "D3" }, { 55, "G3" }, { 59, "B3" }, { 64, "E4" } };
            case InstrumentMode::dropD:
                return { { 38, "D2" }, { 45, "A2" }, { 50, "D3" }, { 55, "G3" }, { 59, "B3" }, { 64, "E4" } };
            case InstrumentMode::bass:
                return { { 28, "E1" }, { 33, "A1" }, { 38, "D2" }, { 43, "G2" } };
            case InstrumentMode::ukulele:
                return { { 67, "G4" }, { 60, "C4" }, { 64, "E4" }, { 69, "A4" } }; // reentrant high G
            case InstrumentMode::chromatic:
            default:
                return {};
        }
    }

    double MrTunerView::targetFrequencyHz (int midiNote, double refA4Hz) noexcept
    {
        const double ref = std::clamp (std::isfinite (refA4Hz) ? refA4Hz : 440.0, 430.0, 450.0);
        return ref * std::pow (2.0, (static_cast<double> (midiNote) - 69.0) / 12.0);
    }

    juce::String MrTunerView::formatNoteLabel (int midiNote, bool unicodeSharp)
    {
        static constexpr const char* kAsciiNames[12] {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };
        const int pc = ((midiNote % 12) + 12) % 12;
        const int oct = static_cast<int> (std::floor (static_cast<double> (midiNote) / 12.0)) - 1;
        juce::String base (kAsciiNames[pc]);
        if (unicodeSharp && base.containsChar ('#'))
            base = base.replace ("#", utf8Sharp());
        return base + juce::String (oct);
    }

    juce::String MrTunerView::formatSignedCents (double cents)
    {
        if (! std::isfinite (cents))
            return "--";
        const double rounded = std::round (cents * 10.0) / 10.0;
        if (std::abs (rounded) < 0.05)
            return "0.0";
        return (rounded > 0.0 ? juce::String ("+") : utf8Minus()) + juce::String (std::abs (rounded), 1);
    }

    MrTunerView::PitchEvaluation MrTunerView::evaluatePitch (double frequencyHz,
                                                             double refA4Hz,
                                                             std::optional<int> pinnedMidi,
                                                             float confidence) noexcept
    {
        PitchEvaluation ev;
        if (! std::isfinite (frequencyHz) || frequencyHz <= 0.0)
            return ev;

        const double ref = std::clamp (std::isfinite (refA4Hz) ? refA4Hz : 440.0, 430.0, 450.0);
        const double p = 69.0 + 12.0 * std::log2 (frequencyHz / ref);
        if (! std::isfinite (p))
            return ev;

        const int targetN = pinnedMidi.has_value()
            ? std::clamp (*pinnedMidi, 0, 127)
            : std::clamp (static_cast<int> (std::round (p)), 0, 127);

        const double rawCents = (p - static_cast<double> (targetN)) * 100.0;
        const double roundedCents = std::round (rawCents * 10.0) / 10.0;
        const double cleanCents = std::abs (roundedCents) < 0.05 ? 0.0 : roundedCents;

        ev.valid = true;
        ev.frequencyHz = frequencyHz;
        ev.targetMidi = targetN;
        ev.targetHz = targetFrequencyHz (targetN, ref);
        ev.noteLabel = formatNoteLabel (targetN, true);
        ev.cents = cleanCents;
        ev.clampedCents = std::clamp (cleanCents, -50.0, 50.0);
        ev.inTune = std::abs (cleanCents) <= kInTuneLimitCents;
        ev.offScale = std::abs (cleanCents) > 50.0;
        ev.confidence = std::clamp (std::isfinite (confidence) ? confidence : 0.0f, 0.0f, 1.0f);
        return ev;
    }

    double MrTunerView::advanceStrobePhase (double currentPhase,
                                            double clampedCents,
                                            bool inTune,
                                            double dtSeconds,
                                            bool reducedMotionActive) noexcept
    {
        double p = std::isfinite (currentPhase) ? (currentPhase - std::floor (currentPhase)) : 0.0;
        if (p < 0.0)
            p += 1.0;
        if (inTune || reducedMotionActive || ! std::isfinite (dtSeconds) || dtSeconds <= 0.0)
            return p;
        const double clamped = std::clamp (std::isfinite (clampedCents) ? clampedCents : 0.0, -50.0, 50.0);
        p += clamped * kStrobeCyclesPerSecPerCent * dtSeconds;
        p -= std::floor (p);
        return p < 0.0 ? p + 1.0 : p;
    }

    // =========================================================================
    // Default Scale Persistence
    // =========================================================================
    float MrTunerView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTunerDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTunerView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTunerDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTunerView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTunerDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Interactive Child Components (transparent hit/focus/accessibility surfaces)
    // =========================================================================
    struct MrTunerView::ActionButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ActionButton (const juce::String& titleText, const juce::String& tipText)
        {
            setWantsKeyboardFocus (true);
            setTitle (titleText);
            setDescription (tipText);
            setTooltip (tipText);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setTogglePressed (bool pressed)
        {
            if (pressedState != pressed)
            {
                pressedState = pressed;
                repaint();
            }
        }

        void setActionEnabled (bool en)
        {
            if (actionEnabled != en)
            {
                actionEnabled = en;
                setWantsKeyboardFocus (en);
                setMouseCursor (en ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            if (! actionEnabled)
                return;
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (std::min (r.getWidth(), r.getHeight()) * 0.22f, 3.0f, 8.0f);
            if (hovered)
            {
                g.setColour (colour::text.withAlpha (0.08f));
                g.fillRoundedRectangle (r, rad);
                g.setColour (colour::accent.withAlpha (0.65f));
                g.drawRoundedRectangle (r, rad, 1.0f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! actionEnabled || e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            if (onClickWithMods)
                onClickWithMods (e.mods);
            else if (onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! actionEnabled)
                return false;
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClickWithMods)
                    onClickWithMods (k.getModifiers());
                else if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        std::function<void()> onClick;
        std::function<void (juce::ModifierKeys)> onClickWithMods;
        bool hovered = false;
        bool pressedState = false;
        bool actionEnabled = true;
    };

    struct MrTunerView::HeaderSwitch final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit HeaderSwitch (MrTunerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Plug-in processing Active / Bypass");
            setDescription ("Toggle host processing bypass. Bypassing restores dry passthrough immediately.");
            setTooltip ("Active / Bypass (Space or Enter toggles)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (hovered)
            {
                g.setColour (colour::text.withAlpha (0.06f));
                g.fillRoundedRectangle (r, 8.0f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, 8.0f, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            owner.setBypassed (! owner.isBypassed());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.setBypassed (! owner.isBypassed());
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        bool hovered = false;
    };

    struct MrTunerView::BankToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BankToggle (MrTunerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("A/B comparison bank selector");
            setDescription ("Compare Bank A and Bank B reference and mute settings.");
            setTooltip ("Select Bank A or Bank B (Left/Right arrows switch)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, 7.0f, 1.8f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            owner.selectBank (e.x < getWidth() / 2 ? 0 : 1);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)  { owner.selectBank (0); return true; }
            if (k == juce::KeyPress::rightKey) { owner.selectBank (1); return true; }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.selectBank (1 - owner.activeBankIndex());
                return true;
            }
            return false;
        }

        MrTunerView& owner;
    };

    struct MrTunerView::RefReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit RefReadout (MrTunerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Local A4 reference frequency");
            setDescription ("430.0 to 450.0 Hz local reference. Click or press Enter to type exact value, Up/Down arrows step 0.1 Hz, double-click resets to 440.0 Hz.");
            setTooltip ("Local A4 reference (430.0 - 450.0 Hz). Click/Enter to type exact value; Up/Down +/-0.1 Hz; double-click resets to 440.0 Hz.");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
        }

        void activateEditor()
        {
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this]
                {
                    const auto entered = inlineEditor->getText();
                    dismissEditor();
                    (void) owner.commitRefHzText (entered);
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto entered = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitRefHzText (entered);
                    }
                };
                addChildComponent (*inlineEditor);
            }

            const float s = owner.currentScale();
            inlineEditor->setFont (monoFont (std::clamp (16.0f * s, 9.5f, 26.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, cPlot());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 2));
            inlineEditor->setText (juce::String (owner.currentRefHz(), 1), false);
            inlineEditor->setVisible (true);
            inlineEditor->grabKeyboardFocus();
            inlineEditor->selectAll();
            repaint();
        }

        void dismissEditor()
        {
            if (inlineEditor != nullptr)
                inlineEditor->setVisible (false);
            repaint();
        }

        [[nodiscard]] bool isEditing() const noexcept
        {
            return inlineEditor != nullptr && inlineEditor->isVisible();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * owner.currentScale(), 3.0f, 10.0f);
            if (hovered && ! isEditing())
            {
                g.setColour (colour::accent.withAlpha (0.55f));
                g.drawRoundedRectangle (r, rad, 1.2f);
            }
            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.8f);
            }
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (2, 2));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            activateEditor();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            dismissEditor();
            (void) owner.commitRefHzText ("440.0");
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::abs (w.deltaY) < 1.0e-4f)
                return;
            const float step = e.mods.isShiftDown() ? 1.0f : 0.1f;
            owner.stepRefHz (w.deltaY > 0.0f ? step : -step);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                activateEditor();
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepRefHz (k.getModifiers().isShiftDown() ? 1.0f : 0.1f);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepRefHz (k.getModifiers().isShiftDown() ? -1.0f : -0.1f);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        bool hovered = false;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    struct MrTunerView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrTunerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize editor (50% to 200%)");
            setDescription ("Drag to resize editor between 50% and 200%. Double-click or press Enter to reset to 100%.");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter for 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (false) || hovered || dragging)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 4.0f, hasKeyboardFocus (false) ? 1.8f : 1.0f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showZoomMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrTunerView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrTunerView::baseHeight);
            const float next = MrTunerView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
        }

        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrTunerView::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (MrTunerView::defaultScale);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        bool hovered = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================
    // Owner-Contained Non-Modal Overlays (zero top-level native windows)
    // =========================================================================
    struct MrTunerView::ControlsDrawer final : public juce::Component
    {
        explicit ControlsDrawer (MrTunerView& o)
            : owner (o), muteSwitch ("Muted", "Through", colour::warning)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Tuner All Controls");

            closeBtn.setTooltip ("Close controls drawer (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            refSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            refSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            refSlider.setRange (430.0, 450.0, 0.1);
            refSlider.setDoubleClickReturnValue (true, 440.0);
            refSlider.setTitle ("A4 Ref");
            refSlider.onDragStart = [this]
            {
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, "refHz", true);
            };
            refSlider.onDragEnd = [this]
            {
                owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, "refHz", false);
            };
            refSlider.onValueChange = [this]
            {
                const float v = std::clamp (static_cast<float> (std::round (refSlider.getValue() * 10.0) / 10.0), 430.0f, 450.0f);
                owner.refHz = v;
                owner.clearHoldState();
                owner.edit ([v] (model::Effect& e) { e.params["refHz"] = v; }, false);
                repaint();
            };
            addAndMakeVisible (refSlider);

            reset440Btn.setTooltip ("Set local A4 reference to 440.0 Hz");
            reset440Btn.onClick = [this] { (void) owner.commitRefHzText ("440.0"); };
            addAndMakeVisible (reset440Btn);

            muteSwitch.setTitle ("Mute");
            muteSwitch.setClickingTogglesState (false);
            muteSwitch.onClick = [this] { owner.setMuted (! owner.isMuted()); };
            addAndMakeVisible (muteSwitch);
        }

        void syncFromOwner()
        {
            if (! refSlider.isMouseButtonDown())
                refSlider.setValue (static_cast<double> (owner.currentRefHz()), juce::dontSendNotification);
            muteSwitch.setToggleState (owner.isMuted(), juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cCard());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (16, 12).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Tuner " + utf8Middot() + " All Controls (2)", hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (cHair());
            g.fillRect (14, 48, getWidth() - 28, 1);

            const int row1Y = 66;
            const int row2Y = 122;
            g.setColour (colour::text);
            g.setFont (font (type::body, Weight::semibold));
            g.drawText ("A4 Ref (Local)", juce::Rectangle<int> (20, row1Y, 150, 28), juce::Justification::centredLeft, true);
            g.drawText ("Output Mute",    juce::Rectangle<int> (20, row2Y, 150, 28), juce::Justification::centredLeft, true);

            g.setColour (colour::accent);
            g.setFont (monoFont (type::body));
            g.drawText (juce::String (owner.currentRefHz(), 1) + " Hz",
                        juce::Rectangle<int> (getWidth() - 180, row1Y, 84, 28), juce::Justification::centredRight, true);

            g.setColour (owner.isMuted() ? cWarm() : colour::textDim);
            g.drawText (owner.isMuted() ? "Muted" : "Through",
                        juce::Rectangle<int> (getWidth() - 180, row2Y, 84, 28), juce::Justification::centredRight, true);

            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::regular));
            g.drawText ("430.0 to 450.0 Hz local only. Does not alter project tuning or other inserts.",
                        juce::Rectangle<int> (20, row1Y + 30, getWidth() - 40, 18), juce::Justification::centredLeft, true);
            g.drawText ("5 ms click-free gain ramp. Pitch analysis continues from pre-mute input.",
                        juce::Rectangle<int> (20, row2Y + 30, getWidth() - 40, 18), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (16, 12).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            const int ctrlX = 176;
            const int ctrlW = std::max (80, getWidth() - ctrlX - 188);
            refSlider.setBounds (ctrlX, 66, ctrlW, 28);
            reset440Btn.setBounds (getWidth() - 88, 66, 68, 28);
            muteSwitch.setBounds (ctrlX, 122, std::min (116, ctrlW), 28);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setControlsDrawerOpen (false);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::TextButton reset440Btn { "440 Hz" };
        juce::Slider refSlider;
        ui::PillSwitch muteSwitch;
    };

    struct MrTunerView::HelpOverlay final : public juce::Component
    {
        struct DocContent final : public juce::Component
        {
            void setGuide (const model::guides::Guide* g)
            {
                title = g != nullptr ? juce::String::fromUTF8 (g->title.c_str()) : juce::String ("Mr Tuner Quick Guide");
                summary = g != nullptr ? juce::String::fromUTF8 (g->summary.c_str()) : juce::String();
                steps.clear();
                if (g != nullptr)
                {
                    for (const auto& s : g->steps)
                    {
                        StepItem item;
                        item.title = juce::String::fromUTF8 (s.title.c_str());
                        item.body  = juce::String::fromUTF8 (s.body.c_str());
                        item.hint  = juce::String::fromUTF8 (s.hint.c_str());
                        steps.push_back (std::move (item));
                    }
                }
            }

            void layoutForWidth (int width)
            {
                const float w = static_cast<float> (std::max (180, width - 24));
                float y = 10.0f;
                if (summary.isNotEmpty())
                    y += measureWrappedHeight (summary, font (type::body, Weight::medium), w) + 12.0f;
                for (const auto& st : steps)
                {
                    y += 22.0f;
                    y += measureWrappedHeight (st.body, font (type::body, Weight::regular), w) + 6.0f;
                    if (st.hint.isNotEmpty())
                        y += measureWrappedHeight ("Tip: " + st.hint, font (type::caption, Weight::medium), w) + 6.0f;
                    y += 10.0f;
                }
                setSize (std::max (200, width), std::max (120, juce::roundToInt (y + 12.0f)));
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (cPlot());
                const float w = static_cast<float> (std::max (180, getWidth() - 24));
                float y = 10.0f;
                if (summary.isNotEmpty())
                {
                    const auto f = font (type::body, Weight::medium);
                    const float h = measureWrappedHeight (summary, f, w);
                    drawWrappedText (g, summary, f, colour::textDim, { 12.0f, y, w, h + 4.0f });
                    y += h + 12.0f;
                }
                int idx = 1;
                for (const auto& st : steps)
                {
                    g.setColour (colour::accent);
                    g.setFont (font (type::body, Weight::semibold));
                    g.drawText (juce::String (idx++) + ". " + st.title,
                                juce::Rectangle<float> (12.0f, y, w, 20.0f), juce::Justification::centredLeft, true);
                    y += 22.0f;
                    const auto bf = font (type::body, Weight::regular);
                    const float bh = measureWrappedHeight (st.body, bf, w);
                    drawWrappedText (g, st.body, bf, colour::text, { 12.0f, y, w, bh + 4.0f });
                    y += bh + 6.0f;
                    if (st.hint.isNotEmpty())
                    {
                        const auto hf = font (type::caption, Weight::medium);
                        const auto tip = "Tip: " + st.hint;
                        const float hh = measureWrappedHeight (tip, hf, w);
                        drawWrappedText (g, tip, hf, colour::textDim, { 12.0f, y, w, hh + 4.0f });
                        y += hh + 6.0f;
                    }
                    g.setColour (cHair());
                    g.fillRect (12, juce::roundToInt (y + 2.0f), getWidth() - 24, 1);
                    y += 10.0f;
                }
            }

            struct StepItem { juce::String title, body, hint; };
            juce::String title, summary;
            std::vector<StepItem> steps;
        };

        explicit HelpOverlay (MrTunerView& o) : owner (o), doc (std::make_unique<DocContent>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Tuner Help Guide");
            doc->setGuide (guides::find ("mr-tuner"));

            closeBtn.setTooltip ("Close help (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);

            viewport.setViewedComponent (doc.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cCard());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (16, 12).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Tuner " + utf8Middot() + " Quick Guide", hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (cHair());
            g.fillRect (14, 48, getWidth() - 28, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (16, 12).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (14, 12).withTrimmedTop (42);
            viewport.setBounds (body);
            doc->layoutForWidth (std::max (200, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setHelpOpen (false);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<DocContent> doc;
    };

    struct MrTunerView::LookPickerOverlay final : public juce::Component
    {
        struct ListBox final : public juce::Component
        {
            explicit ListBox (LookPickerOverlay& p) : parent (p) {}

            void rebuild()
            {
                buttons.clear();
                const auto curId = currentLook().id;
                for (const auto& lk : looks())
                {
                    auto* b = buttons.add (new juce::TextButton ((lk.id == curId ? juce::String ("* ") : juce::String()) + lk.name));
                    b->setToggleState (lk.id == curId, juce::dontSendNotification);
                    const auto idCopy = lk.id;
                    b->onClick = [this, idCopy]
                    {
                        applyLook (idCopy);
                        if (auto* top = parent.owner.getTopLevelComponent())
                            top->sendLookAndFeelChange();
                        else
                            parent.owner.lookAndFeelChanged();
                        parent.owner.setLookPickerOpen (false);
                    };
                    addAndMakeVisible (b);
                }
            }

            void layoutGrid (int width)
            {
                const int cols = width >= 360 ? 2 : 1;
                const int pad = 8;
                const int cellW = std::max (120, (width - pad * (cols + 1)) / cols);
                const int cellH = 32;
                int y = pad;
                for (int i = 0; i < buttons.size(); ++i)
                {
                    const int col = i % cols;
                    const int row = i / cols;
                    buttons[i]->setBounds (pad + col * (cellW + pad), pad + row * (cellH + pad), cellW, cellH);
                    y = std::max (y, pad + (row + 1) * (cellH + pad));
                }
                setSize (std::max (200, width), std::max (64, y));
            }

            void paint (juce::Graphics& g) override { g.fillAll (cPlot()); }

            LookPickerOverlay& parent;
            juce::OwnedArray<juce::TextButton> buttons;
        };

        explicit LookPickerOverlay (MrTunerView& o) : owner (o), list (std::make_unique<ListBox> (*this))
        {
            setWantsKeyboardFocus (true);
            setTitle ("Choose Look");

            closeBtn.setTooltip ("Close Look chooser (Esc)");
            closeBtn.onClick = [this] { owner.setLookPickerOpen (false); };
            addAndMakeVisible (closeBtn);

            viewport.setViewedComponent (list.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void refreshChoices()
        {
            list->rebuild();
            resized();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cCard());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (16, 12).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Choose Look", hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (cHair());
            g.fillRect (14, 48, getWidth() - 28, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (16, 12).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (14, 12).withTrimmedTop (42);
            viewport.setBounds (body);
            list->layoutGrid (std::max (200, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setLookPickerOpen (false);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<ListBox> list;
    };

    struct MrTunerView::SavePresetOverlay final : public juce::Component
    {
        explicit SavePresetOverlay (MrTunerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Save user preset");

            nameEditor.setMultiLine (false);
            nameEditor.setReturnKeyStartsNewLine (false);
            nameEditor.setInputRestrictions (24);
            nameEditor.setTextToShowWhenEmpty ("My reference", colour::textFaint);
            nameEditor.onReturnKey = [this] { commit(); };
            nameEditor.onEscapeKey = [this] { owner.setSaveOverlayOpen (false); };
            addAndMakeVisible (nameEditor);

            cancelBtn.onClick = [this] { owner.setSaveOverlayOpen (false); };
            saveBtn.onClick = [this] { commit(); };
            addAndMakeVisible (cancelBtn);
            addAndMakeVisible (saveBtn);
        }

        void prepareOpen()
        {
            errorText.clear();
            nameEditor.clear();
            nameEditor.setColour (juce::TextEditor::backgroundColourId, cPlot());
            nameEditor.setColour (juce::TextEditor::textColourId, colour::text);
            nameEditor.setColour (juce::TextEditor::outlineColourId, cStroke());
            nameEditor.setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            nameEditor.setFont (font (type::body, Weight::regular));
            nameEditor.grabKeyboardFocus();
            repaint();
        }

        void commit()
        {
            juce::String err;
            if (owner.saveUserPresetByName (nameEditor.getText(), err))
            {
                owner.setSaveOverlayOpen (false);
            }
            else
            {
                errorText = err;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cCard());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Save User Preset", juce::Rectangle<int> (18, 14, getWidth() - 36, 26), juce::Justification::centredLeft, true);

            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::regular));
            g.drawText ("Saves A4 Reference (" + juce::String (owner.currentRefHz(), 1) + " Hz) and Output Mute ("
                        + (owner.isMuted() ? "Muted" : "Through") + ").",
                        juce::Rectangle<int> (18, 44, getWidth() - 36, 18), juce::Justification::centredLeft, true);

            if (errorText.isNotEmpty())
            {
                g.setColour (colour::danger);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (errorText, juce::Rectangle<int> (18, 108, getWidth() - 36, 18), juce::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            nameEditor.setBounds (18, 70, getWidth() - 36, 30);
            saveBtn.setBounds (getWidth() - 122, getHeight() - 44, 104, 30);
            cancelBtn.setBounds (getWidth() - 214, getHeight() - 44, 84, 30);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setSaveOverlayOpen (false);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        juce::TextEditor nameEditor;
        juce::TextButton cancelBtn { "Cancel" };
        juce::TextButton saveBtn { "Save preset" };
        juce::String errorText;
    };

    struct MrTunerView::DeletePresetOverlay final : public juce::Component
    {
        explicit DeletePresetOverlay (MrTunerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Delete user preset");

            cancelBtn.onClick = [this] { owner.setDeleteOverlayOpen (false); };
            confirmBtn.onClick = [this]
            {
                (void) owner.deleteCurrentUserPreset();
                owner.setDeleteOverlayOpen (false);
            };
            addAndMakeVisible (cancelBtn);
            addAndMakeVisible (confirmBtn);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cCard());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Delete User Preset", juce::Rectangle<int> (18, 14, getWidth() - 36, 26), juce::Justification::centredLeft, true);

            g.setColour (colour::textDim);
            g.setFont (font (type::body, Weight::regular));
            g.drawText ("Remove \"" + owner.currentPresetLabel() + "\" from your user preset library?",
                        juce::Rectangle<int> (18, 52, getWidth() - 36, 36), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            confirmBtn.setBounds (getWidth() - 134, getHeight() - 44, 116, 30);
            cancelBtn.setBounds (getWidth() - 226, getHeight() - 44, 84, 30);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setDeleteOverlayOpen (false);
                return true;
            }
            return false;
        }

        MrTunerView& owner;
        juce::TextButton cancelBtn { "Cancel" };
        juce::TextButton confirmBtn { "Delete preset" };
    };

    // =========================================================================
    // Constructor & Destructor
    // =========================================================================
    MrTunerView::MrTunerView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        setTitle ("Mr Tuner");

        // Header interactive controls
        logoLookBtn = std::make_unique<ActionButton> ("Mr Tuner Look", "Choose Look");
        logoLookBtn->onClick = [this] { setLookPickerOpen (! isLookPickerOpen()); };
        addAndMakeVisible (*logoLookBtn);

        prevPresetBtn = std::make_unique<ActionButton> ("Previous preset", "Load previous preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetBrowserBtn = std::make_unique<ActionButton> ("Choose preset", "Search and browse presets across all banks");
        presetBrowserBtn->onClick = [this] { EffectPresetView::open (studio, effectId, *presetBrowserBtn); };
        addAndMakeVisible (*presetBrowserBtn);

        nextPresetBtn = std::make_unique<ActionButton> ("Next preset", "Load next preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restorePresetBtn = std::make_unique<ActionButton> ("Restore current preset", "Restore active bank to loaded preset");
        restorePresetBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restorePresetBtn);

        abToggle = std::make_unique<BankToggle> (*this);
        addAndMakeVisible (*abToggle);

        copyBankBtn = std::make_unique<ActionButton> ("Copy A to B", "Copy active A/B bank to the other bank");
        copyBankBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyBankBtn);

        activeSwitch = std::make_unique<HeaderSwitch> (*this);
        addAndMakeVisible (*activeSwitch);

        // Display card controls
        meterTabBtn = std::make_unique<ActionButton> ("Meter mode", "Switch to center-zero arc meter view");
        meterTabBtn->onClick = [this] { setDisplayMode (DisplayMode::meter); };
        addAndMakeVisible (*meterTabBtn);

        strobeTabBtn = std::make_unique<ActionButton> ("Strobe mode", "Switch to 3-band directional strobe view");
        strobeTabBtn->onClick = [this] { setDisplayMode (DisplayMode::strobe); };
        addAndMakeVisible (*strobeTabBtn);

        holdBtn = std::make_unique<ActionButton> ("Hold pitch display", "Freeze pitch display, trail, and strobe while analysis continues");
        holdBtn->onClick = [this] { setHold (! holdActive); };
        addAndMakeVisible (*holdBtn);

        // Controls card interactive widgets
        refDownBtn = std::make_unique<ActionButton> ("Lower A4 reference", "Lower A4 reference by 0.5 Hz (Shift: 1.0 Hz)");
        refDownBtn->onClickWithMods = [this] (juce::ModifierKeys mods)
        {
            stepRefHz (mods.isShiftDown() ? -1.0f : -0.5f);
        };
        addAndMakeVisible (*refDownBtn);

        refReadout = std::make_unique<RefReadout> (*this);
        addAndMakeVisible (*refReadout);

        refUpBtn = std::make_unique<ActionButton> ("Raise A4 reference", "Raise A4 reference by 0.5 Hz (Shift: 1.0 Hz)");
        refUpBtn->onClickWithMods = [this] (juce::ModifierKeys mods)
        {
            stepRefHz (mods.isShiftDown() ? 1.0f : 0.5f);
        };
        addAndMakeVisible (*refUpBtn);

        instrumentBtn = std::make_unique<ActionButton> ("Target instrument", "Choose tuning instrument (Chromatic, Guitar, Drop D, Bass, Ukulele)");
        instrumentBtn->onClick = [this] { showInstrumentMenu (*instrumentBtn); };
        addAndMakeVisible (*instrumentBtn);

        autoTargetBtn = std::make_unique<ActionButton> ("Auto target", "Follow nearest equal-tempered semitone automatically");
        autoTargetBtn->onClick = [this] { setPinnedMidi (std::nullopt); };
        addAndMakeVisible (*autoTargetBtn);

        for (size_t i = 0; i < stringBtns.size(); ++i)
        {
            stringBtns[i] = std::make_unique<ActionButton> ("String target " + juce::String (static_cast<int> (i + 1)),
                                                            "Pin target string");
            stringBtns[i]->onClick = [this, i]
            {
                const auto list = stringsForInstrument (instMode);
                if (i < list.size())
                    setPinnedMidi (list[i].midi);
            };
            addChildComponent (*stringBtns[i]);
        }

        muteBtn = std::make_unique<ActionButton> ("Mute output", "Mute output silently while tuning (5 ms click-free fade; dry passthrough when off)");
        muteBtn->onClick = [this] { setMuted (! muted); };
        addAndMakeVisible (*muteBtn);

        // Footer interactive controls
        controlsDrawerBtn = std::make_unique<ActionButton> ("Controls - 2", "Open all host parameters drawer (A4 Ref and Mute)");
        controlsDrawerBtn->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsDrawerBtn);

        initBtn = std::make_unique<ActionButton> ("Init", "Initialize current bank to Standard A440");
        initBtn->onClick = [this] { initCurrentBank(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<ActionButton> ("Save preset", "Save current A4 reference and Mute as a user preset");
        saveBtn->onClick = [this] { setSaveOverlayOpen (true); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<ActionButton> ("Delete preset", "Delete selected user preset");
        deleteBtn->onClick = [this] { if (canDeleteCurrentPreset()) setDeleteOverlayOpen (true); };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<ActionButton> ("Help", "Open Mr Tuner quick guide (F1)");
        helpBtn->onClick = [this] { setHelpOpen (! isHelpOpen()); };
        addAndMakeVisible (*helpBtn);

        lookBtn = std::make_unique<ActionButton> ("Look", "Choose UI Look");
        lookBtn->onClick = [this] { setLookPickerOpen (! isLookPickerOpen()); };
        addAndMakeVisible (*lookBtn);

        undoBtn = std::make_unique<ActionButton> ("Undo", "Undo last edit (Ctrl+Z)");
        undoBtn->onClick = [this] { studio.undo(); };
        addAndMakeVisible (*undoBtn);

        redoBtn = std::make_unique<ActionButton> ("Redo", "Redo last edit (Ctrl+Shift+Z)");
        redoBtn->onClick = [this] { studio.redo(); };
        addAndMakeVisible (*redoBtn);

        zoomBtn = std::make_unique<ActionButton> ("Zoom", "Choose editor scale (50% - 200%)");
        zoomBtn->onClick = [this] { showZoomMenu (zoomBtn->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*zoomBtn);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        // Owner-contained overlays (added last so they always paint on top)
        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        addChildComponent (*controlsDrawer);

        helpOverlay = std::make_unique<HelpOverlay> (*this);
        addChildComponent (*helpOverlay);

        lookPickerOverlay = std::make_unique<LookPickerOverlay> (*this);
        addChildComponent (*lookPickerOverlay);

        savePresetOverlay = std::make_unique<SavePresetOverlay> (*this);
        addChildComponent (*savePresetOverlay);

        deletePresetOverlay = std::make_unique<DeletePresetOverlay> (*this);
        addChildComponent (*deletePresetOverlay);

        // Prepare detector off the audio thread
        detector.prepare (48000.0);
        preparedRate = 48000.0;
        analysisBuffer.assign (static_cast<size_t> (detector.windowSize()), 0.0f);

        loadedPresetBaseline["refHz"] = 440.0f;
        loadedPresetBaseline["mute"]  = 0.0f;
        reloadPresets();

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrTunerView::~MrTunerView()
    {
        stopTimer();
        clearHoldState();
        studio.removeListener (this);
    }

    // =========================================================================
    // Model & Host Helpers
    // =========================================================================
    model::Effect* MrTunerView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrTunerView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrTunerView::channel() const
    {
        int ch = 0;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrTunerView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    MrTunerView::LayoutGeom MrTunerView::computeGeom() const noexcept
    {
        LayoutGeom g;
        const float w = static_cast<float> (std::max (1, getWidth()));
        const float h = static_cast<float> (std::max (1, getHeight()));
        g.s = std::min (w / static_cast<float> (baseWidth), h / static_cast<float> (baseHeight));
        g.ox = (w - static_cast<float> (baseWidth) * g.s) * 0.5f;
        g.oy = (h - static_cast<float> (baseHeight) * g.s) * 0.5f;
        g.compact = g.s < 0.70f;
        return g;
    }

    // =========================================================================
    // Presets & A/B Banks
    // =========================================================================
    void MrTunerView::reloadPresets()
    {
        presetList.clear();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrTuner);
        for (const auto& bp : dsp::builtInPresets (dsp::EffectType::mrTuner))
        {
            PresetEntry pe;
            pe.id = juce::String::fromUTF8 (bp.id.c_str());
            pe.name = juce::String::fromUTF8 (bp.name.c_str());
            pe.group = juce::String::fromUTF8 (bp.group.c_str());
            pe.isFactory = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrTuner, bp);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = vals[i];
            presetList.push_back (std::move (pe));
        }

        for (const auto& up : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrTuner))
        {
            PresetEntry pe;
            pe.id = "user:" + up.name;
            pe.name = up.name;
            pe.group = "Yours";
            pe.isFactory = false;
            pe.file = up.file;
            const auto vals = effectPresets::valuesFor (up);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = vals[i];
            presetList.push_back (std::move (pe));
        }
    }

    void MrTunerView::updatePresetMatch (const model::Effect& fx)
    {
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (paramsEqual (fx.params, presetList[i].params))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = presetList[i].name;
                loadedPresetBaseline = presetList[i].params;
                presetModified = false;
                return;
            }
        }
        presetModified = ! paramsEqual (fx.params, loadedPresetBaseline);
    }

    void MrTunerView::selectBank (int bankIndex)
    {
        bankIndex = std::clamp (bankIndex, 0, 1);
        if (bankIndex == activeBank)
            return;

        if (const auto* e = effect())
        {
            bankParams[static_cast<size_t> (activeBank)] = e->params;
            bankInitialised[static_cast<size_t> (activeBank)] = true;
            activeBank = bankIndex;
            clearHoldState();
            strobePhase = 0.0;

            if (! bankInitialised[static_cast<size_t> (activeBank)])
            {
                bankParams[static_cast<size_t> (activeBank)] = e->params;
                bankInitialised[static_cast<size_t> (activeBank)] = true;
            }
            else
            {
                const auto target = bankParams[static_cast<size_t> (activeBank)];
                edit ([&target] (model::Effect& fx) { fx.params = target; }, true);
            }
            updateControlStates();
            repaint();
        }
    }

    void MrTunerView::copyActiveBankToOther()
    {
        const int other = 1 - activeBank;
        if (const auto* e = effect())
        {
            bankParams[static_cast<size_t> (activeBank)] = e->params;
            bankInitialised[static_cast<size_t> (activeBank)] = true;
            bankParams[static_cast<size_t> (other)] = e->params;
            bankInitialised[static_cast<size_t> (other)] = true;
            updateControlStates();
            repaint();
        }
    }

    void MrTunerView::restoreActiveBankToPreset()
    {
        const auto baseline = loadedPresetBaseline;
        clearHoldState();
        strobePhase = 0.0;
        bankParams[static_cast<size_t> (activeBank)] = baseline;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        edit ([&baseline] (model::Effect& fx)
        {
            for (const auto& [k, v] : baseline)
                fx.params[k] = v;
        }, true);
    }

    void MrTunerView::initCurrentBank()
    {
        std::map<std::string, float> initMap { { "refHz", 440.0f }, { "mute", 0.0f } };
        clearHoldState();
        strobePhase = 0.0;
        loadedPresetBaseline = initMap;
        loadedPresetName = "Standard A440";
        currentPresetIndex = 0;
        presetModified = false;
        bankParams[static_cast<size_t> (activeBank)] = initMap;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        edit ([&initMap] (model::Effect& fx)
        {
            for (const auto& [k, v] : initMap)
                fx.params[k] = v;
        }, true);
    }

    void MrTunerView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetList.empty())
            return;
        const int n = static_cast<int> (presetList.size());
        currentPresetIndex = currentPresetIndex < 0
            ? (delta >= 0 ? 0 : n - 1)
            : (((currentPresetIndex + delta) % n) + n) % n;
        const auto& chosen = presetList[static_cast<size_t> (currentPresetIndex)];
        loadedPresetBaseline = chosen.params;
        loadedPresetName = chosen.name;
        presetModified = false;
        clearHoldState();
        strobePhase = 0.0;
        bankParams[static_cast<size_t> (activeBank)] = chosen.params;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        edit ([&chosen] (model::Effect& fx)
        {
            for (const auto& [k, v] : chosen.params)
                fx.params[k] = v;
        }, true);
    }

    juce::String MrTunerView::currentPresetLabel() const
    {
        return loadedPresetName + (presetModified ? " *" : "");
    }

    bool MrTunerView::canDeleteCurrentPreset() const noexcept
    {
        return ! presetModified
            && currentPresetIndex >= 0
            && static_cast<size_t> (currentPresetIndex) < presetList.size()
            && ! presetList[static_cast<size_t> (currentPresetIndex)].isFactory;
    }

    bool MrTunerView::saveUserPresetByName (const juce::String& rawName, juce::String& errorOut)
    {
        const auto trimmed = rawName.trim();
        if (trimmed.isEmpty())
        {
            errorOut = "Enter a preset name.";
            return false;
        }
        reloadPresets();
        for (const auto& p : presetList)
        {
            if (p.name.equalsIgnoreCase (trimmed))
            {
                errorOut = "Choose a new, unique preset name.";
                return false;
            }
        }

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::mrTuner;
        up.name = trimmed;
        up.description = "User Mr Tuner preset (A4 = " + juce::String (refHz, 1) + " Hz, "
                       + (muted ? "Muted" : "Through") + ").";
        up.params["refHz"] = refHz;
        up.params["mute"]  = muted ? 1.0f : 0.0f;

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrTuner);
        const auto res = effectPresets::save (folder, up);
        if (res.failed())
        {
            errorOut = res.getErrorMessage();
            return false;
        }

        reloadPresets();
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (! presetList[i].isFactory && presetList[i].name.equalsIgnoreCase (trimmed))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = presetList[i].name;
                loadedPresetBaseline = presetList[i].params;
                presetModified = false;
                break;
            }
        }
        updateControlStates();
        repaint();
        return true;
    }

    bool MrTunerView::deleteCurrentUserPreset()
    {
        if (! canDeleteCurrentPreset())
            return false;
        const auto idx = static_cast<size_t> (currentPresetIndex);
        const auto fileToDelete = presetList[idx].file;
        if (fileToDelete.existsAsFile())
            (void) fileToDelete.deleteFile();
        reloadPresets();
        initCurrentBank();
        updateControlStates();
        repaint();
        return true;
    }

    // =========================================================================
    // View Preferences & Parameter Actions
    // =========================================================================
    void MrTunerView::setDisplayMode (DisplayMode m)
    {
        if (dispMode == m)
            return;
        dispMode = m;
        updateControlStates();
        repaint();
    }

    void MrTunerView::setInstrumentMode (InstrumentMode m)
    {
        if (instMode == m && ! pinnedTargetMidi.has_value())
            return;
        instMode = m;
        pinnedTargetMidi.reset();
        clearHoldState();
        layoutTargetRow (computeGeom());
        updateControlStates();
        updateAnnouncement (true);
        repaint();
    }

    void MrTunerView::setPinnedMidi (std::optional<int> midi)
    {
        if (pinnedTargetMidi == midi)
            return;
        pinnedTargetMidi = midi;
        clearHoldState();
        updateControlStates();
        updateAnnouncement (true);
        repaint();
    }

    void MrTunerView::setHold (bool enableHold)
    {
        if (enableHold)
        {
            if (bypassed)
                return;
            const auto& src = hasInjectedReading ? injectedReading : liveReading;
            if (! src.valid)
                return;
            holdActive = true;
            heldReading = src;
            heldTrail = liveTrail;
            heldStrobePhase = strobePhase;
        }
        else
        {
            if (! holdActive)
                return;
            holdActive = false;
            heldReading = {};
            heldTrail.clear();
            liveTrail.clear();
        }
        updateControlStates();
        updateAnnouncement (true);
        repaint();
    }

    void MrTunerView::clearHoldState()
    {
        if (! holdActive)
            return;
        holdActive = false;
        heldReading = {};
        heldTrail.clear();
    }

    void MrTunerView::setReducedMotionOverride (std::optional<bool> reduced)
    {
        reducedMotionOverride = reduced;
        repaint();
    }

    bool MrTunerView::isReducedMotionActive() const noexcept
    {
        return reducedMotionOverride.has_value() ? *reducedMotionOverride : setup::reducedMotionEnabled();
    }

    bool MrTunerView::commitRefHzText (const juce::String& text)
    {
        double parsed = 440.0;
        if (! parseRefHzInput (text, parsed))
            return false;
        const float next = std::clamp (static_cast<float> (parsed), 430.0f, 450.0f);
        if (std::abs (next - refHz) < 1.0e-4f)
            return true;
        clearHoldState();
        strobePhase = 0.0;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "refHz", true);
        edit ([next] (model::Effect& e) { e.params["refHz"] = next; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "refHz", false);
        return true;
    }

    void MrTunerView::stepRefHz (float deltaHz)
    {
        const float next = std::clamp (std::round ((refHz + deltaHz) * 10.0f) / 10.0f, 430.0f, 450.0f);
        if (std::abs (next - refHz) < 1.0e-4f)
            return;
        clearHoldState();
        strobePhase = 0.0;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "refHz", true);
        edit ([next] (model::Effect& e) { e.params["refHz"] = next; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "refHz", false);
    }

    void MrTunerView::setMuted (bool shouldMute)
    {
        if (muted == shouldMute)
            return;
        const float next = shouldMute ? 1.0f : 0.0f;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "mute", true);
        edit ([next] (model::Effect& e) { e.params["mute"] = next; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "mute", false);
    }

    void MrTunerView::setBypassed (bool shouldBypass)
    {
        if (bypassed == shouldBypass)
            return;
        clearHoldState();
        edit ([shouldBypass] (model::Effect& e) { e.bypassed = shouldBypass; }, true);
    }

    // =========================================================================
    // Owner-Contained Overlays
    // =========================================================================
    void MrTunerView::closeAllOverlays()
    {
        if (controlsDrawer != nullptr)      controlsDrawer->setVisible (false);
        if (helpOverlay != nullptr)         helpOverlay->setVisible (false);
        if (lookPickerOverlay != nullptr)   lookPickerOverlay->setVisible (false);
        if (savePresetOverlay != nullptr)   savePresetOverlay->setVisible (false);
        if (deletePresetOverlay != nullptr) deletePresetOverlay->setVisible (false);
        repaint();
    }

    void MrTunerView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        if (open)
        {
            closeAllOverlays();
            controlsDrawer->syncFromOwner();
            controlsDrawer->setVisible (true);
            controlsDrawer->toFront (true);
            controlsDrawer->grabKeyboardFocus();
        }
        else
        {
            controlsDrawer->setVisible (false);
        }
        repaint();
    }

    bool MrTunerView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    int MrTunerView::controlsDrawerParamCount() const noexcept
    {
        return static_cast<int> (dsp::paramSpecs (dsp::EffectType::mrTuner).size());
    }

    void MrTunerView::setHelpOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open)
        {
            closeAllOverlays();
            helpOverlay->setVisible (true);
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        else
        {
            helpOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrTunerView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrTunerView::setLookPickerOpen (bool open)
    {
        if (lookPickerOverlay == nullptr)
            return;
        if (open)
        {
            closeAllOverlays();
            lookPickerOverlay->refreshChoices();
            lookPickerOverlay->setVisible (true);
            lookPickerOverlay->toFront (true);
            lookPickerOverlay->grabKeyboardFocus();
        }
        else
        {
            lookPickerOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrTunerView::isLookPickerOpen() const noexcept
    {
        return lookPickerOverlay != nullptr && lookPickerOverlay->isVisible();
    }

    void MrTunerView::setSaveOverlayOpen (bool open)
    {
        if (savePresetOverlay == nullptr)
            return;
        if (open)
        {
            closeAllOverlays();
            savePresetOverlay->setVisible (true);
            savePresetOverlay->prepareOpen();
            savePresetOverlay->toFront (true);
        }
        else
        {
            savePresetOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrTunerView::isSaveOverlayOpen() const noexcept
    {
        return savePresetOverlay != nullptr && savePresetOverlay->isVisible();
    }

    void MrTunerView::setDeleteOverlayOpen (bool open)
    {
        if (deletePresetOverlay == nullptr)
            return;
        if (open && canDeleteCurrentPreset())
        {
            closeAllOverlays();
            deletePresetOverlay->setVisible (true);
            deletePresetOverlay->toFront (true);
            deletePresetOverlay->grabKeyboardFocus();
        }
        else
        {
            deletePresetOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrTunerView::isDeleteOverlayOpen() const noexcept
    {
        return deletePresetOverlay != nullptr && deletePresetOverlay->isVisible();
    }

    void MrTunerView::showInstrumentMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const std::array<InstrumentMode, 5> modes {
            InstrumentMode::chromatic, InstrumentMode::guitar, InstrumentMode::dropD,
            InstrumentMode::bass, InstrumentMode::ukulele
        };
        for (const auto m : modes)
        {
            menu.addItem (instrumentName (m), true, instMode == m,
                          [this, m] { setInstrumentMode (m); });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor));
    }

    void MrTunerView::showZoomMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f })
        {
            const int pctInt = juce::roundToInt (pct * 100.0f);
            menu.addItem (juce::String (pctInt) + "%", true, std::abs (cur - pct) < 0.03f,
                          [this, pct] { if (onScaleRequested) onScaleRequested (pct); });
        }
        menu.addSeparator();
        menu.addItem ("Reset to 100%", true, false,
                      [this] { if (onScaleRequested) onScaleRequested (defaultScale); });
        menu.addItem ("Save current size as default", true, false,
                      [cur] { MrTunerView::saveDefaultScale (cur); });
        menu.addItem ("Reset saved default size", true, false,
                      [] { MrTunerView::resetDefaultScale(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 }));
    }

    // =========================================================================
    // Status, Pitch Evaluation & Accessibility Announcements
    // =========================================================================
    juce::String MrTunerView::effectiveStatusText() const
    {
        const juce::String sep = "  " + utf8Middot() + "  ";
        if (bypassed)
            return "0 smp" + sep + "Bypass";
        return muted ? ("0 smp" + sep + "Muted") : ("0 smp" + sep + "Dry");
    }

    MrTunerView::PitchEvaluation MrTunerView::currentDisplayedPitch() const noexcept
    {
        if (bypassed)
            return {};
        const dsp::PitchReading& src = holdActive ? heldReading : (hasInjectedReading ? injectedReading : liveReading);
        if (! src.valid)
            return {};
        return evaluatePitch (src.frequencyHz, static_cast<double> (refHz), pinnedTargetMidi, src.confidence);
    }

    void MrTunerView::updateAnnouncement (bool force)
    {
        if (! force && announceAccumSec < kAnnounceIntervalSec)
            return;
        announceAccumSec = 0.0;

        juce::String msg;
        if (bypassed)
        {
            msg = "Bypassed";
        }
        else
        {
            const auto ev = currentDisplayedPitch();
            if (! ev.valid)
                msg = "No signal";
            else
                msg = ev.noteLabel + ", " + juce::String (ev.frequencyHz, 2) + " Hz, " + formatSignedCents (ev.cents) + " cents";
        }
        lastAnnouncement = msg;
    }

    // =========================================================================
    // Test / QA Injection & Real-Time Polling
    // =========================================================================
    void MrTunerView::injectReadingForTest (const dsp::PitchReading& r, bool appendToTrail)
    {
        hasInjectedReading = true;
        injectedReading = r;
        idleTicks = 0;
        if (appendToTrail && ! holdActive && ! bypassed)
        {
            liveTrail.push_back (r.valid ? r.frequencyHz : 0.0);
            while (liveTrail.size() > maxTrailSamples)
                liveTrail.pop_front();
        }
        updateControlStates();
        updateAnnouncement (true);
        repaint();
    }

    void MrTunerView::clearInjectedReadingForTest()
    {
        hasInjectedReading = false;
        injectedReading = {};
        liveReading = {};
        liveTrail.clear();
        clearHoldState();
        updateControlStates();
        updateAnnouncement (true);
        repaint();
    }

    void MrTunerView::setTrailFrequenciesForTest (const std::vector<double>& freqs)
    {
        liveTrail.clear();
        const size_t start = freqs.size() > maxTrailSamples ? (freqs.size() - maxTrailSamples) : 0;
        for (size_t i = start; i < freqs.size(); ++i)
            liveTrail.push_back (freqs[i]);
        if (holdActive)
            heldTrail = liveTrail;
        repaint();
    }

    void MrTunerView::setStrobePhaseForTest (double phase01)
    {
        double p = phase01 - std::floor (phase01);
        if (p < 0.0)
            p += 1.0;
        strobePhase = p;
        if (holdActive)
            heldStrobePhase = p;
        repaint();
    }

    void MrTunerView::stepTimerForTest (double dtSeconds)
    {
        advanceTimerLogic (dtSeconds, ! hasInjectedReading);
    }

    void MrTunerView::syncAutomationNow()
    {
        const int ch = channel();
        if (ch < 0)
            return;

        bool changedAny = false;
        if (refReadout == nullptr || ! refReadout->isEditing())
        {
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "refHz"))
            {
                const float clamped = std::clamp (*v, 430.0f, 450.0f);
                if (std::abs (clamped - refHz) > 1.0e-4f)
                {
                    refHz = clamped;
                    clearHoldState();
                    changedAny = true;
                }
            }
        }
        if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "mute"))
        {
            const bool nextMuted = *v >= 0.5f;
            if (nextMuted != muted)
            {
                muted = nextMuted;
                changedAny = true;
            }
        }
        if (changedAny)
        {
            if (controlsDrawer != nullptr && controlsDrawer->isVisible())
                controlsDrawer->syncFromOwner();
            updateControlStates();
            repaint();
        }
    }

    void MrTunerView::projectChanged() { refresh(); }
    void MrTunerView::libraryChanged() { reloadPresets(); refresh(); }

    void MrTunerView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        const float prevRef = refHz;
        const bool prevBypass = bypassed;

        bypassed = e->bypassed;
        const auto refIt = e->params.find ("refHz");
        refHz = refIt != e->params.end() ? std::clamp (refIt->second, 430.0f, 450.0f) : 440.0f;

        const auto muteIt = e->params.find ("mute");
        muted = muteIt != e->params.end() && muteIt->second >= 0.5f;

        if (std::abs (prevRef - refHz) > 1.0e-4f || prevBypass != bypassed)
            clearHoldState();

        bankParams[static_cast<size_t> (activeBank)] = e->params;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        updatePresetMatch (*e);

        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->syncFromOwner();

        updateControlStates();
        updateAnnouncement (true);
        repaint();
    }

    void MrTunerView::updateControlStates()
    {
        if (copyBankBtn != nullptr)
        {
            const juce::String tip = activeBank == 0 ? "Copy Bank A to Bank B" : "Copy Bank B to Bank A";
            copyBankBtn->setTitle (tip);
            copyBankBtn->setTooltip (tip);
        }
        if (holdBtn != nullptr)
        {
            const auto& src = hasInjectedReading ? injectedReading : liveReading;
            const bool canHold = ! bypassed && (src.valid || holdActive);
            holdBtn->setActionEnabled (canHold);
            holdBtn->setTogglePressed (holdActive);
            holdBtn->setTitle (holdActive ? "Release held reading" : "Hold pitch display");
        }
        if (deleteBtn != nullptr)
            deleteBtn->setActionEnabled (canDeleteCurrentPreset());
        if (undoBtn != nullptr)
            undoBtn->setActionEnabled (studio.canUndo());
        if (redoBtn != nullptr)
            redoBtn->setActionEnabled (studio.canRedo());
        if (meterTabBtn != nullptr)
            meterTabBtn->setTogglePressed (dispMode == DisplayMode::meter);
        if (strobeTabBtn != nullptr)
            strobeTabBtn->setTogglePressed (dispMode == DisplayMode::strobe);
        if (autoTargetBtn != nullptr)
            autoTargetBtn->setTogglePressed (! pinnedTargetMidi.has_value());
        if (muteBtn != nullptr)
            muteBtn->setTogglePressed (muted);

        const auto list = stringsForInstrument (instMode);
        for (size_t i = 0; i < stringBtns.size(); ++i)
        {
            const bool activeStr = i < list.size();
            stringBtns[i]->setVisible (activeStr);
            if (activeStr)
            {
                const juce::String lbl = "Target " + juce::String (list[i].label);
                stringBtns[i]->setTitle (lbl);
                stringBtns[i]->setTooltip ("Pin target string " + juce::String (list[i].label));
                stringBtns[i]->setTogglePressed (pinnedTargetMidi.has_value() && *pinnedTargetMidi == list[i].midi);
            }
        }
    }

    void MrTunerView::timerCallback()
    {
        if (! isVisible())
        {
            stopTimer();
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        double dt = 1.0 / 30.0;
        if (hasTimerClock)
        {
            dt = std::chrono::duration<double> (now - lastTimerClock).count();
            dt = std::clamp (dt, 0.001, 0.25);
        }
        lastTimerClock = now;
        hasTimerClock = true;

        advanceTimerLogic (dt, ! hasInjectedReading);
    }

    void MrTunerView::advanceTimerLogic (double dtSeconds, bool pollAudioEngine)
    {
        syncAutomationNow();

        bool needsRepaint = false;
        if (bypassed)
        {
            if (liveReading.valid)
            {
                liveReading = {};
                needsRepaint = true;
            }
            if (! liveTrail.empty())
            {
                liveTrail.clear();
                needsRepaint = true;
            }
            updateControlStates();
            if (needsRepaint)
                repaint();
            return;
        }

        if (pollAudioEngine)
        {
            const auto* fx = studio.player().builtInEffect (effectId);
            if (fx == nullptr)
            {
                if (liveReading.valid)
                {
                    liveReading = {};
                    needsRepaint = true;
                }
            }
            else
            {
                const auto written = dsp::mrTuner::samplesWritten (*fx);
                if (written == lastSamplesSeen)
                {
                    // Preserve native stale-stream check (~8 unchanged timer ticks at 30 Hz)
                    if (++idleTicks >= 8 && liveReading.valid)
                    {
                        liveReading = {};
                        needsRepaint = true;
                    }
                }
                else
                {
                    lastSamplesSeen = written;
                    idleTicks = 0;

                    const double sr = dsp::mrTuner::sampleRateOf (*fx);
                    if (std::abs (sr - preparedRate) > 1.0 && sr >= 22050.0)
                    {
                        detector.prepare (sr);
                        preparedRate = sr;
                        analysisBuffer.assign (static_cast<size_t> (detector.windowSize()), 0.0f);
                    }

                    const int want = detector.windowSize();
                    if (static_cast<int> (analysisBuffer.size()) < want)
                        analysisBuffer.assign (static_cast<size_t> (want), 0.0f);

                    const int got = dsp::mrTuner::readInput (*fx, analysisBuffer.data(), want);
                    if (got < want / 2)
                    {
                        if (liveReading.valid)
                        {
                            liveReading = {};
                            needsRepaint = true;
                        }
                    }
                    else
                    {
                        liveReading = detector.analyze (analysisBuffer.data(), got, static_cast<double> (refHz));
                        needsRepaint = true;
                    }
                }
            }
        }

        const dsp::PitchReading& activeSource = hasInjectedReading ? injectedReading : liveReading;

        // 50 ms Pitch Trail sampling (121 samples over 6 seconds)
        trailAccumSec += dtSeconds;
        while (trailAccumSec >= kTrailIntervalSec)
        {
            trailAccumSec -= kTrailIntervalSec;
            if (! holdActive)
            {
                liveTrail.push_back (activeSource.valid ? activeSource.frequencyHz : 0.0);
                while (liveTrail.size() > maxTrailSamples)
                    liveTrail.pop_front();
                needsRepaint = true;
            }
        }

        // Directional Strobe phase integration (0.07 cycles/sec/cent, frozen in +/-2 ct, Hold, or Reduced Motion)
        if (! holdActive && activeSource.valid)
        {
            const auto ev = evaluatePitch (activeSource.frequencyHz, static_cast<double> (refHz), pinnedTargetMidi, activeSource.confidence);
            const double nextPhase = advanceStrobePhase (strobePhase, ev.clampedCents, ev.inTune, dtSeconds, isReducedMotionActive());
            if (std::abs (nextPhase - strobePhase) > 1.0e-7)
            {
                strobePhase = nextPhase;
                if (dispMode == DisplayMode::strobe)
                    needsRepaint = true;
            }
        }

        announceAccumSec += dtSeconds;
        updateAnnouncement (false);
        updateControlStates();

        if (needsRepaint)
            repaint();
    }

    // =========================================================================
    // Events, Visibility & Layout
    // =========================================================================
    void MrTunerView::lookAndFeelChanged()
    {
        invalidateArcCache();
        if (lookPickerOverlay != nullptr && lookPickerOverlay->isVisible())
            lookPickerOverlay->refreshChoices();
        repaint();
    }

    void MrTunerView::visibilityChanged()
    {
        if (isVisible())
        {
            hasTimerClock = false;
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            stopTimer();
            clearHoldState();
        }
    }

    void MrTunerView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showZoomMenu (e.getScreenPosition());
    }

    bool MrTunerView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (isControlsDrawerOpen() || isHelpOpen() || isLookPickerOpen() || isSaveOverlayOpen() || isDeleteOverlayOpen())
            {
                closeAllOverlays();
                return true;
            }
        }
        if (k == juce::KeyPress::F1Key)
        {
            setHelpOpen (! isHelpOpen());
            return true;
        }
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = k.getTextCharacter();
            if (ch == 'z' || ch == 'Z')
            {
                if (k.getModifiers().isShiftDown())
                    studio.redo();
                else
                    studio.undo();
                return true;
            }
            if (ch == 'y' || ch == 'Y')
            {
                studio.redo();
                return true;
            }
        }
        return false;
    }

    void MrTunerView::layoutTargetRow (const LayoutGeom& g)
    {
        const auto list = stringsForInstrument (instMode);
        const size_t count = list.size();
        for (size_t i = 0; i < stringBtns.size(); ++i)
        {
            if (i < count)
            {
                const float w = 240.0f / static_cast<float> (count);
                stringBtns[i]->setBounds (g.rect (510.0f + static_cast<float> (i) * w, 454.0f, w - 5.0f, 37.0f));
                stringBtns[i]->setVisible (true);
            }
            else
            {
                stringBtns[i]->setVisible (false);
                stringBtns[i]->setBounds (0, 0, 0, 0);
            }
        }
    }

    void MrTunerView::resized()
    {
        const auto g = computeGeom();

        // Header hit targets (exact SVG 860->960 header mapping)
        auto hdrRect = [&g] (float x860, float y860, float w860, float h860)
        {
            return g.rect (x860 * kHeaderScale, y860 * kHeaderScale, w860 * kHeaderScale, h860 * kHeaderScale);
        };
        logoLookBtn->setBounds      (hdrRect ( 10.0f,  8.0f, 200.0f, 37.0f));
        prevPresetBtn->setBounds    (hdrRect (216.0f, 10.0f,  34.0f, 33.0f));
        presetBrowserBtn->setBounds (hdrRect (250.0f, 10.0f, 215.0f, 33.0f));
        nextPresetBtn->setBounds    (hdrRect (465.0f, 10.0f,  34.0f, 33.0f));
        restorePresetBtn->setBounds (hdrRect (506.0f, 10.0f,  34.0f, 33.0f));
        abToggle->setBounds         (hdrRect (561.0f, 10.0f,  72.0f, 33.0f));
        copyBankBtn->setBounds      (hdrRect (640.0f, 10.0f,  65.0f, 33.0f));
        activeSwitch->setBounds     (hdrRect (721.0f, 10.0f, 126.0f, 33.0f));

        // Display card controls
        meterTabBtn->setBounds  (g.rect ( 34.0f,  90.0f, 65.0f, 26.0f));
        strobeTabBtn->setBounds (g.rect (104.0f,  90.0f, 65.0f, 26.0f));
        holdBtn->setBounds      (g.rect ( 40.0f, 352.0f, 89.0f, 26.0f));

        // Controls card widgets
        refDownBtn->setBounds    (g.rect ( 30.0f, 454.0f,  38.0f, 37.0f));
        refReadout->setBounds    (g.rect ( 74.0f, 454.0f, 131.0f, 37.0f));
        refUpBtn->setBounds      (g.rect (211.0f, 454.0f,  38.0f, 37.0f));
        instrumentBtn->setBounds (g.rect (288.0f, 454.0f, 143.0f, 37.0f));
        autoTargetBtn->setBounds (g.rect (443.0f, 454.0f,  60.0f, 37.0f));
        layoutTargetRow (g);
        muteBtn->setBounds       (g.rect (783.0f, 454.0f, 145.0f, 37.0f));

        // Footer controls
        controlsDrawerBtn->setBounds (g.rect ( 12.0f, 526.0f, 118.0f, 29.0f));
        initBtn->setBounds           (g.rect (135.0f, 526.0f,  43.0f, 29.0f));
        saveBtn->setBounds           (g.rect (183.0f, 526.0f,  61.0f, 29.0f));
        deleteBtn->setBounds         (g.rect (247.0f, 526.0f,  60.0f, 29.0f));
        helpBtn->setBounds           (g.rect (311.0f, 526.0f,  70.0f, 29.0f));
        lookBtn->setBounds           (g.rect (388.0f, 526.0f, 172.0f, 29.0f));
        undoBtn->setBounds           (g.rect (570.0f, 526.0f,  39.0f, 29.0f));
        redoBtn->setBounds           (g.rect (610.0f, 526.0f,  38.0f, 29.0f));
        zoomBtn->setBounds           (g.rect (807.0f, 526.0f, 103.0f, 29.0f));
        resizeHandle->setBounds      (g.rect (911.0f, 525.0f,  44.0f, 31.0f));

        // Owner-contained overlays (centered inside owner with safe margin even at 50% scale)
        const auto mainOverlay = getLocalBounds().reduced (std::max (10, juce::roundToInt (60.0f * g.s)),
                                                           std::max (10, juce::roundToInt (44.0f * g.s)));
        const int drawerW = std::min (getWidth() - 20, std::max (340, juce::roundToInt (480.0f * g.s)));
        const int drawerH = std::min (getHeight() - 20, std::max (184, juce::roundToInt (204.0f * g.s)));
        if (controlsDrawer != nullptr)
            controlsDrawer->setBounds (getLocalBounds().withSizeKeepingCentre (drawerW, drawerH));
        if (helpOverlay != nullptr)
            helpOverlay->setBounds (mainOverlay);
        if (lookPickerOverlay != nullptr)
            lookPickerOverlay->setBounds (mainOverlay);

        const int smallW = std::min (getWidth() - 20, std::max (280, juce::roundToInt (380.0f * g.s)));
        const int smallH = std::min (getHeight() - 20, std::max (150, juce::roundToInt (176.0f * g.s)));
        if (savePresetOverlay != nullptr)
            savePresetOverlay->setBounds (getLocalBounds().withSizeKeepingCentre (smallW, smallH));
        if (deletePresetOverlay != nullptr)
            deletePresetOverlay->setBounds (getLocalBounds().withSizeKeepingCentre (smallW, std::min (smallH, 152)));

        invalidateArcCache();
    }

    juce::Rectangle<int> MrTunerView::meterTabBounds() const noexcept  { return meterTabBtn != nullptr ? meterTabBtn->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTunerView::strobeTabBounds() const noexcept { return strobeTabBtn != nullptr ? strobeTabBtn->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTunerView::holdButtonBounds() const noexcept { return holdBtn != nullptr ? holdBtn->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTunerView::refReadoutBounds() const noexcept { return refReadout != nullptr ? refReadout->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTunerView::muteButtonBounds() const noexcept { return muteBtn != nullptr ? muteBtn->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTunerView::helpButtonBounds() const noexcept { return helpBtn != nullptr ? helpBtn->getBounds() : juce::Rectangle<int>(); }

    // =========================================================================
    // Static Arc Ticks & Labels Cache (offscreen image for 30 Hz efficiency)
    // =========================================================================
    void MrTunerView::invalidateArcCache()
    {
        arcCache = {};
        arcCacheW = 0;
        arcCacheH = 0;
    }

    void MrTunerView::ensureArcCache (const LayoutGeom& g) const
    {
        const auto inset = g.rect (22.0f, 79.0f, 916.0f, 215.0f);
        const int w = std::max (1, inset.getWidth());
        const int h = std::max (1, inset.getHeight());
        const auto& lk = currentLook();
        const auto accArgb = colour::accent.getARGB();
        const auto plotArgb = cPlot().getARGB();

        if (arcCache.isValid() && arcCacheW == w && arcCacheH == h
            && arcCacheLookId == lk.id && arcCacheAccentArgb == accArgb && arcCachePlotArgb == plotArgb)
            return;

        arcCache = juce::Image (juce::Image::ARGB, w, h, true);
        arcCacheW = w;
        arcCacheH = h;
        arcCacheLookId = lk.id;
        arcCacheAccentArgb = accArgb;
        arcCachePlotArgb = plotArgb;

        juce::Graphics cg (arcCache);
        const float s = g.s;
        const float offX = static_cast<float> (inset.getX());
        const float offY = static_cast<float> (inset.getY());
        const float cx = g.px (static_cast<float> (kArcCenterX)) - offX;
        const float cy = g.py (static_cast<float> (kArcCenterY)) - offY;
        const float r = static_cast<float> (kArcRadius) * s;

        const auto coolCol = cCool();
        const auto warmCol = cWarm();
        const auto sigCol  = cSignal();
        const auto plotCol = cPlot();

        // Main arc sweep (-27 deg .. +27 deg) with cool -> signal -> warm linear gradient
        {
            const float arcR = (static_cast<float> (kArcRadius) - 2.0f) * s;
            const auto pL = arcPoint (cx, cy, arcR, -27.0);
            const auto pR = arcPoint (cx, cy, arcR, +27.0);
            juce::Path sweepPath;
            sweepPath.addCentredArc (cx, cy, arcR, arcR, 0.0f,
                                     static_cast<float> (-27.0 * std::numbers::pi / 180.0),
                                     static_cast<float> (+27.0 * std::numbers::pi / 180.0),
                                     true);
            juce::ColourGradient grad (coolCol, pL.x, pL.y, warmCol, pR.x, pR.y, false);
            grad.addColour (0.5, sigCol);
            cg.setGradientFill (grad);
            cg.strokePath (sweepPath, juce::PathStrokeType (std::max (1.2f, 2.2f * s),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
        }

        // Center +/-2 cent highlight bar (-1.08 deg .. +1.08 deg) at r + 4
        {
            const float hiR = (static_cast<float> (kArcRadius) + 4.0f) * s;
            juce::Path hiPath;
            hiPath.addCentredArc (cx, cy, hiR, hiR, 0.0f,
                                  static_cast<float> (-1.08 * std::numbers::pi / 180.0),
                                  static_cast<float> (+1.08 * std::numbers::pi / 180.0),
                                  true);
            cg.setColour (sigCol);
            cg.strokePath (hiPath, juce::PathStrokeType (std::max (3.0f, 6.0f * s),
                                                         juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
        }

        // 101 ticks (-50..+50): fine (1 ct), medium (5 ct), major (10 ct) + numeric labels
        for (int i = -50; i <= 50; ++i)
        {
            const bool big = (i % 10 == 0);
            const bool mid = (i % 5 == 0);
            const double ang = static_cast<double> (i) * kDegPerCent;
            const juce::Colour baseCol = i < -2 ? coolCol : (i > 2 ? warmCol : sigCol);
            const juce::Colour tickCol = (i == 0) ? sigCol : plotCol.interpolatedWith (baseCol, big ? 0.97f : (mid ? 0.85f : 0.55f));
            const float rOuter = (static_cast<float> (kArcRadius) - 9.0f) * s;
            const float rInner = (static_cast<float> (kArcRadius) - (big ? 29.0f : (mid ? 23.0f : 16.0f))) * s;
            const auto p0 = arcPoint (cx, cy, rOuter, ang);
            const auto p1 = arcPoint (cx, cy, rInner, ang);
            cg.setColour (tickCol);
            cg.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.8f, (big ? 2.4f : 1.45f) * s));

            if (big)
            {
                const auto lp = arcPoint (cx, cy, (static_cast<float> (kArcRadius) - 41.0f) * s, ang);
                const juce::String lbl = i == 0 ? "0" : (i > 0 ? ("+" + juce::String (i)) : (utf8Minus() + juce::String (-i)));
                cg.setColour (i == 0 ? sigCol : colour::textDim);
                cg.setFont (monoFont (std::clamp ((i == 0 ? 13.0f : 11.8f) * s, 6.2f, 24.0f)));
                const float boxW = 34.0f * s;
                const float boxH = 15.0f * s;
                cg.drawFittedText (lbl,
                                   juce::Rectangle<int> (juce::roundToInt (lp.x - boxW * 0.5f),
                                                         juce::roundToInt (lp.y - boxH * 0.5f),
                                                         std::max (12, juce::roundToInt (boxW)),
                                                         std::max (9, juce::roundToInt (boxH))),
                                   juce::Justification::centred, 1, 0.72f);
            }
        }

        // FLAT / SHARP end labels
        cg.setFont (font (std::clamp (10.8f * s, 7.5f, 20.0f), Weight::semibold));
        cg.setColour (coolCol);
        cg.drawFittedText ("FLAT",
                           juce::Rectangle<int> (juce::roundToInt (g.px (52.0f) - offX),
                                                 juce::roundToInt (g.py (196.0f) - offY),
                                                 std::max (20, juce::roundToInt (54.0f * s)),
                                                 std::max (10, juce::roundToInt (16.0f * s))),
                           juce::Justification::centred, 1, 0.72f);

        cg.setColour (warmCol);
        cg.drawFittedText ("SHARP",
                           juce::Rectangle<int> (juce::roundToInt (g.px (850.0f) - offX),
                                                 juce::roundToInt (g.py (196.0f) - offY),
                                                 std::max (24, juce::roundToInt (62.0f * s)),
                                                 std::max (10, juce::roundToInt (16.0f * s))),
                           juce::Justification::centred, 1, 0.72f);

        (void) r;
    }

    // =========================================================================
    // Main Paint & Sub-Renderers (960 x 560 v5.1 specification)
    // =========================================================================
    void MrTunerView::paint (juce::Graphics& g)
    {
        const auto geom = computeGeom();
        const float s = geom.s;

        // Outer chassis background + rounded frame
        g.fillAll (cPlot());
        const auto chassis = geom.rectF (1.0f, 1.0f, 958.0f, 558.0f);
        g.setColour (cChassis());
        g.fillRoundedRectangle (chassis, 14.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (chassis, 14.0f * s, std::max (1.0f, 1.2f * s));

        paintHeader (g, geom);
        paintDisplayCard (g, geom);
        paintControlsCard (g, geom);
        paintFooter (g, geom);
    }

    void MrTunerView::paintHeader (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const float hs = s * kHeaderScale;
        const bool small = geom.compact;

        // Header backing bar (0..58)
        g.setColour (cCard());
        g.fillRoundedRectangle (geom.rectF (2.0f, 2.0f, 956.0f, 55.0f), 12.0f * s);
        g.fillRect (geom.rectF (2.0f, 42.0f, 956.0f, 16.0f));
        g.setColour (cHair());
        g.drawLine (geom.px (3.0f), geom.py (58.0f), geom.px (957.0f), geom.py (58.0f), std::max (0.8f, 1.0f * s));

        auto hr = [&geom] (float x, float y, float w, float h)
        {
            return geom.rectF (x * kHeaderScale, y * kHeaderScale, w * kHeaderScale, h * kHeaderScale);
        };

        // 1. Tuning fork badge + Title + Subtitle
        const auto badge = hr (13.0f, 10.0f, 33.0f, 33.0f);
        g.setColour (cCard().interpolatedWith (colour::accent, 0.10f));
        g.fillRoundedRectangle (badge, 8.0f * hs);
        g.setColour (cCard().interpolatedWith (colour::accent, 0.30f));
        g.drawRoundedRectangle (badge, 8.0f * hs, std::max (0.8f, 1.0f * s));
        drawTuningForkIcon (g, badge.withSizeKeepingCentre (22.0f * hs, 22.0f * hs), colour::accent, 1.85f);

        g.setColour (colour::text);
        if (small)
        {
            g.setFont (font (std::clamp (19.5f * hs, 11.0f, 34.0f), Weight::semibold));
            g.drawFittedText ("Mr Tuner", hr (55.0f, 12.0f, 152.0f, 30.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
        }
        else
        {
            g.setFont (font (std::clamp (17.0f * hs, 10.0f, 34.0f), Weight::semibold));
            g.drawFittedText ("Mr Tuner", hr (55.0f, 9.0f, 154.0f, 20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.8f * hs, 8.0f, 22.0f), Weight::medium));
            g.drawFittedText ("Monophonic precision tuner", hr (55.0f, 28.0f, 158.0f, 15.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
        }

        // 2. Unified Preset navigation bar (< | [search] Preset [v] | >)
        const auto pBar = hr (216.0f, 10.0f, 283.0f, 33.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (pBar, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (pBar, 7.0f * hs, std::max (0.8f, 1.0f * s));

        tabler::draw (g, tabler::Icon::chevronLeft,  hr (225.0f, 18.5f, 16.0f, 16.0f), colour::text, 1.8f);
        tabler::draw (g, tabler::Icon::chevronRight, hr (474.0f, 18.5f, 16.0f, 16.0f), colour::text, 1.8f);
        g.setColour (cHair());
        g.drawLine (geom.px (250.0f * kHeaderScale), geom.py (15.0f * kHeaderScale),
                    geom.px (250.0f * kHeaderScale), geom.py (38.0f * kHeaderScale), std::max (0.8f, 1.0f * s));
        g.drawLine (geom.px (465.0f * kHeaderScale), geom.py (15.0f * kHeaderScale),
                    geom.px (465.0f * kHeaderScale), geom.py (38.0f * kHeaderScale), std::max (0.8f, 1.0f * s));

        tabler::draw (g, tabler::Icon::search, hr (257.0f, 19.5f, 14.0f, 14.0f), colour::textDim, 1.8f);
        drawChevronDown (g, hr (444.0f, 19.5f, 14.0f, 14.0f), colour::textDim, std::max (1.2f, 1.7f * s));

        const int charLim = small ? 17 : 25;
        juce::String dispName = loadedPresetName;
        if (dispName.length() > charLim)
            dispName = dispName.substring (0, charLim - 1).trimEnd() + utf8Ellipsis();
        if (presetModified)
            dispName += " *";

        const float pFontSz = small ? 14.0f : (loadedPresetName.length() > 21 ? 11.4f : 12.4f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp (pFontSz * hs, 8.5f, 26.0f), Weight::semibold));
        g.drawFittedText (dispName, hr (277.0f, 12.0f, 164.0f, 29.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);

        // 3. Restore icon button
        const auto restR = hr (506.0f, 10.0f, 34.0f, 33.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (restR, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (restR, 7.0f * hs, std::max (0.8f, 1.0f * s));
        tabler::draw (g, tabler::Icon::restore, restR.withSizeKeepingCentre (17.0f * hs, 17.0f * hs), colour::text, 1.8f);

        // Divider
        g.setColour (cHair());
        g.drawLine (geom.px (550.0f * kHeaderScale), geom.py (13.0f * kHeaderScale),
                    geom.px (550.0f * kHeaderScale), geom.py (40.0f * kHeaderScale), std::max (0.8f, 1.0f * s));

        // 4. A | B Bank selector
        const auto abR = hr (561.0f, 10.0f, 72.0f, 33.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (abR, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (abR, 7.0f * hs, std::max (0.8f, 1.0f * s));

        const auto activePill = hr (564.0f + 33.0f * static_cast<float> (activeBank), 13.0f, 33.0f, 27.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (activePill, 5.0f * hs);

        g.setFont (font (std::clamp ((small ? 15.0f : 12.8f) * hs, 9.0f, 26.0f), Weight::semibold));
        g.setColour (activeBank == 0 ? colour::onAccent : colour::textDim);
        g.drawText ("A", hr (564.0f, 12.0f, 33.0f, 29.0f), juce::Justification::centred, false);
        g.setColour (activeBank == 1 ? colour::onAccent : colour::textDim);
        g.drawText ("B", hr (597.0f, 12.0f, 33.0f, 29.0f), juce::Justification::centred, false);

        // 5. Directional A -> B / B -> A Copy button
        const auto cpR = hr (640.0f, 10.0f, 65.0f, 33.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (cpR, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (cpR, 7.0f * hs, std::max (0.8f, 1.0f * s));
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.0f * hs, 9.0f, 26.0f), Weight::semibold));
        g.drawText (activeBank == 0 ? "A" : "B", hr (642.0f, 12.0f, 22.0f, 29.0f), juce::Justification::centred, false);
        tabler::draw (g, tabler::Icon::copyArrowRight, hr (665.5f, 19.5f, 14.0f, 14.0f), colour::text, 1.8f);
        g.drawText (activeBank == 0 ? "B" : "A", hr (681.0f, 12.0f, 22.0f, 29.0f), juce::Justification::centred, false);

        // Divider
        g.setColour (cHair());
        g.drawLine (geom.px (716.0f * kHeaderScale), geom.py (13.0f * kHeaderScale),
                    geom.px (716.0f * kHeaderScale), geom.py (40.0f * kHeaderScale), std::max (0.8f, 1.0f * s));

        // 6. Active / Bypass switch
        const bool isAct = ! bypassed;
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((small ? 14.2f : 12.6f) * hs, 8.5f, 25.0f), Weight::semibold));
        const juce::String actText = isAct ? "Active" : (small ? "Bypass" : "Bypassed");
        g.drawFittedText (actText, hr (720.0f, 12.0f, 72.0f, 29.0f).toNearestInt(), juce::Justification::centredRight, 1, 0.72f);

        const auto swTrack = hr (800.0f, 16.0f, 44.0f, 21.0f);
        g.setColour (isAct ? colour::accent : cControl());
        g.fillRoundedRectangle (swTrack, swTrack.getHeight() * 0.5f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (swTrack, swTrack.getHeight() * 0.5f, std::max (0.8f, 1.0f * s));

        const float thumbR = 7.2f * hs;
        const float thumbCx = geom.px ((isAct ? 833.0f : 811.0f) * kHeaderScale);
        const float thumbCy = geom.py (26.5f * kHeaderScale);
        g.setColour (isAct ? colour::onAccent : colour::textDim);
        g.fillEllipse (thumbCx - thumbR, thumbCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    }

    void MrTunerView::paintDisplayCard (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const auto ev = currentDisplayedPitch();
        const auto coolCol = cCool();
        const auto warmCol = cWarm();
        const auto sigCol  = cSignal();
        const juce::Colour hi = ev.valid ? (ev.inTune ? sigCol : (ev.cents < 0.0 ? coolCol : warmCol)) : colour::textDim;

        // Outer display card + inner inset surface
        const auto cardR = geom.rectF (12.0f, 69.0f, 936.0f, 334.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (cardR, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (cardR, 10.0f * s, std::max (0.8f, 1.0f * s));

        const auto insetR = geom.rectF (22.0f, 79.0f, 916.0f, 314.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (insetR, 7.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (insetR, 7.0f * s, std::max (0.8f, 1.0f * s));

        // Top bar inside inset: Meter / Strobe tabs, Live/Held/Bypassed status, Confidence 20 bars + %
        auto drawModeTab = [&] (float x, const juce::String& label, bool active)
        {
            const auto r = geom.rectF (x, 90.0f, 65.0f, 26.0f);
            g.setColour (active ? colour::accent : cControl());
            g.fillRoundedRectangle (r, 6.0f * s);
            g.setColour (active ? colour::accent : cHair());
            g.drawRoundedRectangle (r, 6.0f * s, std::max (0.8f, 1.0f * s));
            g.setColour (active ? colour::onAccent : colour::text);
            g.setFont (font (std::clamp (12.0f * s, 8.0f, 24.0f), Weight::semibold));
            g.drawFittedText (label, r.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        };
        drawModeTab (34.0f,  "Meter",  dispMode == DisplayMode::meter);
        drawModeTab (104.0f, "Strobe", dispMode == DisplayMode::strobe);

        // Live status dot + text (native DAW states only: Live / Held / Listening / Bypassed)
        const float dotR = 3.6f * s;
        const float dotX = geom.px (199.0f);
        const float dotY = geom.py (103.0f);
        g.setColour (ev.valid ? hi : colour::textDim);
        g.fillEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);

        const juce::String stateWord = bypassed ? "Bypassed"
            : holdActive ? "Held"
            : ev.valid ? "Live"
            : "Listening";
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 24.0f), Weight::semibold));
        g.drawFittedText (stateWord, geom.rect (210.0f, 92.0f, 110.0f, 22.0f), juce::Justification::centredLeft, 1, 0.72f);

        // Confidence label, 20 bars, and numeric percentage
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 24.0f), Weight::semibold));
        g.drawFittedText ("Confidence", geom.rect (686.0f, 92.0f, 78.0f, 22.0f), juce::Justification::centredRight, 1, 0.72f);

        const int filledBars = ev.valid ? juce::roundToInt (ev.confidence * 20.0f) : 0;
        for (int i = 0; i < 20; ++i)
        {
            const auto barR = geom.rectF (770.0f + static_cast<float> (i) * 5.3f, 98.0f, 3.6f, 11.0f);
            g.setColour (i < filledBars ? coolCol : cHair());
            g.fillRoundedRectangle (barR, 1.5f * s);
        }

        const int confPct = ev.valid ? juce::roundToInt (ev.confidence * 100.0f) : 0;
        g.setColour (ev.valid ? colour::text : colour::textDim);
        g.setFont (monoFont (std::clamp (13.0f * s, 8.0f, 25.0f)));
        g.drawFittedText (juce::String (confPct) + "%", geom.rect (880.0f, 92.0f, 42.0f, 22.0f), juce::Justification::centredRight, 1, 0.72f);

        // Primary display: Meter Arc or Directional Strobe
        if (dispMode == DisplayMode::meter)
            paintMeterArc (g, geom, ev, hi);
        else
            paintStrobeDisplay (g, geom, ev, hi);

        // Center target note + status pill
        const juce::String noteStr = ev.valid ? ev.noteLabel : utf8EnDash();
        const float noteSize = (noteStr.length() > 2 ? 66.0f : 78.0f) * s;
        g.setColour (ev.valid ? colour::text : colour::textDim);
        g.setFont (font (std::clamp (noteSize, 26.0f, 160.0f), Weight::semibold));
        g.drawFittedText (noteStr, geom.rect (386.0f, 182.0f, 188.0f, 74.0f), juce::Justification::centred, 1, 0.65f);

        const auto statusPill = geom.rectF (419.0f, 258.0f, 122.0f, 24.0f);
        g.setColour (cPlot().interpolatedWith (hi, 0.11f));
        g.fillRoundedRectangle (statusPill, 12.0f * s);
        g.setColour (cPlot().interpolatedWith (hi, 0.38f));
        g.drawRoundedRectangle (statusPill, 12.0f * s, std::max (0.8f, 1.0f * s));

        const juce::String statusText = bypassed ? "BYPASSED"
            : ! ev.valid ? "NO SIGNAL"
            : ev.inTune ? "IN TUNE"
            : ev.cents < 0.0 ? "TUNE UP"
            : "TUNE DOWN";

        g.setColour (hi);
        g.setFont (font (std::clamp (11.7f * s, 7.5f, 23.0f), Weight::semibold));
        if (ev.valid && ev.inTune)
        {
            tabler::draw (g, tabler::Icon::check, geom.rectF (443.5f, 262.5f, 15.0f, 15.0f), hi, 1.85f);
            g.drawFittedText (statusText, geom.rect (460.0f, 258.0f, 70.0f, 24.0f), juce::Justification::centredLeft, 1, 0.72f);
        }
        else
        {
            g.drawFittedText (statusText, statusPill.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        // Left & Right numerical readouts (centers at x=280 and x=680)
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.8f * s, 6.5f, 21.0f), Weight::semibold));
        g.drawFittedText ("FREQUENCY", geom.rect (180.0f, 213.0f, 200.0f, 15.0f), juce::Justification::centred, 1, 0.75f);
        g.drawFittedText ("DEVIATION", geom.rect (580.0f, 213.0f, 200.0f, 15.0f), juce::Justification::centred, 1, 0.75f);

        const juce::String freqStr = ev.valid ? (juce::String (ev.frequencyHz, 2) + " Hz") : "-- Hz";
        const juce::String devStr  = ev.valid ? (formatSignedCents (ev.cents) + " ct") : "-- ct";
        g.setFont (monoFont (std::clamp (25.0f * s, 12.0f, 50.0f)));
        g.setColour (ev.valid ? colour::text : colour::textDim);
        g.drawFittedText (freqStr, geom.rect (176.0f, 228.0f, 208.0f, 32.0f), juce::Justification::centred, 1, 0.65f);
        g.setColour (hi);
        g.drawFittedText (devStr, geom.rect (576.0f, 228.0f, 208.0f, 32.0f), juce::Justification::centred, 1, 0.65f);

        const juce::String freqSub = ev.valid
            ? ("Target  " + juce::String (ev.targetHz, 2) + " Hz")
            : (bypassed ? "Bypassed (output dry)" : "Listening for a note");
        juce::String devSub;
        if (! ev.valid)
            devSub = bypassed ? "Audio passes unmodified" : "Waiting for pitch";
        else if (ev.inTune)
            devSub = "Within " + utf8PlusMin() + "2 cents";
        else
            devSub = (ev.cents < 0.0 ? juce::String ("Flat") : juce::String ("Sharp"))
                   + (ev.offScale ? ("  " + utf8Middot() + "  Off scale") : juce::String());

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 7.5f, 24.0f), Weight::medium));
        g.drawFittedText (freqSub, geom.rect (176.0f, 261.0f, 208.0f, 20.0f), juce::Justification::centred, 1, 0.72f);
        g.drawFittedText (devSub,  geom.rect (576.0f, 261.0f, 208.0f, 20.0f), juce::Justification::centred, 1, 0.72f);

        // Pitch Trail section (y=294..384)
        paintPitchTrail (g, geom, ev, hi);
    }

    void MrTunerView::paintMeterArc (juce::Graphics& g, const LayoutGeom& geom, const PitchEvaluation& ev, juce::Colour hi) const
    {
        const float s = geom.s;
        const auto inset = geom.rect (22.0f, 79.0f, 916.0f, 215.0f);

        // Soft radial halo behind active center reading (true elliptical falloff to 0 alpha on both axes)
        if (ev.valid)
        {
            const float hx = geom.px (480.0f);
            const float hy = geom.py (202.0f);
            const float rx = 219.0f * s;
            const float ry = 90.0f * s;
            juce::Graphics::ScopedSaveState haloState (g);
            g.reduceClipRegion (inset);
            g.addTransform (juce::AffineTransform::scale (rx / ry, 1.0f, hx, hy));
            juce::ColourGradient halo (hi.withAlpha (0.14f), hx, hy, hi.withAlpha (0.0f), hx + ry, hy, true);
            g.setGradientFill (halo);
            g.fillEllipse (hx - ry, hy - ry, ry * 2.0f, ry * 2.0f);
        }

        // Draw cached static arc, center zone, ticks & numeric labels
        ensureArcCache (geom);
        if (arcCache.isValid())
            g.drawImageAt (arcCache, inset.getX(), inset.getY());

        // Dynamic indicator triangle + pointer + pivot ring
        if (ev.valid)
        {
            const float cx = geom.px (static_cast<float> (kArcCenterX));
            const float cy = geom.py (static_cast<float> (kArcCenterY));
            const float angleRad = static_cast<float> (ev.clampedCents * kDegPerCent * (std::numbers::pi / 180.0));

            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (geom.rect (23.0f, 80.0f, 914.0f, 214.0f));
            g.addTransform (juce::AffineTransform::rotation (angleRad, cx, cy));

            // Top marker triangle (-7,-897 -> 0,-886 -> 7,-897)
            juce::Path tri;
            tri.addTriangle (cx - 7.0f * s, cy - 897.0f * s,
                             cx,            cy - 886.0f * s,
                             cx + 7.0f * s, cy - 897.0f * s);
            g.setColour (hi);
            g.fillPath (tri);
            g.strokePath (tri, juce::PathStrokeType (std::max (0.8f, 1.25f * s)));

            // Tapered pointer needle (-2,-886 -> 2,-886 -> 0,-848)
            juce::Path needle;
            needle.addTriangle (cx - 2.0f * s, cy - 886.0f * s,
                                cx + 2.0f * s, cy - 886.0f * s,
                                cx,            cy - 848.0f * s);
            g.fillPath (needle);

            // Pivot circle at (0, -881), r=5
            const float pr = 5.0f * s;
            const float py = cy - 881.0f * s;
            g.setColour (cPlot());
            g.fillEllipse (cx - pr, py - pr, pr * 2.0f, pr * 2.0f);
            g.setColour (hi);
            g.drawEllipse (cx - pr, py - pr, pr * 2.0f, pr * 2.0f, std::max (1.4f, 2.8f * s));
        }
    }

    void MrTunerView::paintStrobeDisplay (juce::Graphics& g, const LayoutGeom& geom, const PitchEvaluation& ev, juce::Colour hi) const
    {
        const float s = geom.s;
        const auto coolCol = cCool();
        const auto warmCol = cWarm();
        const auto plotCol = cPlot();
        const auto fineCol = cFine();
        const bool reduced = isReducedMotionActive();
        const double phase = currentStrobePhase();

        g.setColour (hi);
        g.setFont (font (std::clamp (10.8f * s, 7.5f, 20.0f), Weight::semibold));
        const juce::String strobeTitle = reduced
            ? (ev.valid && ! ev.inTune ? (ev.cents < 0.0 ? (utf8LeftArr() + " STROBE (STATIC)") : ("STROBE (STATIC) " + utf8RightArr()))
                                       : "STROBE (STATIC)")
            : "STROBE";
        g.drawFittedText (strobeTitle, geom.rect (350.0f, 92.0f, 260.0f, 18.0f), juce::Justification::centred, 1, 0.72f);

        // Clipped 3-band harmonic strobe strip (62, 128, 836, 53)
        const auto slotR = geom.rectF (62.0f, 128.0f, 836.0f, 53.0f);
        {
            juce::Graphics::ScopedSaveState state (g);
            juce::Path clipPath;
            clipPath.addRoundedRectangle (slotR, 6.0f * s);
            g.reduceClipRegion (clipPath);

            g.setColour (plotCol);
            g.fillRect (slotR);

            for (int row = 0; row < 3; ++row)
            {
                const float period = 15.0f * static_cast<float> (1 << row); // 15, 30, 60 logical px
                const float barW = period * 0.56f;
                const int maxIdx = static_cast<int> (std::ceil (840.0f / period)) + 2;
                for (int i = -2; i <= maxIdx; ++i)
                {
                    const float lx = 62.0f + period * (static_cast<float> (i) + static_cast<float> (phase));
                    const float distFrac = std::clamp (1.0f - std::abs (lx - 480.0f) / 555.0f, 0.0f, 1.0f);
                    const juce::Colour col = ev.valid
                        ? plotCol.interpolatedWith (hi, std::clamp (0.45f + 0.50f * distFrac, 0.20f, 0.96f))
                        : fineCol;
                    g.setColour (col);
                    g.fillRoundedRectangle (geom.rectF (lx, 128.0f + static_cast<float> (row) * 18.0f, barW, 15.0f), 2.0f * s);
                }
            }
        }

        // Center vertical reference bar (478.5, 123, 3, 63)
        g.setColour (colour::text);
        g.fillRoundedRectangle (geom.rectF (478.5f, 123.0f, 3.0f, 63.0f), 1.5f * s);

        // Directional labels (<- FLAT, SHARP ->)
        g.setFont (font (std::clamp (10.8f * s, 7.5f, 20.0f), Weight::semibold));
        g.setColour (coolCol);
        g.drawFittedText (utf8LeftArr() + " FLAT", geom.rect (62.0f, 190.0f, 88.0f, 18.0f), juce::Justification::centredLeft, 1, 0.72f);
        g.setColour (warmCol);
        g.drawFittedText ("SHARP " + utf8RightArr(), geom.rect (810.0f, 190.0f, 88.0f, 18.0f), juce::Justification::centredRight, 1, 0.72f);
    }

    void MrTunerView::paintPitchTrail (juce::Graphics& g, const LayoutGeom& geom, const PitchEvaluation& ev, juce::Colour hi) const
    {
        const float s = geom.s;
        const auto plotCol = cPlot();
        const auto fineCol = cFine();
        const auto axisCol = cAxis();
        const auto coolCol = cCool();
        const auto sigCol  = cSignal();

        // Divider at y=294
        g.setColour (fineCol);
        g.drawLine (geom.px (35.0f), geom.py (294.0f), geom.px (925.0f), geom.py (294.0f), std::max (0.8f, 1.0f * s));

        // Left metadata + Hold/Release button
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 20.0f), Weight::semibold));
        g.drawFittedText ("PITCH TRAIL", geom.rect (40.0f, 307.0f, 120.0f, 16.0f), juce::Justification::centredLeft, 1, 0.75f);
        g.setFont (font (std::clamp (12.0f * s, 7.5f, 22.0f), Weight::medium));
        g.drawFittedText ("Last 6 seconds", geom.rect (40.0f, 326.0f, 120.0f, 18.0f), juce::Justification::centredLeft, 1, 0.75f);

        const auto holdR = geom.rectF (40.0f, 352.0f, 89.0f, 26.0f);
        const bool holdEnabled = ! bypassed && ((hasInjectedReading ? injectedReading.valid : liveReading.valid) || holdActive);
        g.setColour (holdActive ? colour::accent : cControl().withMultipliedAlpha (holdEnabled ? 1.0f : 0.55f));
        g.fillRoundedRectangle (holdR, 6.0f * s);
        g.setColour (holdActive ? colour::accent : cHair());
        g.drawRoundedRectangle (holdR, 6.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (holdActive ? colour::onAccent : (holdEnabled ? colour::text : colour::textFaint));
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 23.0f), Weight::semibold));
        g.drawFittedText (holdActive ? "Release" : "Hold", holdR.toNearestInt(), juce::Justification::centred, 1, 0.72f);

        // Trail plot box (x=190..905, y=302..376, center y=339, 0.68 px/cent)
        constexpr float x0 = 190.0f;
        constexpr float x1 = 905.0f;
        constexpr float ym = 339.0f;
        const auto boxR = geom.rectF (x0, 302.0f, x1 - x0, 74.0f);
        g.setColour (plotCol.interpolatedWith (cCard(), 0.29f));
        g.fillRoundedRectangle (boxR, 4.0f * s);

        // Vertical 1-second grid lines (7 lines)
        g.setColour (fineCol);
        for (int j = 0; j < 7; ++j)
        {
            const float lx = x0 + static_cast<float> (j) * (x1 - x0) / 6.0f;
            g.drawLine (geom.px (lx), geom.py (303.0f), geom.px (lx), geom.py (375.0f), std::max (0.7f, 1.0f * s));
        }

        // Horizontal cent grid lines (-50, -25, 0, +25, +50)
        const int hTicks[5] { -50, -25, 0, 25, 50 };
        const float dash[2] { std::max (1.5f, 2.0f * s), std::max (3.0f, 5.0f * s) };
        for (const int ct : hTicks)
        {
            const float ly = ym - static_cast<float> (ct) * 0.68f;
            const float py = geom.py (ly);
            if (ct == 0)
            {
                g.setColour (axisCol);
                g.drawLine (geom.px (x0), py, geom.px (x1), py, std::max (0.8f, 1.0f * s));
            }
            else
            {
                juce::Path lineP, dashedP;
                lineP.startNewSubPath (geom.px (x0), py);
                lineP.lineTo (geom.px (x1), py);
                juce::PathStrokeType (std::max (0.7f, 1.0f * s)).createDashedStroke (dashedP, lineP, dash, 2);
                g.setColour (fineCol);
                g.fillPath (dashedP);
            }

            if (ct % 50 == 0)
            {
                const juce::String lbl = ct == 0 ? "0" : (ct > 0 ? ("+" + juce::String (ct)) : (utf8Minus() + juce::String (-ct)));
                g.setColour (colour::textDim);
                g.setFont (monoFont (std::clamp (11.0f * s, 7.0f, 21.0f)));
                g.drawFittedText (lbl, geom.rect (146.0f, ly - 7.0f, 36.0f, 14.0f), juce::Justification::centredRight, 1, 0.72f);
            }
        }

        // Center +/-2 cent band (2.72 logical px tall around y=339)
        g.setColour (plotCol.interpolatedWith (sigCol, 0.27f));
        g.fillRect (geom.rectF (x0, ym - 1.36f, x1 - x0, 2.72f));

        // Dynamic projected trace over current refHz and current target
        if (! bypassed)
        {
            const auto& trail = currentTrailFrequencies();
            if (! trail.empty())
            {
                float dotX = 0.0f;
                float dotY = 0.0f;
                bool drawDot = false;
                {
                    juce::Graphics::ScopedSaveState clip (g);
                    g.reduceClipRegion (boxR.toNearestInt());

                    juce::ColourGradient fillGrad (coolCol.withAlpha (0.22f), geom.px (x0), geom.py (302.0f),
                                                   coolCol.withAlpha (0.015f), geom.px (x0), geom.py (376.0f), false);

                    juce::Path segLine;
                    bool hasSeg = false;
                    float segStartX = 0.0f;
                    float lastX = 0.0f;
                    float lastY = 0.0f;
                    int lastMidi = -1;
                    bool hadValidEnd = false;

                    auto flushSeg = [&]
                    {
                        if (! hasSeg)
                            return;
                        juce::Path fillP (segLine);
                        fillP.lineTo (lastX, geom.py (375.0f));
                        fillP.lineTo (segStartX, geom.py (375.0f));
                        fillP.closeSubPath();
                        g.setGradientFill (fillGrad);
                        g.fillPath (fillP);

                        g.setColour (coolCol);
                        g.strokePath (segLine, juce::PathStrokeType (std::max (1.2f, 1.9f * s),
                                                                     juce::PathStrokeType::curved,
                                                                     juce::PathStrokeType::rounded));
                        segLine.clear();
                        hasSeg = false;
                    };

                    const size_t n = trail.size();
                    for (size_t j = 0; j < n; ++j)
                    {
                        const double f = trail[j];
                        const float lx = x1 - static_cast<float> ((n - 1) - j) * (x1 - x0) / 120.0f;
                        if (f <= 0.0 || ! std::isfinite (f))
                        {
                            flushSeg();
                            lastMidi = -1;
                            hadValidEnd = false;
                            continue;
                        }
                        const auto d = evaluatePitch (f, static_cast<double> (refHz), pinnedTargetMidi, 1.0f);
                        if (! d.valid)
                        {
                            flushSeg();
                            lastMidi = -1;
                            hadValidEnd = false;
                            continue;
                        }
                        // Break trace cleanly across note changes in Auto mode
                        if (hasSeg && ! pinnedTargetMidi.has_value() && lastMidi >= 0 && lastMidi != d.targetMidi)
                            flushSeg();

                        const float px = geom.px (lx);
                        const float py = geom.py (ym - static_cast<float> (d.clampedCents) * 0.68f);
                        if (! hasSeg)
                        {
                            segLine.startNewSubPath (px, py);
                            segStartX = px;
                            hasSeg = true;
                        }
                        else
                        {
                            segLine.lineTo (px, py);
                        }
                        lastX = px;
                        lastY = py;
                        lastMidi = d.targetMidi;
                        hadValidEnd = (j + 1 == n);
                    }
                    flushSeg();
                    if (hadValidEnd && ev.valid)
                    {
                        dotX = lastX;
                        dotY = lastY;
                        drawDot = true;
                    }
                }

                // Right-edge active dot drawn outside narrow plot clip so full circle renders cleanly
                if (drawDot)
                {
                    const float rOuter = 9.0f * s;
                    const float rInner = 4.0f * s;
                    g.setColour (plotCol.interpolatedWith (hi, 0.25f));
                    g.fillEllipse (dotX - rOuter, dotY - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                    g.setColour (hi);
                    g.fillEllipse (dotX - rInner, dotY - rInner, rInner * 2.0f, rInner * 2.0f);
                    g.setColour (plotCol);
                    g.drawEllipse (dotX - rInner, dotY - rInner, rInner * 2.0f, rInner * 2.0f, std::max (0.8f, 1.3f * s));
                }
            }
        }
    }

    void MrTunerView::paintControlsCard (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const auto coolCol = cCool();
        const auto warmCol = cWarm();

        const auto cardR = geom.rectF (12.0f, 414.0f, 936.0f, 94.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (cardR, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (cardR, 10.0f * s, std::max (0.8f, 1.0f * s));

        // Vertical section dividers at x=268 and x=763
        g.setColour (cHair());
        g.drawLine (geom.px (268.0f), geom.py (429.0f), geom.px (268.0f), geom.py (493.0f), std::max (0.8f, 1.0f * s));
        g.drawLine (geom.px (763.0f), geom.py (429.0f), geom.px (763.0f), geom.py (493.0f), std::max (0.8f, 1.0f * s));

        // Section 1: A4 REFERENCE
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 20.0f), Weight::semibold));
        g.drawFittedText ("A4 REFERENCE", geom.rect (30.0f, 428.0f, 114.0f, 16.0f), juce::Justification::centredLeft, 1, 0.72f);
        g.setFont (font (std::clamp (11.7f * s, 7.5f, 21.0f), Weight::medium));
        g.drawFittedText ("Local", geom.rect (148.0f, 428.0f, 60.0f, 16.0f), juce::Justification::centredLeft, 1, 0.72f);

        auto drawBtnBox = [&] (float x, float y, float w, float h, const juce::String& label,
                               bool active, juce::Colour activeFill, float fontSize)
        {
            const auto r = geom.rectF (x, y, w, h);
            g.setColour (active ? activeFill : cControl());
            g.fillRoundedRectangle (r, 6.0f * s);
            g.setColour (active ? activeFill : cHair());
            g.drawRoundedRectangle (r, 6.0f * s, std::max (0.8f, 1.0f * s));
            if (label.isNotEmpty())
            {
                g.setColour (active ? bestInkOn (activeFill) : colour::text);
                g.setFont (font (std::clamp (fontSize * s, 8.0f, 34.0f), Weight::semibold));
                g.drawFittedText (label, r.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
        };

        drawBtnBox (30.0f, 454.0f, 38.0f, 37.0f, utf8Minus(), false, colour::accent, 19.0f);
        drawBtnBox (211.0f, 454.0f, 38.0f, 37.0f, "+", false, colour::accent, 18.0f);

        // Recessed A4 readout pill (74, 454, 131, 37)
        const auto refBox = geom.rectF (74.0f, 454.0f, 131.0f, 37.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (refBox, 6.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (refBox, 6.0f * s, std::max (0.8f, 1.0f * s));
        if (refReadout == nullptr || ! refReadout->isEditing())
        {
            g.setColour (colour::accent);
            g.setFont (monoFont (std::clamp (16.5f * s, 9.5f, 32.0f)));
            g.drawFittedText (juce::String (refHz, 1) + " Hz", refBox.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        // Section 2: TARGET NOTE
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 20.0f), Weight::semibold));
        g.drawFittedText ("TARGET NOTE", geom.rect (288.0f, 428.0f, 140.0f, 16.0f), juce::Justification::centredLeft, 1, 0.72f);

        // Instrument dropdown button (288, 454, 143, 37)
        const auto instR = geom.rectF (288.0f, 454.0f, 143.0f, 37.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (instR, 6.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (instR, 6.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.0f * s, 8.0f, 25.0f), Weight::semibold));
        g.drawFittedText (instrumentName (instMode), geom.rect (302.0f, 454.0f, 100.0f, 37.0f), juce::Justification::centredLeft, 1, 0.72f);
        drawChevronDown (g, geom.rectF (405.0f, 465.0f, 16.0f, 16.0f), colour::textDim, std::max (1.2f, 1.8f * s));

        // Auto button (443, 454, 60, 37)
        drawBtnBox (443.0f, 454.0f, 60.0f, 37.0f, "Auto", ! pinnedTargetMidi.has_value(), colour::accent, 12.0f);

        // String buttons or Chromatic "Nearest semitone" + sine glyph
        const auto strings = stringsForInstrument (instMode);
        if (! strings.empty())
        {
            const float w = 240.0f / static_cast<float> (strings.size());
            for (size_t i = 0; i < strings.size(); ++i)
            {
                const bool isPinned = pinnedTargetMidi.has_value() && *pinnedTargetMidi == strings[i].midi;
                drawBtnBox (510.0f + static_cast<float> (i) * w, 454.0f, w - 5.0f, 37.0f,
                            strings[i].label, isPinned, coolCol, 13.0f);
            }
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (13.0f * s, 8.0f, 25.0f), Weight::medium));
            g.drawFittedText ("Nearest semitone", geom.rect (521.0f, 454.0f, 175.0f, 37.0f), juce::Justification::centredLeft, 1, 0.72f);
            drawSineGlyph (g, geom.rectF (708.5f, 461.5f, 23.0f, 23.0f), colour::textDim, 1.8f);
        }

        // Section 3: OUTPUT (Mute)
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 20.0f), Weight::semibold));
        g.drawFittedText ("OUTPUT", geom.rect (783.0f, 428.0f, 120.0f, 16.0f), juce::Justification::centredLeft, 1, 0.72f);

        const auto muteR = geom.rectF (783.0f, 454.0f, 145.0f, 37.0f);
        const juce::Colour muteFill = muted ? warmCol : cControl();
        const juce::Colour muteInk  = muted ? bestInkOn (warmCol) : colour::text;
        g.setColour (muteFill);
        g.fillRoundedRectangle (muteR, 6.0f * s);
        g.setColour (muted ? warmCol : cStroke());
        g.drawRoundedRectangle (muteR, 6.0f * s, std::max (0.8f, 1.0f * s));
        drawSpeakerIcon (g, geom.rectF (808.5f, 462.5f, 19.0f, 19.0f), muteInk, muted, 1.85f);
        g.setColour (muteInk);
        g.setFont (font (std::clamp (14.0f * s, 8.5f, 27.0f), Weight::semibold));
        g.drawFittedText (muted ? "Muted" : "Mute", geom.rect (832.0f, 454.0f, 82.0f, 37.0f), juce::Justification::centred, 1, 0.72f);
    }

    void MrTunerView::paintFooter (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const auto warmCol = cWarm();

        // Top separator at y=519
        g.setColour (cHair());
        g.drawLine (geom.px (12.0f), geom.py (519.0f), geom.px (948.0f), geom.py (519.0f), std::max (0.8f, 1.0f * s));

        // 1. Controls - 2 pill (12, 528, 118, 25)
        const auto ctrlR = geom.rectF (12.0f, 528.0f, 118.0f, 25.0f);
        const bool drawerOpen = isControlsDrawerOpen();
        g.setColour (drawerOpen ? colour::accent : cControl());
        g.fillRoundedRectangle (ctrlR, 6.0f * s);
        g.setColour (drawerOpen ? colour::accent : cStroke());
        g.drawRoundedRectangle (ctrlR, 6.0f * s, std::max (0.8f, 1.0f * s));

        const juce::Colour ctrlInk = drawerOpen ? colour::onAccent : colour::text;
        drawListDetailsIcon (g, geom.rectF (20.0f, 533.5f, 14.0f, 14.0f), drawerOpen ? colour::onAccent : colour::textDim, 1.8f);
        g.setColour (ctrlInk);
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 23.0f), Weight::semibold));
        g.drawFittedText ("Controls " + utf8Middot() + " 2", geom.rect (39.0f, 528.0f, 86.0f, 25.0f), juce::Justification::centredLeft, 1, 0.72f);

        // 2. Init, Save, Delete
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 23.0f), Weight::semibold));
        g.setColour (colour::text);
        g.drawFittedText ("Init", geom.rect (138.0f, 528.0f, 38.0f, 25.0f), juce::Justification::centred, 1, 0.72f);

        drawSaveIcon (g, geom.rectF (188.0f, 533.5f, 14.0f, 14.0f), colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.drawFittedText ("Save", geom.rect (206.0f, 528.0f, 38.0f, 25.0f), juce::Justification::centredLeft, 1, 0.72f);

        const bool canDel = canDeleteCurrentPreset();
        g.setColour (canDel ? colour::text : cCard().interpolatedWith (colour::text, 0.54f));
        g.drawFittedText ("Delete", geom.rect (250.0f, 528.0f, 52.0f, 25.0f), juce::Justification::centredLeft, 1, 0.72f);

        // Divider at x=309
        g.setColour (cHair());
        g.drawLine (geom.px (309.0f), geom.py (531.0f), geom.px (309.0f), geom.py (551.0f), std::max (0.8f, 1.0f * s));

        // 3. Help
        drawInfoIcon (g, geom.rectF (318.5f, 533.0f, 15.0f, 15.0f), isHelpOpen() ? colour::accent : colour::textDim, 1.8f);
        g.setColour (isHelpOpen() ? colour::accent : colour::textDim);
        g.drawFittedText ("Help", geom.rect (338.0f, 528.0f, 42.0f, 25.0f), juce::Justification::centredLeft, 1, 0.72f);

        // 4. Look palette + current Look name
        tabler::draw (g, tabler::Icon::palette, geom.rectF (397.5f, 532.0f, 17.0f, 17.0f),
                      isLookPickerOpen() ? colour::accent : colour::textDim, 1.8f);
        g.setColour (isLookPickerOpen() ? colour::accent : colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 23.0f), Weight::medium));
        g.drawFittedText (currentLook().name, geom.rect (420.0f, 528.0f, 140.0f, 25.0f), juce::Justification::centredLeft, 1, 0.72f);

        // 5. Undo / Redo icons
        tabler::draw (g, tabler::Icon::undo, geom.rectF (581.0f, 532.0f, 17.0f, 17.0f),
                      studio.canUndo() ? colour::text : colour::textDim.withAlpha (0.55f), 1.8f);
        tabler::draw (g, tabler::Icon::redo, geom.rectF (620.0f, 532.0f, 17.0f, 17.0f),
                      studio.canRedo() ? colour::text : colour::textDim.withAlpha (0.55f), 1.8f);

        // 6. Latency & effective output status pill (656, 527, 144, 28)
        const auto statR = geom.rectF (656.0f, 527.0f, 144.0f, 28.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (statR, 5.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (statR, 5.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour ((! bypassed && muted) ? warmCol : colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 23.0f), Weight::semibold));
        g.drawFittedText (effectiveStatusText(), statR.toNearestInt(), juce::Justification::centred, 1, 0.72f);

        // 7. Zoom (zoom-in icon + percentage + chevron-down)
        tabler::draw (g, tabler::Icon::zoomIn, geom.rectF (815.5f, 532.0f, 17.0f, 17.0f), colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.5f * s, 8.0f, 24.0f), Weight::semibold));
        g.drawFittedText (juce::String (juce::roundToInt (currentScale() * 100.0f)) + "%",
                          geom.rect (838.0f, 528.0f, 48.0f, 25.0f), juce::Justification::centredLeft, 1, 0.72f);
        drawChevronDown (g, geom.rectF (887.0f, 534.0f, 14.0f, 14.0f), colour::textDim, std::max (1.2f, 1.7f * s));

        // 8. Resize diagonal handle icon
        tabler::draw (g, tabler::Icon::resizeCorner, geom.rectF (922.0f, 532.0f, 18.0f, 18.0f), colour::textDim, 1.8f);
    }
}
