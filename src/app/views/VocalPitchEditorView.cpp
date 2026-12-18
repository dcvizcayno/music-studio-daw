#include "VocalPitchEditorView.h"

#include "EffectEditor.h"
#include "../AudioEdit.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/MrAutoPitch.h>
#include <ms/model/Scales.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        struct KnobSpec
        {
            const char* label;
            const char* scope;
            const char* unit;
            double lo;
            double hi;
            double step;
            double def;
            int decimals;
            bool bipolar;
            bool trimRole;
        };

        constexpr std::array<KnobSpec, 8> kKnobSpecs {{
            { "Pitch Center", "Note", "ct", -1200.0, 1200.0, 1.0,   0.0, 0, true,  false },
            { "Drift",        "Note", "%",      0.0,  100.0, 1.0,   0.0, 0, false, false },
            { "Vibrato",      "Note", "%",      0.0,  200.0, 1.0, 100.0, 0, false, false },
            { "Note Gain",    "Note", "dB",   -24.0,   12.0, 0.5,   0.0, 1, true,  false },
            { "Formant",      "Note", "st",    -6.0,    6.0, 0.1,   0.0, 1, true,  false },
            { "Add Vibrato",  "Note", "ct",     0.0,   60.0, 1.0,   0.0, 0, false, false },
            { "Sibilance",    "Clip", "dB",   -24.0,    6.0, 0.5,   0.0, 1, true,  true  },
            { "Breath",       "Clip", "dB",   -24.0,    6.0, 0.5,   0.0, 1, true,  true  }
        }};

        constexpr std::array<const char*, 6> kToolLabels { "Select", "Pitch", "Time", "Curve", "Split", "Hand" };
        constexpr std::array<float, 6> kToolWidths { 64.0f, 55.0f, 53.0f, 61.0f, 50.0f, 59.0f };
        constexpr std::array<const char*, 3> kAuditionLabels { "Original", "Edited", "Edited + Live" };
        constexpr std::array<float, 3> kAuditionWidths { 78.0f, 69.0f, 112.0f };

        [[nodiscard]] juce::String utf8Middot()  { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8EnDash()  { return juce::String::fromUTF8 ("\xE2\x80\x93"); }
        [[nodiscard]] juce::String utf8Minus()   { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Sharp()   { return juce::String::fromUTF8 ("\xE2\x99\xAF"); }
        [[nodiscard]] juce::String utf8LeftAng() { return juce::String::fromUTF8 ("\xE2\x80\xB9"); }
        [[nodiscard]] juce::String utf8PlayTri() { return juce::String::fromUTF8 ("\xE2\x96\xB6"); }
        [[nodiscard]] juce::String utf8Ellip()   { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        // Token-derived surface & pitch-sheet palette (zero hardcoded hex or colour constants)
        [[nodiscard]] juce::Colour cChassis() noexcept { return colour::panel; }
        [[nodiscard]] juce::Colour cCard() noexcept    { return colour::raised; }
        [[nodiscard]] juce::Colour cPlot() noexcept    { return colour::canvas; }
        [[nodiscard]] juce::Colour cControl() noexcept { return colour::control; }
        [[nodiscard]] juce::Colour cHair() noexcept    { return colour::raised.interpolatedWith (colour::text, 0.19f); }
        [[nodiscard]] juce::Colour cStroke() noexcept  { return colour::raised.interpolatedWith (colour::text, 0.27f); }

        [[nodiscard]] juce::Colour cAqua() noexcept
        {
            const auto& lk = currentLook();
            return lk.dark ? colour::success.interpolatedWith (colour::band4, 0.25f)
                           : colour::success.darker (0.25f);
        }

        [[nodiscard]] juce::Colour cGold() noexcept
        {
            const auto& lk = currentLook();
            return lk.dark ? colour::warning.interpolatedWith (colour::text, 0.18f)
                           : colour::warning.darker (0.20f);
        }

        [[nodiscard]] juce::Colour bestInkOn (juce::Colour bg) noexcept
        {
            const auto& lk = currentLook();
            const bool lightBg = bg.getPerceivedBrightness() > 0.52f;
            if (lightBg)
                return lk.dark ? colour::canvas : colour::text;
            return lk.dark ? colour::text : colour::onAccent;
        }

        // Light neutral pitch-sheet colours derived purely from invariant pianoWhite/pianoBlack + semantic tokens
        [[nodiscard]] juce::Colour sheetWhiteLane() noexcept { return colour::pianoWhite.brighter (0.42f); }
        [[nodiscard]] juce::Colour sheetBlackLane() noexcept { return colour::pianoWhite.brighter (0.18f); }
        [[nodiscard]] juce::Colour sheetRulerWhite() noexcept { return colour::pianoWhite.brighter (0.28f); }
        [[nodiscard]] juce::Colour sheetRulerBlack() noexcept { return colour::pianoWhite.darker (0.04f); }
        [[nodiscard]] juce::Colour sheetInk() noexcept       { return colour::pianoBlack.withAlpha (0.76f); }
        [[nodiscard]] juce::Colour sheetGridLine() noexcept  { return colour::pianoBlack.withAlpha (0.14f); }
        [[nodiscard]] juce::Colour sheetOctaveLine() noexcept{ return colour::pianoBlack.withAlpha (0.26f); }
        [[nodiscard]] juce::Colour sheetRedTrace() noexcept  { return colour::danger.interpolatedWith (colour::pianoBlack, 0.44f); }
        [[nodiscard]] juce::Colour sheetGhostTrace() noexcept{ return colour::pianoBlack.withAlpha (0.48f); }
        [[nodiscard]] juce::Colour sheetBlobEdge() noexcept  { return colour::danger.interpolatedWith (colour::warning, 0.25f).darker (0.25f); }
        [[nodiscard]] juce::Colour sheetBlobMid() noexcept   { return colour::warning.interpolatedWith (colour::danger, 0.30f); }
        [[nodiscard]] juce::Colour sheetBlobCore() noexcept  { return colour::meterMid.interpolatedWith (colour::pianoWhite.brighter (0.5f), 0.62f); }
        [[nodiscard]] juce::Colour sheetSelEdge() noexcept   { return colour::record.interpolatedWith (colour::band1, 0.28f).darker (0.46f); }
        [[nodiscard]] juce::Colour sheetSelMid() noexcept    { return colour::record.interpolatedWith (colour::band7, 0.12f).darker (0.12f); }
        [[nodiscard]] juce::Colour sheetSelCore() noexcept   { return colour::record.interpolatedWith (colour::warning, 0.30f); }
        [[nodiscard]] juce::Colour sheetSelGold() noexcept   { return colour::meterMid.brighter (0.35f); }
        [[nodiscard]] juce::Colour sheetPlayhead() noexcept  { return colour::solo.darker (0.42f); }

        double effStartOf (const model::PitchTuneNote& n) noexcept
        {
            return n.targetStartSec >= 0.0 ? n.targetStartSec : n.startSec;
        }

        double effEndOf (const model::PitchTuneNote& n) noexcept
        {
            return n.targetEndSec >= 0.0 ? n.targetEndSec : n.endSec;
        }

        bool isBlackPitchClass (int pc) noexcept
        {
            const int m = ((pc % 12) + 12) % 12;
            return m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
        }

        std::uint64_t fnv1a64 (const std::string& s) noexcept
        {
            std::uint64_t h = 1469598103934665603ull;
            for (const unsigned char c : s)
                h = (h ^ c) * 1099511628211ull;
            return h;
        }

        juce::File cacheFileFor (const juce::File& sourceFile, int algoVersion, double refHz)
        {
            const int refKey = static_cast<int> (std::lround (refHz * 100.0));
            const auto key = sourceFile.getFullPathName().toStdString()
                             + "|" + std::to_string (sourceFile.getSize())
                             + "|" + std::to_string (sourceFile.getLastModificationTime().toMilliseconds())
                             + "|v" + std::to_string (algoVersion)
                             + "|r" + std::to_string (refKey);
            std::ostringstream hex;
            hex << std::hex << std::setw (16) << std::setfill ('0') << fnv1a64 (key);
            return Studio::pitchAnalysisCacheFolder().getChildFile (juce::String (hex.str()) + ".json");
        }

        bool saveAnalysisCache (const juce::File& file, const dsp::VocalAnalysisResult& r)
        {
            if (r.cancelled || r.frames.empty())
                return false;
            (void) file.getParentDirectory().createDirectory();
            auto root = std::make_unique<juce::DynamicObject>();
            root->setProperty ("version", 2);
            root->setProperty ("sampleRate", r.sampleRate);
            root->setProperty ("durationSec", r.durationSec);
            root->setProperty ("regionStartSec", r.regionStartSec);
            root->setProperty ("regionEndSec", r.regionEndSec);
            root->setProperty ("hopSec", r.hopSec);

            juce::Array<juce::var> frames;
            for (const auto& f : r.frames)
            {
                const int flags = (f.voiced ? 1 : 0) | (f.unvoicedConsonant ? 2 : 0)
                                  | (f.isSibilant ? 4 : 0) | (f.isBreath ? 8 : 0);
                frames.add (juce::Array<juce::var> {
                    f.timeSec, static_cast<double> (f.midi), static_cast<double> (f.confidence),
                    static_cast<double> (f.rmsDb), flags
                });
            }
            root->setProperty ("frames", frames);

            juce::Array<juce::var> notes;
            for (const auto& n : r.notes)
            {
                auto* no = new juce::DynamicObject();
                no->setProperty ("id", static_cast<juce::int64> (n.id));
                no->setProperty ("startSec", n.startSec);
                no->setProperty ("endSec", n.endSec);
                no->setProperty ("medianMidi", static_cast<double> (n.medianMidi));
                no->setProperty ("startDriftCents", static_cast<double> (n.startDriftCents));
                no->setProperty ("endDriftCents", static_cast<double> (n.endDriftCents));
                no->setProperty ("vibratoDepthCents", static_cast<double> (n.vibratoDepthCents));
                no->setProperty ("vibratoRateHz", static_cast<double> (n.vibratoRateHz));
                no->setProperty ("meanConfidence", static_cast<double> (n.meanConfidence));
                no->setProperty ("rmsDb", static_cast<double> (n.rmsDb));
                notes.add (juce::var (no));
            }
            root->setProperty ("notes", notes);

            juce::Array<juce::var> spans;
            for (const auto& sp : r.protectedSpans)
                spans.add (juce::Array<juce::var> { sp.first, sp.second });
            root->setProperty ("protectedSpans", spans);

            const auto json = juce::JSON::toString (juce::var (root.release()), true);
            const auto tmp = file.getSiblingFile (file.getFileName() + ".tmp");
            if (! tmp.replaceWithText (json))
                return false;
            return tmp.moveFileTo (file);
        }

        bool loadAnalysisCache (const juce::File& file, dsp::VocalAnalysisResult& out)
        {
            if (! file.existsAsFile())
                return false;
            const auto parsed = juce::JSON::parse (file);
            if (! parsed.isObject() || static_cast<int> (parsed["version"]) != 2)
                return false;

            dsp::VocalAnalysisResult r;
            r.sampleRate = static_cast<double> (parsed["sampleRate"]);
            r.durationSec = static_cast<double> (parsed["durationSec"]);
            r.regionStartSec = static_cast<double> (parsed["regionStartSec"]);
            r.regionEndSec = static_cast<double> (parsed["regionEndSec"]);
            r.hopSec = static_cast<double> (parsed["hopSec"]);
            if (r.sampleRate < 8000.0 || r.hopSec <= 0.0)
                return false;

            if (const auto* farr = parsed["frames"].getArray())
            {
                r.frames.reserve (static_cast<size_t> (farr->size()));
                for (const auto& fv : *farr)
                {
                    if (const auto* row = fv.getArray(); row != nullptr && row->size() == 5)
                    {
                        dsp::VocalPitchFrame f;
                        f.timeSec = static_cast<double> ((*row)[0]);
                        f.midi = static_cast<float> (static_cast<double> ((*row)[1]));
                        f.confidence = static_cast<float> (static_cast<double> ((*row)[2]));
                        f.rmsDb = static_cast<float> (static_cast<double> ((*row)[3]));
                        const int flags = static_cast<int> ((*row)[4]);
                        f.voiced = (flags & 1) != 0;
                        f.unvoicedConsonant = (flags & 2) != 0;
                        f.isSibilant = (flags & 4) != 0;
                        f.isBreath = (flags & 8) != 0;
                        r.frames.push_back (f);
                    }
                }
            }
            if (const auto* narr = parsed["notes"].getArray())
            {
                for (const auto& nv : *narr)
                {
                    if (! nv.isObject())
                        continue;
                    dsp::VocalAnalyzedNote n;
                    n.id = static_cast<std::uint64_t> (static_cast<juce::int64> (nv["id"]));
                    n.startSec = static_cast<double> (nv["startSec"]);
                    n.endSec = static_cast<double> (nv["endSec"]);
                    n.medianMidi = static_cast<float> (static_cast<double> (nv["medianMidi"]));
                    n.startDriftCents = static_cast<float> (static_cast<double> (nv["startDriftCents"]));
                    n.endDriftCents = static_cast<float> (static_cast<double> (nv["endDriftCents"]));
                    n.vibratoDepthCents = static_cast<float> (static_cast<double> (nv["vibratoDepthCents"]));
                    n.vibratoRateHz = static_cast<float> (static_cast<double> (nv["vibratoRateHz"]));
                    n.meanConfidence = static_cast<float> (static_cast<double> (nv["meanConfidence"]));
                    n.rmsDb = nv.hasProperty ("rmsDb") ? static_cast<float> (static_cast<double> (nv["rmsDb"])) : -18.0f;
                    if (n.endSec > n.startSec)
                        r.notes.push_back (n);
                }
            }
            if (const auto* sarr = parsed["protectedSpans"].getArray())
            {
                for (const auto& sv : *sarr)
                    if (const auto* pair = sv.getArray(); pair != nullptr && pair->size() == 2)
                        r.protectedSpans.emplace_back (static_cast<double> ((*pair)[0]), static_cast<double> ((*pair)[1]));
            }
            if (r.frames.empty())
                return false;
            out = std::move (r);
            return true;
        }

        std::vector<float> mixBufferToMono (const juce::AudioBuffer<float>& buf)
        {
            const int n = buf.getNumSamples();
            std::vector<float> mono (static_cast<size_t> (std::max (0, n)), 0.0f);
            if (n <= 0 || buf.getNumChannels() <= 0)
                return mono;
            const float* ch0 = buf.getReadPointer (0);
            const float* ch1 = buf.getNumChannels() > 1 ? buf.getReadPointer (1) : nullptr;
            if (ch1 != nullptr)
                for (int i = 0; i < n; ++i)
                    mono[static_cast<size_t> (i)] = 0.5f * (ch0[i] + ch1[i]);
            else
                std::copy (ch0, ch0 + n, mono.begin());
            return mono;
        }

        juce::Point<float> polarPoint (float cx, float cy, float radius, double angleDeg) noexcept
        {
            const double rad = angleDeg * (std::numbers::pi / 180.0);
            return { cx + radius * static_cast<float> (std::sin (rad)),
                     cy - radius * static_cast<float> (std::cos (rad)) };
        }

        juce::String formatTimeAxisLabel (double sec)
        {
            const double rounded = std::round (sec * 100.0) / 100.0;
            if (std::abs (rounded - std::round (rounded)) < 0.005)
                return juce::String (static_cast<int> (std::lround (rounded))) + " s";
            if (std::abs (rounded * 10.0 - std::round (rounded * 10.0)) < 0.05)
                return juce::String (rounded, 1) + " s";
            return juce::String (rounded, 2) + " s";
        }

        bool parseNumericEntry (const juce::String& raw, double lo, double hi, double step, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("ct", "").replace ("db", "").replace ("st", "").replace ("%", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            const double v = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (v))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            const double clamped = std::clamp (v, lo, hi);
            outVal = std::round (clamped / step) * step;
            return true;
        }

        class PitchTuneWindow final : public juce::DocumentWindow
        {
        public:
            PitchTuneWindow (const juce::String& title, std::unique_ptr<VocalPitchEditorView> content)
                : DocumentWindow (title, colour::panel, DocumentWindow::allButtons),
                  contentView (content.get())
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (true, true);
                setResizeLimits (VocalPitchEditorView::minWidth, VocalPitchEditorView::minHeight, 2600, 1600);
                // Demote topmost on open EffectWindows while standalone editor is active
                // (never sets global alwaysOnTop on the editor window itself).
                EffectEditor::setTopmostSuppressedForStandaloneEditor (true);
                centreWindowOnActiveMonitor (*this);
                setVisible (true);
                toFront (true);
            }

            ~PitchTuneWindow() override
            {
                EffectEditor::setTopmostSuppressedForStandaloneEditor (false);
            }

            void closeButtonPressed() override { VocalPitchEditorView::closeWindow(); }

            VocalPitchEditorView* view() const noexcept { return contentView; }

        private:
            VocalPitchEditorView* contentView = nullptr;
        };

        std::unique_ptr<PitchTuneWindow> activeWindow;
    }

    // =========================================================================
    // ActionHitButton: crisp v5.1 rounded pill button with focus & keyboard
    // =========================================================================
    struct VocalPitchEditorView::ActionHitButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ActionHitButton (const juce::String& lbl, const juce::String& tip)
            : label (lbl)
        {
            setWantsKeyboardFocus (true);
            setTitle (lbl);
            setDescription (tip);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setLabel (const juce::String& t)
        {
            if (label != t) { label = t; setTitle (t); repaint(); }
        }

        void setActiveState (bool on)
        {
            if (active != on) { active = on; repaint(); }
        }

        void setActionEnabled (bool en)
        {
            if (enabledFlag != en)
            {
                enabledFlag = en;
                setWantsKeyboardFocus (en);
                setMouseCursor (en ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void setFontScale (float s) noexcept { fontScale = s; }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * fontScale, 3.0f, 8.0f);
            const juce::Colour fill = active ? colour::accent
                                             : (hovered && enabledFlag ? cControl().brighter (0.08f) : cControl());
            const juce::Colour border = active ? colour::accent
                                               : (hovered && enabledFlag ? colour::accent.withAlpha (0.75f) : cHair());
            const float alpha = enabledFlag ? 1.0f : 0.42f;
            g.setColour (fill.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (r, rad);
            g.setColour (border.withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (r, rad, 1.0f);

            if (hasKeyboardFocus (false) && enabledFlag)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.6f);
            }

            g.setColour ((active ? bestInkOn (colour::accent) : colour::text).withMultipliedAlpha (alpha));
            g.setFont (font (std::clamp (12.0f * fontScale, 8.0f, 18.0f), Weight::semibold));
            g.drawFittedText (label, getLocalBounds().reduced (3, 0), juce::Justification::centred, 1, 0.72f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! enabledFlag || e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            if (onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! enabledFlag)
                return false;
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        juce::String label;
        std::function<void()> onClick;
        bool active = false;
        bool enabledFlag = true;
        bool hovered = false;
        float fontScale = 1.0f;
    };

    // =========================================================================
    // RotaryKnobControl: machined v5.1 rotary dial + clickable value pill
    // (replaces ALL horizontal linear sliders in VocalPitchEditorView)
    // =========================================================================
    struct VocalPitchEditorView::RotaryKnobControl final : public juce::Component, public juce::SettableTooltipClient
    {
        RotaryKnobControl (VocalPitchEditorView& o, int idx)
            : owner (o), knobIdx (idx), spec (kKnobSpecs[static_cast<size_t> (idx)])
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateAccessibility();
        }

        void setDisplayValue (double v, bool enabledState)
        {
            const bool changed = (std::abs (currentVal - v) > 1.0e-4) || (knobEnabled != enabledState);
            currentVal = std::clamp (v, spec.lo, spec.hi);
            knobEnabled = enabledState;
            setWantsKeyboardFocus (enabledState);
            setMouseCursor (enabledState ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
            if (changed)
            {
                updateAccessibility();
                repaint();
            }
        }

        void setScale (float s) noexcept { uiScale = s; }

        void updateAccessibility()
        {
            const auto valStr = owner.formatKnobValue (knobIdx, currentVal);
            setTitle (juce::String (spec.label) + " (" + spec.scope + ")");
            setDescription (juce::String (spec.label) + ": " + valStr + ", scope " + spec.scope
                            + ", range " + juce::String (spec.lo, spec.decimals) + " to " + juce::String (spec.hi, spec.decimals)
                            + " " + spec.unit + ". Drag vertically, Shift for precision, wheel/arrows to step, click readout to type, double-click to reset.");
            setTooltip (juce::String (spec.label) + " (" + spec.scope + "): " + valStr
                        + " - drag vertically, click value to type, double-click to reset");
        }

        [[nodiscard]] juce::Rectangle<float> valueBoxRect() const noexcept
        {
            const float s = uiScale;
            const float cx = getWidth() * 0.5f;
            const float bw = std::min (static_cast<float> (getWidth()) - 6.0f * s, 78.0f * s);
            const float bh = 23.0f * s;
            return { cx - bw * 0.5f, static_cast<float> (getHeight()) - bh - 4.0f * s, bw, bh };
        }

        void openInlineEditor()
        {
            if (! knobEnabled)
                return;
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this]
                {
                    const auto txt = inlineEditor->getText();
                    dismissEditor();
                    (void) owner.commitKnobText (knobIdx, txt);
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto txt = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitKnobText (knobIdx, txt);
                    }
                };
                addChildComponent (*inlineEditor);
            }
            inlineEditor->setFont (monoFont (std::clamp (12.0f * uiScale, 8.0f, 18.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, cPlot());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setBounds (valueBoxRect().toNearestInt().reduced (1));
            inlineEditor->setText (juce::String (currentVal, spec.decimals), false);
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

        [[nodiscard]] bool isEditingText() const noexcept
        {
            return inlineEditor != nullptr && inlineEditor->isVisible();
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (valueBoxRect().toNearestInt().reduced (1));
        }

        void paint (juce::Graphics& g) override
        {
            const float s = uiScale;
            const float cx = getWidth() * 0.5f;
            const float labelY = 4.0f * s;
            const float knobCy = 57.0f * s;
            const float rFace = 22.0f * s;
            const float rArc = 27.0f * s;
            const float rTickIn = 31.0f * s;
            const float rTickOut = 33.2f * s;
            const float alpha = knobEnabled ? 1.0f : 0.45f;

            const juce::Colour accentCol = ! knobEnabled ? colour::textDim
                                         : spec.trimRole ? cGold()
                                         : (knobIdx % 3 == 1 ? cAqua() : colour::accent);

            // Title label
            g.setColour (colour::text.withMultipliedAlpha (alpha));
            g.setFont (font (std::clamp (12.2f * s, 8.0f, 18.0f), Weight::semibold));
            g.drawFittedText (spec.label,
                              juce::Rectangle<int> (0, juce::roundToInt (labelY), getWidth(), juce::roundToInt (18.0f * s)),
                              juce::Justification::centred, 1, 0.72f);

            // 13 radial scale ticks (-135..+135 deg)
            g.setColour (cStroke().withMultipliedAlpha (alpha));
            for (int t = 0; t <= 12; ++t)
            {
                const double ang = -135.0 + 22.5 * static_cast<double> (t);
                const auto p0 = polarPoint (cx, knobCy, rTickIn, ang);
                const auto p1 = polarPoint (cx, knobCy, rTickOut, ang);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.9f, 1.25f * s));
            }

            // Drop shadow
            g.setColour (colour::canvas.withAlpha (0.55f * alpha));
            g.fillEllipse (cx - rFace * 1.08f, knobCy - rFace * 0.90f, rFace * 2.16f, rFace * 2.16f);

            // Track arc (-135..+135 deg)
            constexpr float degToRad = static_cast<float> (std::numbers::pi / 180.0);
            juce::Path track;
            track.addCentredArc (cx, knobCy, rArc, rArc, 0.0f, -135.0f * degToRad, 135.0f * degToRad, true);
            g.setColour (cPlot().withMultipliedAlpha (alpha));
            g.strokePath (track, juce::PathStrokeType (std::max (2.0f, 5.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (colour::lineStrong.withMultipliedAlpha (alpha));
            g.strokePath (track, juce::PathStrokeType (std::max (1.5f, 3.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Active value arc
            const double valAngleDeg = spec.bipolar
                                           ? (currentVal < 0.0 ? 135.0 * (currentVal / std::max (1.0e-6, -spec.lo))
                                                               : 135.0 * (currentVal / std::max (1.0e-6, spec.hi)))
                                           : (-135.0 + 270.0 * (currentVal - spec.lo) / std::max (1.0e-6, spec.hi - spec.lo));
            const double startDeg = spec.bipolar ? 0.0 : -135.0;
            if (std::abs (valAngleDeg - startDeg) > 0.5)
            {
                juce::Path activeArc;
                activeArc.addCentredArc (cx, knobCy, rArc, rArc, 0.0f,
                                         static_cast<float> (std::min (startDeg, valAngleDeg)) * degToRad,
                                         static_cast<float> (std::max (startDeg, valAngleDeg)) * degToRad, true);
                g.setColour (accentCol.withMultipliedAlpha (alpha));
                g.strokePath (activeArc, juce::PathStrokeType (std::max (1.6f, 3.4f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Machined bevel & face
            {
                juce::ColourGradient bevel (colour::controlHover.brighter (0.28f), cx, knobCy - rFace,
                                            colour::canvas.darker (0.25f), cx, knobCy + rFace, false);
                g.setGradientFill (bevel);
                g.fillEllipse (cx - rFace, knobCy - rFace, rFace * 2.0f, rFace * 2.0f);
                g.setColour (colour::canvas.withAlpha (0.85f));
                g.drawEllipse (cx - rFace, knobCy - rFace, rFace * 2.0f, rFace * 2.0f, 1.0f);

                const float rInner = rFace - std::max (1.5f, 2.0f * s);
                juce::ColourGradient face (colour::controlHover.brighter (0.14f), cx - rInner * 0.2f, knobCy - rInner * 0.4f,
                                           colour::control.darker (0.25f), cx, knobCy + rInner, true);
                g.setGradientFill (face);
                g.fillEllipse (cx - rInner, knobCy - rInner, rInner * 2.0f, rInner * 2.0f);
            }

            // Pointer line + glowing arc bead
            const auto pIn = polarPoint (cx, knobCy, 10.5f * s, valAngleDeg);
            const auto pOut = polarPoint (cx, knobCy, 18.0f * s, valAngleDeg);
            g.setColour (colour::text.withMultipliedAlpha (alpha));
            g.drawLine (pIn.x, pIn.y, pOut.x, pOut.y, std::max (1.5f, 2.4f * s));

            const auto bead = polarPoint (cx, knobCy, rArc, valAngleDeg);
            const float beadR = std::max (2.0f, 3.0f * s);
            g.setColour (accentCol.withMultipliedAlpha (alpha));
            g.fillEllipse (bead.x - beadR, bead.y - beadR, beadR * 2.0f, beadR * 2.0f);
            g.setColour (cPlot());
            g.drawEllipse (bead.x - beadR, bead.y - beadR, beadR * 2.0f, beadR * 2.0f, 0.9f);

            // Monospace value pill
            const auto vb = valueBoxRect();
            g.setColour (cPlot().withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (vb, std::clamp (5.0f * s, 3.0f, 7.0f));
            g.setColour ((hovered && knobEnabled ? colour::accent : cHair()).withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (vb, std::clamp (5.0f * s, 3.0f, 7.0f), 1.0f);

            if (! isEditingText())
            {
                g.setColour (accentCol.withMultipliedAlpha (alpha));
                g.setFont (monoFont (std::clamp (12.0f * s, 8.0f, 17.0f)));
                const auto txt = knobEnabled ? owner.formatKnobValue (knobIdx, currentVal) : juce::String ("--");
                g.drawFittedText (txt, vb.toNearestInt().reduced (3, 0), juce::Justification::centred, 1, 0.72f);
            }

            if (hasKeyboardFocus (true) && knobEnabled)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 6.0f, 1.5f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! knobEnabled || e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            if (valueBoxRect().contains (e.position))
            {
                openInlineEditor();
                return;
            }
            dragging = true;
            dragRecorded = false;
            dragStartY = e.position.y;
            dragStartVal = currentVal;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || ! knobEnabled)
                return;
            const float dy = (dragStartY - e.position.y) / std::max (0.35f, uiScale);
            if (! dragRecorded && std::abs (dy) < 2.0f)
                return;
            if (! dragRecorded)
            {
                owner.pushUndoSnapshot();
                dragRecorded = true;
            }
            const double span = spec.hi - spec.lo;
            const double rate = e.mods.isShiftDown() ? (spec.step * 0.25) : (span / 165.0);
            const double next = std::clamp (std::round ((dragStartVal + static_cast<double> (dy) * rate) / spec.step) * spec.step,
                                            spec.lo, spec.hi);
            owner.setKnobValueByIndex (knobIdx, next, false, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                if (dragRecorded)
                {
                    dragRecorded = false;
                    owner.scheduleRenderFromDraft();
                }
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! knobEnabled || valueBoxRect().contains (e.position))
                return;
            owner.setKnobValueByIndex (knobIdx, spec.def, true, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (! knobEnabled || std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
            const double mult = e.mods.isShiftDown() ? 1.0 : (spec.hi - spec.lo > 200.0 ? 10.0 : 1.0);
            owner.setKnobValueByIndex (knobIdx, currentVal + dir * spec.step * mult, true, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! knobEnabled)
                return false;
            if (k == juce::KeyPress::returnKey)
            {
                openInlineEditor();
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey
                || k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                const double dir = (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey) ? 1.0 : -1.0;
                const double mult = k.getModifiers().isShiftDown() ? 1.0 : (spec.hi - spec.lo > 200.0 ? 10.0 : 1.0);
                owner.setKnobValueByIndex (knobIdx, currentVal + dir * spec.step * mult, true, true);
                return true;
            }
            return false;
        }

        VocalPitchEditorView& owner;
        int knobIdx = 0;
        KnobSpec spec;
        double currentVal = 0.0;
        bool knobEnabled = true;
        bool hovered = false;
        bool dragging = false;
        bool dragRecorded = false;
        float dragStartY = 0.0f;
        double dragStartVal = 0.0;
        float uiScale = 1.0f;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // MoreOverlay: owner-contained non-modal menu (zero native DialogWindow)
    // =========================================================================
    struct VocalPitchEditorView::MoreOverlay final : public juce::Component
    {
        explicit MoreOverlay (VocalPitchEditorView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
        }

        struct Row { juce::String label; bool enabled; std::function<void()> action; };

        void rebuildRows()
        {
            rows.clear();
            const auto* sel = owner.selectedNote();
            const bool unlocked = sel != nullptr && ! sel->locked;
            const bool hasNotes = owner.noteCount() > 0;
            int ch = -1;
            const auto liveId = owner.resolveLinkedLiveEffect (&ch);

            rows.push_back ({ "Clear Pitch Curve", unlocked && ! sel->curveAnchors.empty(),
                              [this] { owner.clearSelectedCurve(); } });
            rows.push_back ({ juce::String ("Formant Preservation: ") + (sel != nullptr && ! sel->formantPreserve ? "Off" : "On"),
                              unlocked,
                              [this] { owner.toggleSelectedFormantPreserve(); } });
            rows.push_back ({ "Audio to MIDI: Create MIDI Track", hasNotes,
                              [this] { owner.exportAudioToMidi (false, false); } });
            rows.push_back ({ "Audio to MIDI: Create MIDI Track (+/-2 st Bend)", hasNotes,
                              [this] { owner.exportAudioToMidi (false, true); } });
            rows.push_back ({ "Audio to MIDI: Export .mid File...", hasNotes,
                              [this] { owner.exportAudioToMidi (true, true); } });
            rows.push_back ({ "Harmony Builder...", hasNotes && owner.studio.onOpenVocalHarmonyBuilder != nullptr,
                              [this]
                              {
                                  if (owner.studio.onOpenVocalHarmonyBuilder)
                                      owner.studio.onOpenVocalHarmonyBuilder (owner.clipId);
                              } });
            rows.push_back ({ "Revert Clip to Original Take", true,
                              [this] { owner.revertToOriginal(); } });
            if (liveId == model::invalidId && ch >= 0)
            {
                rows.push_back ({ "+ Add Live PitchTune Insert on Track", true,
                                  [this] { owner.addLiveInsertToTrackChannel(); } });
            }
            if (owner.suggestedKey.valid)
            {
                const model::scale::SongKey sk {
                    owner.suggestedKey.tonic,
                    owner.suggestedKey.modeIndex == 1 ? model::scale::Mode::minor : model::scale::Mode::major
                };
                const auto cur = owner.studio.songKey();
                const bool matches = cur.has_value() && *cur == sk;
                rows.push_back ({ (matches ? juce::String ("Detected Key Matches: ") : juce::String ("Apply Detected Key to Song Info: "))
                                  + juce::String::fromUTF8 (model::scale::songKeyName (sk).c_str()),
                                  ! matches,
                                  [this] { owner.applySuggestedKeyToSongInfo(); } });
            }
            rows.push_back ({ "Previous Note", hasNotes && owner.selectedNoteIdx > 0,
                              [this] { owner.selectNote (owner.selectedNoteIdx - 1); } });
            rows.push_back ({ "Next Note", hasNotes && owner.selectedNoteIdx + 1 < owner.noteCount(),
                              [this] { owner.selectNote (owner.selectedNoteIdx + 1); } });
            repaint();
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            const int w = std::min (getWidth() - 24, 340);
            const int h = std::min (getHeight() - 24, 46 + static_cast<int> (rows.size()) * 28 + 12);
            return getLocalBounds().withSizeKeepingCentre (w, h);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.58f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);

            auto hdr = card.withHeight (38).reduced (12, 0);
            g.setColour (colour::text);
            g.setFont (font (14.0f, Weight::semibold));
            const auto ctx = owner.resolveKeyContext();
            g.drawFittedText ("Note Editor " + utf8Middot() + " " + ctx.badgeText, hdr.withTrimmedRight (28), juce::Justification::centredLeft, 1);
            g.setColour (colour::textDim);
            g.drawText ("X", hdr.removeFromRight (24), juce::Justification::centred);
            g.setColour (cHair());
            g.drawHorizontalLine (card.getY() + 38, static_cast<float> (card.getX() + 10), static_cast<float> (card.getRight() - 10));

            int y = card.getY() + 44;
            for (int i = 0; i < static_cast<int> (rows.size()); ++i)
            {
                const auto& r = rows[static_cast<size_t> (i)];
                const juce::Rectangle<int> rr (card.getX() + 10, y, card.getWidth() - 20, 26);
                if (i == hoverIdx && r.enabled)
                {
                    g.setColour (colour::accentSoft);
                    g.fillRoundedRectangle (rr.toFloat(), 5.0f);
                }
                g.setColour (r.enabled ? colour::text : colour::textFaint);
                g.setFont (font (12.0f, Weight::medium));
                g.drawFittedText (r.label, rr.reduced (8, 0), juce::Justification::centredLeft, 1, 0.8f);
                y += 28;
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            const int relY = e.y - (card.getY() + 44);
            const int idx = (card.contains (e.getPosition()) && relY >= 0) ? (relY / 28) : -1;
            const int next = (idx >= 0 && idx < static_cast<int> (rows.size())) ? idx : -1;
            if (next != hoverIdx) { hoverIdx = next; repaint(); }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            if (! card.contains (e.getPosition()))
            {
                owner.setMoreOverlayOpen (false);
                return;
            }
            if (e.y < card.getY() + 38 && e.x > card.getRight() - 36)
            {
                owner.setMoreOverlayOpen (false);
                return;
            }
            const int relY = e.y - (card.getY() + 44);
            const int idx = relY >= 0 ? (relY / 28) : -1;
            if (idx >= 0 && idx < static_cast<int> (rows.size()) && rows[static_cast<size_t> (idx)].enabled)
            {
                auto fn = rows[static_cast<size_t> (idx)].action;
                owner.setMoreOverlayOpen (false);
                if (fn)
                    fn();
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setMoreOverlayOpen (false);
                return true;
            }
            return false;
        }

        VocalPitchEditorView& owner;
        std::vector<Row> rows;
        int hoverIdx = -1;
    };

    // =========================================================================
    // ControlsOverlay: standalone Controls - 8 drawer
    // =========================================================================
    struct VocalPitchEditorView::ControlsOverlay final : public juce::Component
    {
        explicit ControlsOverlay (VocalPitchEditorView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            return getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 24, 380),
                                                           std::min (getHeight() - 24, 290));
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.58f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);
            auto hdr = card.withHeight (38).reduced (12, 0);
            g.setColour (colour::text);
            g.setFont (font (14.0f, Weight::semibold));
            g.drawText ("Note Editor Controls (8)", hdr.withTrimmedRight (28), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.drawText ("X", hdr.removeFromRight (24), juce::Justification::centred);
            g.setColour (cHair());
            g.drawHorizontalLine (card.getY() + 38, static_cast<float> (card.getX() + 10), static_cast<float> (card.getRight() - 10));

            int y = card.getY() + 46;
            for (int i = 0; i < 8; ++i)
            {
                const auto& sp = kKnobSpecs[static_cast<size_t> (i)];
                const juce::Rectangle<int> row (card.getX() + 14, y, card.getWidth() - 28, 26);
                g.setColour (colour::text);
                g.setFont (font (12.0f, Weight::medium));
                g.drawText (juce::String (sp.label) + " (" + sp.scope + ")", row.withTrimmedRight (90), juce::Justification::centredLeft);
                g.setColour (colour::accent);
                g.setFont (monoFont (12.0f));
                g.drawText (owner.formatKnobValue (i, owner.knobValueByIndex (i)), row.withLeft (row.getRight() - 90), juce::Justification::centredRight);
                y += 28;
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            if (! card.contains (e.getPosition()) || (e.y < card.getY() + 38 && e.x > card.getRight() - 36))
                setVisible (false);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { setVisible (false); return true; }
            return false;
        }

        VocalPitchEditorView& owner;
    };

    // =========================================================================
    // Standalone Window Static Route (clip-only entry)
    // =========================================================================
    void VocalPitchEditorView::open (Studio& studio, model::Id clipId, model::Id preferredLiveEffectId,
                                     const juce::Component* anchor,
                                     std::function<void (model::Id effectId)> onOpenLive)
    {
        auto targetClipId = clipId;
        const auto* clip = studio.project().findClip (targetClipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
        {
            if (const auto* sel = studio.project().findClip (studio.selectedClip());
                sel != nullptr && sel->kind == model::ClipKind::audio)
                targetClipId = sel->id;
            else
            {
                for (const auto& t : studio.project().tracks)
                    for (const auto& c : t.clips)
                        if (c.kind == model::ClipKind::audio && targetClipId == model::invalidId)
                            targetClipId = c.id;
            }
            clip = studio.project().findClip (targetClipId);
        }

        if (clip == nullptr || clip->kind != model::ClipKind::audio)
        {
            studio.setMessage ("Select a vocal audio clip to open Mr Vocal PitchTune Note Editor.");
            return;
        }

        // If an open Live window exists for preferredLiveEffectId, prefer hosting inside that peer.
        if (preferredLiveEffectId != model::invalidId
            && EffectEditor::openVocalPitchEditorInLiveWindow (preferredLiveEffectId, targetClipId))
            return;

        // If standalone window is already open for the SAME clip, raise & focus with state intact.
        if (activeWindow != nullptr && activeWindow->view() != nullptr
            && activeWindow->view()->targetClipId() == targetClipId)
        {
            if (activeWindow->isMinimised())
                activeWindow->setMinimised (false);
            activeWindow->setVisible (true);
            activeWindow->toFront (true);
            activeWindow->view()->reactivateForSameClip();
            return;
        }

        if (clip->takeGroup != model::invalidId)
        {
            const auto detachedId = studio.detachCompClipForPitchTune (targetClipId);
            if (detachedId == model::invalidId)
                return;
            targetClipId = detachedId;
        }

        closeWindow();
        auto view = std::make_unique<VocalPitchEditorView> (studio, targetClipId, preferredLiveEffectId, false);
        view->onOpenLiveEffect = std::move (onOpenLive);
        activeWindow = std::make_unique<PitchTuneWindow> ("Mr Vocal PitchTune - Note Editor", std::move (view));
        if (anchor != nullptr)
            centreWindowOnActiveMonitor (*activeWindow, anchor);
        if (activeWindow != nullptr && activeWindow->view() != nullptr)
            activeWindow->view()->focusPitchSheet();
    }

    void VocalPitchEditorView::closeWindow()
    {
        activeWindow.reset();
    }

    bool VocalPitchEditorView::isStandaloneWindowOpen() noexcept
    {
        return activeWindow != nullptr && activeWindow->isVisible();
    }

    VocalPitchEditorView* VocalPitchEditorView::activeStandaloneView() noexcept
    {
        return activeWindow != nullptr ? activeWindow->view() : nullptr;
    }

    // =========================================================================
    // Pure Time Tick Selector (>= 65 logical px spacing)
    // =========================================================================
    double VocalPitchEditorView::chooseSparseTimeStep (double spanSec, float logicalWidthPx) noexcept
    {
        static constexpr std::array<double, 14> kSteps {
            0.05, 0.1, 0.2, 0.25, 0.5, 1.0, 2.0, 3.0, 4.0, 5.0, 10.0, 15.0, 30.0, 60.0
        };
        const double safeSpan = std::max (0.05, spanSec);
        const double maxTicks = std::max (1.0, static_cast<double> (logicalWidthPx) / 68.0);
        const double minStep = safeSpan / maxTicks;
        for (double s : kSteps)
            if (s >= minStep)
                return s;
        return 60.0;
    }

    const char* VocalPitchEditorView::knobLabel (int knobIdx) noexcept
    {
        if (knobIdx < 0 || knobIdx >= static_cast<int> (kKnobSpecs.size()))
            return "";
        return kKnobSpecs[static_cast<size_t> (knobIdx)].label;
    }

    const char* VocalPitchEditorView::knobScopeLabel (int knobIdx) noexcept
    {
        if (knobIdx < 0 || knobIdx >= static_cast<int> (kKnobSpecs.size()))
            return "";
        return kKnobSpecs[static_cast<size_t> (knobIdx)].scope;
    }

    // =========================================================================
    // Construction & Destruction
    // =========================================================================
    VocalPitchEditorView::VocalPitchEditorView (Studio& s, model::Id cId, model::Id liveFxId, bool embedded)
        : studio (s), clipId (cId), preferredLiveId (liveFxId),
          songGenAtOpen (s.songGeneration()), embeddedMode (embedded)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        liveBackBtn = std::make_unique<ActionHitButton> (utf8LeftAng() + "  Live", "Return to Live mode (Esc)");
        liveBackBtn->onClick = [this] { triggerReturnToLive(); };
        addAndMakeVisible (*liveBackBtn);

        for (int i = 0; i < 6; ++i)
        {
            toolBtns[static_cast<size_t> (i)] = std::make_unique<ActionHitButton> (
                kToolLabels[static_cast<size_t> (i)],
                juce::String (kToolLabels[static_cast<size_t> (i)]) + " tool");
            toolBtns[static_cast<size_t> (i)]->onClick = [this, i] { setTool (static_cast<Tool> (i)); };
            addAndMakeVisible (*toolBtns[static_cast<size_t> (i)]);
        }

        fitBtn = std::make_unique<ActionHitButton> ("Fit", "Fit entire vocal phrase into view");
        fitBtn->onClick = [this] { fitFullPhrase(); };
        addAndMakeVisible (*fitBtn);

        detailBtn = std::make_unique<ActionHitButton> ("Detail", "Zoom in to ~2.35 s detail view around selection");
        detailBtn->onClick = [this] { zoomToDetail(); };
        addAndMakeVisible (*detailBtn);

        zoomOutBtn = std::make_unique<ActionHitButton> (utf8Minus(), "Zoom out time axis");
        zoomOutBtn->onClick = [this] { zoomByFactor (1.6); };
        addAndMakeVisible (*zoomOutBtn);

        zoomInBtn = std::make_unique<ActionHitButton> ("+", "Zoom in time axis");
        zoomInBtn->onClick = [this] { zoomByFactor (1.0 / 1.6); };
        addAndMakeVisible (*zoomInBtn);

        analyzeBtn = std::make_unique<ActionHitButton> ("Analyze", "Analyze (or re-analyze) the immutable raw vocal recording");
        analyzeBtn->onClick = [this]
        {
            if (analyzing.load()) cancelWorkers();
            else                  startAnalysis (true);
        };
        addAndMakeVisible (*analyzeBtn);

        snapBtn = std::make_unique<ActionHitButton> ("Snap", "Snap selected unlocked note to active scale");
        snapBtn->onClick = [this] { snapSelectedToScale (selectedNoteIdx >= 0); };
        addAndMakeVisible (*snapBtn);

        joinBtn = std::make_unique<ActionHitButton> ("Join", "Join selected note with the next unlocked note");
        joinBtn->onClick = [this] { (void) joinSelectedWithNext(); };
        addAndMakeVisible (*joinBtn);

        protectBtn = std::make_unique<ActionHitButton> ("Protect", "Protect selected note from destructive changes");
        protectBtn->onClick = [this] { toggleProtectSelected(); };
        addAndMakeVisible (*protectBtn);

        resetBtn = std::make_unique<ActionHitButton> ("Reset", "Reset selected note pitch, timing, formant, and gain edits");
        resetBtn->onClick = [this] { resetSelectedNote(); };
        addAndMakeVisible (*resetBtn);

        moreBtn = std::make_unique<ActionHitButton> ("More" + utf8Ellip(), "More Note Editor actions (Curve, Formant, Audio to MIDI, Harmony, Revert)");
        moreBtn->onClick = [this] { setMoreOverlayOpen (! isMoreOverlayOpen()); };
        addAndMakeVisible (*moreBtn);

        for (int i = 0; i < 3; ++i)
        {
            auditionBtns[static_cast<size_t> (i)] = std::make_unique<ActionHitButton> (
                kAuditionLabels[static_cast<size_t> (i)],
                juce::String ("Audition mode: ") + kAuditionLabels[static_cast<size_t> (i)]);
            auditionBtns[static_cast<size_t> (i)]->onClick = [this, i] { applyAuditionMode (static_cast<AuditionMode> (i)); };
            addAndMakeVisible (*auditionBtns[static_cast<size_t> (i)]);
        }

        playBtn = std::make_unique<ActionHitButton> (utf8PlayTri() + "  Play", "Play or pause transport (Space)");
        playBtn->onClick = [this] { studio.togglePlay(); };
        addAndMakeVisible (*playBtn);

        for (int i = 0; i < 8; ++i)
        {
            knobs[static_cast<size_t> (i)] = std::make_unique<RotaryKnobControl> (*this, i);
            addAndMakeVisible (*knobs[static_cast<size_t> (i)]);
        }

        if (! embeddedMode)
        {
            standaloneControlsBtn = std::make_unique<ActionHitButton> ("Controls " + utf8Middot() + " 8", "Inspect all 8 Note Editor controls");
            standaloneControlsBtn->onClick = [this]
            {
                if (controlsOverlay != nullptr)
                {
                    controlsOverlay->setVisible (! controlsOverlay->isVisible());
                    if (controlsOverlay->isVisible())
                        controlsOverlay->toFront (true);
                }
            };
            addAndMakeVisible (*standaloneControlsBtn);

            standaloneUndoBtn = std::make_unique<ActionHitButton> ("Undo", "Undo Note Editor change (Ctrl+Z)");
            standaloneUndoBtn->onClick = [this] { (void) undoDraft(); };
            addAndMakeVisible (*standaloneUndoBtn);

            standaloneRedoBtn = std::make_unique<ActionHitButton> ("Redo", "Redo Note Editor change (Ctrl+Shift+Z)");
            standaloneRedoBtn->onClick = [this] { (void) redoDraft(); };
            addAndMakeVisible (*standaloneRedoBtn);

            controlsOverlay = std::make_unique<ControlsOverlay> (*this);
            addChildComponent (*controlsOverlay);
        }

        moreOverlay = std::make_unique<MoreOverlay> (*this);
        addChildComponent (*moreOverlay);

        studio.addListener (this);
        if (embeddedMode)
            setSize (bodyWidth, bodyHeight);
        else
            setSize (defaultWidth, defaultHeight);
        syncFromClip();
        startAnalysis (false);
        startTimerHz (24);
    }

    VocalPitchEditorView::~VocalPitchEditorView()
    {
        aliveFlag->store (false, std::memory_order_release);
        cancelWorkers();
        stopTimer();
        studio.clearPitchTuneAudition();
        studio.removeListener (this);
    }

    // =========================================================================
    // Coordinate System & Geometry Helpers
    // =========================================================================
    float VocalPitchEditorView::layoutScale() const noexcept
    {
        const float baseW = static_cast<float> (embeddedMode ? bodyWidth : defaultWidth);
        const float baseH = static_cast<float> (embeddedMode ? bodyHeight : defaultHeight);
        return std::max (0.35f, std::min (static_cast<float> (getWidth()) / baseW,
                                          static_cast<float> (getHeight()) / baseH));
    }

    float VocalPitchEditorView::layoutOriginX() const noexcept
    {
        const float s = layoutScale();
        const float baseW = static_cast<float> (embeddedMode ? bodyWidth : defaultWidth);
        return (static_cast<float> (getWidth()) - baseW * s) * 0.5f;
    }

    float VocalPitchEditorView::layoutOriginY() const noexcept
    {
        const float s = layoutScale();
        const float baseH = static_cast<float> (embeddedMode ? bodyHeight : defaultHeight);
        return (static_cast<float> (getHeight()) - baseH * s) * 0.5f;
    }

    juce::Rectangle<float> VocalPitchEditorView::logicalToLocal (float lx, float ly, float lw, float lh) const noexcept
    {
        const float s = layoutScale();
        const float ox = layoutOriginX();
        const float oy = layoutOriginY();
        const float yOff = embeddedMode ? 58.0f : 0.0f;
        return { ox + lx * s, oy + (ly - yOff) * s, lw * s, lh * s };
    }

    VocalPitchEditorView::GridTransform VocalPitchEditorView::computeGridTransform() const noexcept
    {
        GridTransform gt;
        gt.sheet = logicalToLocal (16.0f, 127.0f, 928.0f, 316.0f);
        gt.ruler = logicalToLocal (16.0f, 127.0f, 928.0f, 21.0f);
        gt.piano = logicalToLocal (16.0f, 148.0f, 40.0f, 295.0f);
        gt.plot  = logicalToLocal (56.0f, 148.0f, 888.0f, 295.0f);

        const double refHz = resolveLinkedRefHz();
        gt.refShiftSemis = 12.0 * std::log2 (std::clamp (refHz, 430.0, 450.0) / 440.0);
        gt.startSec = viewStartSec;
        gt.spanSec = std::max (0.15, viewSpanSec);

        // Fit voiced extents inside visible time span with 2 lanes of padding above & below
        const double endSec = gt.startSec + gt.spanSec;
        float minM = 127.0f;
        float maxM = 0.0f;
        bool anyVisible = false;
        for (const auto& n : draftNotes)
        {
            if (effEndOf (n) >= gt.startSec && effStartOf (n) <= endSec)
            {
                const float em = n.origMidiCenter + n.centerOffsetCents * 0.01f - static_cast<float> (gt.refShiftSemis);
                minM = std::min (minM, em);
                maxM = std::max (maxM, em);
                anyVisible = true;
            }
        }
        int lo = anyVisible ? (static_cast<int> (std::floor (minM)) - 2) : 54;
        int hi = anyVisible ? (static_cast<int> (std::ceil (maxM)) + 2) : 74;
        lo = std::clamp (lo, 24, 96);
        hi = std::clamp (hi, lo + 4, 108);

        const int minRows = detailZoomActive ? 9 : 18;
        const int cnt = std::max (hi - lo + 1, minRows);
        gt.hiMidi = std::clamp (static_cast<int> (std::ceil (0.5 * static_cast<double> (hi + lo + cnt - 1))), lo + cnt - 1, 108);
        gt.numRows = cnt;
        gt.rowH = gt.plot.getHeight() / static_cast<float> (std::max (1, cnt));
        return gt;
    }

    const VocalPitchEditorView::GridTransform& VocalPitchEditorView::activeTransform() const noexcept
    {
        if (dragMode != DragMode::none && dragMode != DragMode::pan)
            return frozenTransform;
        cachedTransform = computeGridTransform();
        return cachedTransform;
    }

    // =========================================================================
    // Model / Song / RefHz Resolution
    // =========================================================================
    const model::Clip* VocalPitchEditorView::findClip (const model::Track** ownerTrackOut) const
    {
        for (const auto& t : studio.project().tracks)
            for (const auto& c : t.clips)
                if (c.id == clipId)
                {
                    if (ownerTrackOut != nullptr)
                        *ownerTrackOut = &t;
                    return &c;
                }
        return nullptr;
    }

    model::Id VocalPitchEditorView::resolveLinkedLiveEffect (int* channelOut) const
    {
        const model::Track* owner = nullptr;
        const auto* clip = findClip (&owner);
        if (clip == nullptr || owner == nullptr)
            return model::invalidId;
        const int ch = owner->mixerChannel;
        if (channelOut != nullptr)
            *channelOut = ch;
        if (ch < 0 || ch >= static_cast<int> (studio.project().mixer.size()))
            return model::invalidId;

        const auto& mc = studio.project().mixer[static_cast<size_t> (ch)];
        if (preferredLiveId != model::invalidId)
        {
            for (const auto& fx : mc.effects)
                if (fx.id == preferredLiveId && fx.type == "mrAutoPitch")
                    return fx.id;
        }
        for (const auto& fx : mc.effects)
            if (fx.type == "mrAutoPitch")
                return fx.id;
        return model::invalidId;
    }

    double VocalPitchEditorView::resolveLinkedRefHz() const noexcept
    {
        const auto liveId = resolveLinkedLiveEffect();
        if (liveId == model::invalidId)
            return 440.0;
        if (const auto* fx = studio.project().findEffect (liveId))
        {
            if (const auto it = fx->params.find ("refHz"); it != fx->params.end())
                return std::clamp (static_cast<double> (it->second), 430.0, 450.0);
        }
        return 440.0;
    }

    VocalPitchEditorView::KeyContext VocalPitchEditorView::resolveKeyContext() const
    {
        KeyContext ctx;
        const auto songKey = studio.songKey();
        const auto liveId = resolveLinkedLiveEffect();
        const model::Effect* liveFx = liveId != model::invalidId ? studio.project().findEffect (liveId) : nullptr;

        const bool follow = liveFx == nullptr
                                ? true
                                : (liveFx->params.count ("followSongKey") == 0 || liveFx->params.at ("followSongKey") >= 0.5f);
        ctx.followingSongKey = follow;

        if (follow)
        {
            ctx.songKeyAssigned = songKey.has_value();
            ctx.mask = model::scale::pitchClassMask (songKey);
            if (songKey)
            {
                ctx.tonic = songKey->tonic;
                ctx.spellingKey = *songKey;
                ctx.badgeText = juce::String::fromUTF8 (model::scale::songKeyName (*songKey).c_str());
            }
            else
            {
                ctx.tonic = 0;
                ctx.spellingKey = { 0, model::scale::Mode::major };
                ctx.badgeText = "Chromatic";
            }
            return ctx;
        }

        auto paramVal = [liveFx] (const char* id, float def) -> float
        {
            if (liveFx == nullptr) return def;
            const auto it = liveFx->params.find (id);
            return it != liveFx->params.end() ? it->second : def;
        };
        const int keyRoot = std::clamp (juce::roundToInt (paramVal ("key", 0.0f)), 0, 11);
        const int scaleChoice = std::clamp (juce::roundToInt (paramVal ("scale", 1.0f)), 0, 6);
        ctx.tonic = keyRoot;
        const auto spellMode = (scaleChoice == 2 || scaleChoice == 4 || scaleChoice == 6)
                                   ? model::scale::Mode::minor
                                   : model::scale::Mode::major;
        ctx.spellingKey = { keyRoot, spellMode };
        if (scaleChoice == 5)
        {
            std::uint16_t m = 0;
            for (int pc = 0; pc < 12; ++pc)
                if (paramVal (("note" + std::to_string (pc)).c_str(), 1.0f) >= 0.5f)
                    m |= static_cast<std::uint16_t> (1u << pc);
            ctx.mask = m != 0u ? m : 0x0FFFu;
        }
        else
        {
            ctx.mask = dsp::mrAutoPitch::scaleMask (keyRoot, scaleChoice);
        }

        static constexpr const char* scaleLabels[] {
            "Chromatic", "Major", "Minor", "Pent Major", "Pent Minor", "Custom", "Harmonic Minor"
        };
        const auto rootName = juce::String::fromUTF8 (model::scale::pitchClassName (keyRoot, ctx.spellingKey).c_str());
        ctx.badgeText = rootName + " " + scaleLabels[scaleChoice];
        return ctx;
    }

    juce::String VocalPitchEditorView::spellPitch (float midi, model::scale::SongKey spellingKey, bool includeOctave) const
    {
        if (midi < 0.0f)
            return "--";
        const int nearest = juce::roundToInt (midi);
        const int pc = ((nearest % 12) + 12) % 12;
        const int octave = static_cast<int> (std::floor (static_cast<double> (nearest) / 12.0)) - 1;
        auto name = juce::String::fromUTF8 (model::scale::pitchClassName (pc, spellingKey).c_str());
        name = name.replace ("#", utf8Sharp());
        return includeOctave ? (name + juce::String (octave)) : name;
    }

    juce::File VocalPitchEditorView::rawSourceFile() const
    {
        const auto* clip = findClip();
        if (clip == nullptr)
            return juce::File();
        const auto& path = (clip->pitchEdit && ! clip->pitchEdit->sourceFile.empty())
                               ? clip->pitchEdit->sourceFile
                               : clip->audioFile;
        return juce::File (juce::String::fromUTF8 (path.c_str()));
    }

    double VocalPitchEditorView::clipDurationSec() const noexcept
    {
        if (analysis.durationSec > 0.05)
            return analysis.durationSec;
        double maxEnd = 4.0;
        for (const auto& n : draftNotes)
            maxEnd = std::max (maxEnd, effEndOf (n) + 0.15);
        return maxEnd;
    }

    // =========================================================================
    // Sync, Lifecycle, Undo/Redo, Tools, Zoom
    // =========================================================================
    void VocalPitchEditorView::syncFromClip()
    {
        const auto* clip = findClip();
        if (clip == nullptr)
            return;
        if (clip->pitchEdit)
        {
            draftNotes = clip->pitchEdit->notes;
            draftProtectedSpans = clip->pitchEdit->protectedSpans;
            draftSibilanceTrimDb = clip->pitchEdit->sibilanceTrimDb;
            draftBreathTrimDb = clip->pitchEdit->breathTrimDb;
            nextRevision = std::max (nextRevision, clip->pitchEdit->editRevision + 1);
        }
        if (selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            selectedNoteIdx = draftNotes.empty() ? -1 : 0;
        refreshControls();
    }

    void VocalPitchEditorView::reactivateForSameClip()
    {
        applyAuditionMode (auditionMode);
        refreshControls();
        focusPitchSheet();
        repaint();
    }

    void VocalPitchEditorView::suspendAudition()
    {
        studio.clearPitchTuneAudition();
    }

    void VocalPitchEditorView::projectChanged()
    {
        if (studio.songGeneration() != songGenAtOpen || findClip() == nullptr)
        {
            if (embeddedMode)
            {
                if (onRequestReturnToLive)
                    onRequestReturnToLive (false);
            }
            else
            {
                closeWindow();
            }
            return;
        }
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::timerCallback()
    {
        playBtn->setLabel (studio.isPlaying() ? "Pause" : (utf8PlayTri() + "  Play"));
        playBtn->setActiveState (studio.isPlaying());
        analyzeBtn->setLabel (analyzing.load() ? "Cancel" : "Analyze");
        if (studio.isPlaying() || analyzing.load() || rendering.load())
            repaint();
    }

    void VocalPitchEditorView::setTool (Tool t)
    {
        activeTool = t;
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::fitFullPhrase()
    {
        detailZoomActive = false;
        viewStartSec = 0.0;
        viewSpanSec = std::max (0.5, clipDurationSec());
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::zoomToDetail()
    {
        const double dur = std::max (0.5, clipDurationSec());
        const double targetSpan = std::min (dur, 2.35);
        double centerSec = dur * 0.5;
        if (const auto* n = selectedNote())
            centerSec = 0.5 * (effStartOf (*n) + effEndOf (*n));
        viewSpanSec = targetSpan;
        viewStartSec = std::clamp (centerSec - 0.5 * viewSpanSec, 0.0, std::max (0.0, dur - viewSpanSec));
        detailZoomActive = (viewSpanSec < dur - 0.05);
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::zoomByFactor (double multiplier, std::optional<double> anchorSec)
    {
        const double dur = std::max (0.5, clipDurationSec());
        const double oldSpan = std::max (0.2, viewSpanSec);
        const double newSpan = std::clamp (oldSpan * multiplier, std::min (dur, 0.4), dur);
        const double anchor = anchorSec.has_value() ? *anchorSec : (viewStartSec + 0.5 * oldSpan);
        const double rel = (anchor - viewStartSec) / oldSpan;
        viewSpanSec = newSpan;
        viewStartSec = std::clamp (anchor - rel * newSpan, 0.0, std::max (0.0, dur - newSpan));
        detailZoomActive = (viewSpanSec < dur - 0.05);
        refreshControls();
        repaint();
    }

    bool VocalPitchEditorView::isDetailZoomed() const noexcept
    {
        return detailZoomActive;
    }

    void VocalPitchEditorView::selectNote (int idx)
    {
        if (draftNotes.empty() || idx < 0)
            selectedNoteIdx = -1;
        else
            selectedNoteIdx = std::clamp (idx, 0, static_cast<int> (draftNotes.size()) - 1);
        if (const auto* n = selectedNote(); n != nullptr && detailZoomActive)
        {
            const double dur = std::max (0.5, clipDurationSec());
            const double mid = 0.5 * (effStartOf (*n) + effEndOf (*n));
            if (mid < viewStartSec || mid > viewStartSec + viewSpanSec)
                viewStartSec = std::clamp (mid - 0.5 * viewSpanSec, 0.0, std::max (0.0, dur - viewSpanSec));
        }
        refreshControls();
        repaint();
    }

    const model::PitchTuneNote* VocalPitchEditorView::selectedNote() const noexcept
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return nullptr;
        return &draftNotes[static_cast<size_t> (selectedNoteIdx)];
    }

    void VocalPitchEditorView::pushUndoSnapshot()
    {
        draftUndoStack.push_back ({ draftNotes, draftProtectedSpans, draftSibilanceTrimDb, draftBreathTrimDb, selectedNoteIdx });
        if (draftUndoStack.size() > 50)
            draftUndoStack.erase (draftUndoStack.begin());
        draftRedoStack.clear();
        if (onEditorStateChanged)
            onEditorStateChanged();
    }

    bool VocalPitchEditorView::undoDraft()
    {
        if (draftUndoStack.empty())
            return false;
        draftRedoStack.push_back ({ draftNotes, draftProtectedSpans, draftSibilanceTrimDb, draftBreathTrimDb, selectedNoteIdx });
        auto snap = std::move (draftUndoStack.back());
        draftUndoStack.pop_back();
        draftNotes = std::move (snap.notes);
        draftProtectedSpans = std::move (snap.protectedSpans);
        draftSibilanceTrimDb = snap.sibilanceTrimDb;
        draftBreathTrimDb = snap.breathTrimDb;
        selectedNoteIdx = std::clamp (snap.selectedIdx, -1, static_cast<int> (draftNotes.size()) - 1);
        refreshControls();
        scheduleRenderFromDraft();
        if (onEditorStateChanged)
            onEditorStateChanged();
        repaint();
        return true;
    }

    bool VocalPitchEditorView::redoDraft()
    {
        if (draftRedoStack.empty())
            return false;
        draftUndoStack.push_back ({ draftNotes, draftProtectedSpans, draftSibilanceTrimDb, draftBreathTrimDb, selectedNoteIdx });
        auto snap = std::move (draftRedoStack.back());
        draftRedoStack.pop_back();
        draftNotes = std::move (snap.notes);
        draftProtectedSpans = std::move (snap.protectedSpans);
        draftSibilanceTrimDb = snap.sibilanceTrimDb;
        draftBreathTrimDb = snap.breathTrimDb;
        selectedNoteIdx = std::clamp (snap.selectedIdx, -1, static_cast<int> (draftNotes.size()) - 1);
        refreshControls();
        scheduleRenderFromDraft();
        if (onEditorStateChanged)
            onEditorStateChanged();
        repaint();
        return true;
    }

    // =========================================================================
    // Analysis & Background Rendering
    // =========================================================================
    void VocalPitchEditorView::cancelWorkers()
    {
        cancelFlag->store (true, std::memory_order_release);
        if (workerThread != nullptr)
        {
            workerThread->stopThread (4000);
            workerThread.reset();
        }
        analyzing.store (false);
        rendering.store (false);
    }

    void VocalPitchEditorView::analyzeSynchronouslyForPreview()
    {
        const auto src = rawSourceFile();
        juce::AudioBuffer<float> buf;
        double sr = 48000.0;
        if (! readAudioFile (src, buf, sr).ok())
            return;
        const auto mono = mixBufferToMono (buf);
        const double refHz = resolveLinkedRefHz();
        analysis = dsp::analyzeVocalMono (mono.data(), static_cast<int> (mono.size()), sr, refHz);
        suggestedKey = dsp::suggestVocalKey (analysis);
        if (draftNotes.empty())
        {
            for (const auto& an : analysis.notes)
            {
                model::PitchTuneNote n;
                n.id = an.id;
                n.startSec = an.startSec;
                n.endSec = an.endSec;
                n.origMidiCenter = an.medianMidi;
                n.rmsDb = an.rmsDb;
                draftNotes.push_back (n);
            }
            draftProtectedSpans = analysis.protectedSpans;
        }
        if (! draftNotes.empty() && selectedNoteIdx < 0)
            selectedNoteIdx = std::min (static_cast<int> (draftNotes.size()) - 1, 0);
        fitFullPhrase();
        statusLabelText = "Ready " + utf8Middot() + " " + juce::String (static_cast<int> (draftNotes.size())) + " notes";
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::startAnalysis (bool forceRecompute)
    {
        const auto src = rawSourceFile();
        if (! src.existsAsFile())
        {
            statusLabelText = "Source audio file missing";
            repaint();
            return;
        }

        cancelWorkers();
        cancelFlag = std::make_shared<std::atomic<bool>> (false);
        analyzing.store (true);
        statusLabelText = "Analyzing vocal pitch...";
        repaint();

        auto alive = aliveFlag;
        auto cancel = cancelFlag;
        const double refHz = resolveLinkedRefHz();
        const auto cacheFile = cacheFileFor (src, 2, refHz);
        const auto expectedClipId = clipId;
        const auto expectedSourcePath = src.getFullPathName().toStdString();

        struct AnalyzeThread final : public juce::Thread
        {
            explicit AnalyzeThread (std::function<void()> fn) : Thread ("PitchTuneAnalyze"), work (std::move (fn)) {}
            void run() override { work(); }
            std::function<void()> work;
        };

        workerThread = std::make_unique<AnalyzeThread> ([this, alive, cancel, src, cacheFile, refHz, forceRecompute, expectedClipId, expectedSourcePath]
        {
            dsp::VocalAnalysisResult res;
            bool loadedFromCache = false;
            if (! forceRecompute && loadAnalysisCache (cacheFile, res))
                loadedFromCache = true;

            if (! loadedFromCache)
            {
                juce::AudioBuffer<float> buf;
                double sr = 48000.0;
                const auto readRes = readAudioFile (src, buf, sr);
                if (readRes.ok() && ! cancel->load (std::memory_order_relaxed))
                {
                    const auto mono = mixBufferToMono (buf);
                    res = dsp::analyzeVocalMono (mono.data(), static_cast<int> (mono.size()), sr, refHz, 0.0, 0.0, cancel.get());
                    if (! res.cancelled && ! res.frames.empty())
                        (void) saveAnalysisCache (cacheFile, res);
                }
            }

            juce::MessageManager::callAsync ([this, alive, cancel, res = std::move (res), loadedFromCache, forceRecompute, expectedClipId, expectedSourcePath]() mutable
            {
                if (! alive->load (std::memory_order_acquire))
                    return;
                analyzing.store (false);
                // Reject stale analysis results if clip or source changed while worker ran
                if (clipId != expectedClipId || rawSourceFile().getFullPathName().toStdString() != expectedSourcePath)
                    return;
                if (res.cancelled || cancel->load (std::memory_order_relaxed))
                {
                    statusLabelText = "Analysis cancelled";
                    repaint();
                    return;
                }
                if (forceRecompute && ! draftNotes.empty())
                    pushUndoSnapshot();
                analysis = std::move (res);
                suggestedKey = dsp::suggestVocalKey (analysis);
                if (forceRecompute || draftNotes.empty())
                {
                    draftNotes.clear();
                    for (const auto& an : analysis.notes)
                    {
                        model::PitchTuneNote n;
                        n.id = an.id;
                        n.startSec = an.startSec;
                        n.endSec = an.endSec;
                        n.origMidiCenter = an.medianMidi;
                        n.rmsDb = an.rmsDb;
                        draftNotes.push_back (n);
                    }
                    draftProtectedSpans = analysis.protectedSpans;
                }
                if (! draftNotes.empty() && (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size())))
                    selectedNoteIdx = 0;
                fitFullPhrase();
                statusLabelText = (loadedFromCache ? juce::String ("Cached") : juce::String ("Analyzed"))
                                  + " " + utf8Middot() + " " + juce::String (static_cast<int> (draftNotes.size())) + " notes";
                refreshControls();
                applyAuditionMode (auditionMode);
                repaint();
            });
        });
        workerThread->startThread (juce::Thread::Priority::normal);
    }

    void VocalPitchEditorView::scheduleRenderFromDraft()
    {
        const auto src = rawSourceFile();
        if (! src.existsAsFile() || analysis.frames.empty())
            return;

        cancelWorkers();
        cancelFlag = std::make_shared<std::atomic<bool>> (false);
        rendering.store (true);
        statusLabelText = "Rendering vocal edits...";
        repaint();

        const auto rev = nextRevision++;
        const auto targetFolder = studio.pitchTuneEditsFolder();
        const auto notesSnapshot = draftNotes;
        const auto protectedSnapshot = draftProtectedSpans;
        const auto analysisSnapshot = analysis;
        const dsp::VocalRenderOptions renderOpts { draftSibilanceTrimDb, draftBreathTrimDb };
        const auto alive = aliveFlag;
        const auto cancel = cancelFlag;
        const auto targetClip = clipId;

        model::PitchTuneEdit editModel;
        editModel.version = 1;
        editModel.algorithmVersion = 1;
        editModel.sourceFile = src.getFullPathName().toStdString();
        editModel.sourceSize = static_cast<std::int64_t> (src.getSize());
        editModel.sourceMtimeMs = static_cast<std::int64_t> (src.getLastModificationTime().toMilliseconds());
        editModel.sourceSampleRate = analysisSnapshot.sampleRate;
        editModel.regionStartSec = analysisSnapshot.regionStartSec;
        editModel.regionEndSec = analysisSnapshot.regionEndSec;
        editModel.editRevision = rev;
        editModel.sibilanceTrimDb = draftSibilanceTrimDb;
        editModel.breathTrimDb = draftBreathTrimDb;
        editModel.notes = notesSnapshot;
        editModel.protectedSpans = protectedSnapshot;

        auto renderJob = std::make_shared<Studio::ScopedRenderJob> (studio.beginPitchTuneRenderJob());

        struct RenderThread final : public juce::Thread
        {
            explicit RenderThread (std::function<void()> fn) : Thread ("PitchTuneRender"), work (std::move (fn)) {}
            void run() override { work(); }
            std::function<void()> work;
        };

        workerThread = std::make_unique<RenderThread> ([this, alive, cancel, src, targetFolder, analysisSnapshot,
                                                        notesSnapshot, protectedSnapshot, renderOpts,
                                                        editModel = std::move (editModel), rev, targetClip, renderJob]() mutable
        {
            juce::AudioBuffer<float> srcBuf;
            double sr = 48000.0;
            const auto readRes = readAudioFile (src, srcBuf, sr);
            juce::File outFile;
            bool ok = false;

            if (readRes.ok() && srcBuf.getNumSamples() > 0 && ! cancel->load (std::memory_order_relaxed))
            {
                std::vector<dsp::VocalNoteEdit> dspEdits;
                dspEdits.reserve (notesSnapshot.size());
                for (const auto& n : notesSnapshot)
                {
                    dsp::VocalNoteEdit e;
                    e.startSec = n.startSec;
                    e.endSec = n.endSec;
                    e.origMedianMidi = n.origMidiCenter;
                    e.centerOffsetCents = n.centerOffsetCents;
                    e.driftCorrection = n.driftCorrection;
                    e.vibratoScale = n.vibratoScale;
                    e.locked = n.locked;
                    e.curveAnchors = n.curveAnchors;
                    e.targetStartSec = n.targetStartSec;
                    e.targetEndSec = n.targetEndSec;
                    e.gainDb = n.gainDb;
                    e.formantPreserve = n.formantPreserve;
                    e.formantShiftSt = n.formantShiftSt;
                    e.addedVibratoCents = n.addedVibratoCents;
                    e.addedVibratoHz = n.addedVibratoHz;
                    dspEdits.push_back (std::move (e));
                }

                juce::AudioBuffer<float> dstBuf (srcBuf.getNumChannels(), srcBuf.getNumSamples());
                const float* sL = srcBuf.getReadPointer (0);
                const float* sR = srcBuf.getNumChannels() > 1 ? srcBuf.getReadPointer (1) : nullptr;
                float* dL = dstBuf.getWritePointer (0);
                float* dR = srcBuf.getNumChannels() > 1 ? dstBuf.getWritePointer (1) : nullptr;

                if (dsp::renderVocalPitchEdits (sL, sR, srcBuf.getNumSamples(), sr, analysisSnapshot,
                                                dspEdits, protectedSnapshot, dL, dR, cancel.get(), renderOpts))
                {
                    (void) targetFolder.createDirectory();
                    const auto stem = src.getFileNameWithoutExtension();
                    outFile = targetFolder.getChildFile (stem + "_pt_r" + juce::String (static_cast<juce::int64> (rev)) + ".wav");
                    ok = writeFloatWav (outFile, dstBuf, sr).ok();
                }
            }

            renderJob->release();

            juce::MessageManager::callAsync ([this, alive, cancel, ok, outFile, editModel = std::move (editModel), rev, targetClip]() mutable
            {
                if (! alive->load (std::memory_order_acquire))
                    return;
                rendering.store (false);
                if (! ok || cancel->load (std::memory_order_relaxed))
                {
                    statusLabelText = cancel->load() ? "Render cancelled" : "Render failed";
                    repaint();
                    return;
                }
                const auto res = studio.applyPitchTuneEdit (targetClip, std::move (editModel), outFile, rev);
                statusLabelText = res.ok() ? ("Applied rev " + juce::String (static_cast<juce::int64> (rev)))
                                           : juce::String::fromUTF8 (res.message().c_str());
                applyAuditionMode (auditionMode);
                repaint();
            });
        });
        workerThread->startThread (juce::Thread::Priority::normal);
    }

    // =========================================================================
    // Audition & Note Actions
    // =========================================================================
    void VocalPitchEditorView::applyAuditionMode (AuditionMode mode)
    {
        auditionMode = mode;
        for (int i = 0; i < 3; ++i)
            auditionBtns[static_cast<size_t> (i)]->setActiveState (static_cast<int> (mode) == i);

        const auto* clip = findClip();
        if (clip == nullptr)
            return;
        const auto liveId = resolveLinkedLiveEffect();
        const auto srcPath = rawSourceFile().getFullPathName().toStdString();

        engine::ProjectPlayer::PitchTuneAudition aud;
        if (mode == AuditionMode::original)
        {
            aud.clipId = clipId;
            aud.fileOverride = srcPath;
            aud.bypassEffectId = liveId;
        }
        else if (mode == AuditionMode::edited)
        {
            aud.clipId = clipId;
            aud.bypassEffectId = liveId;
        }
        else
        {
            aud.clipId = clipId;
            aud.enableEffectId = liveId;
        }
        studio.setPitchTuneAudition (std::move (aud));
        repaint();
    }

    void VocalPitchEditorView::snapSelectedToScale (bool selectedOnly)
    {
        const auto ctx = resolveKeyContext();
        bool changedAny = false;
        for (size_t i = 0; i < draftNotes.size(); ++i)
        {
            if (selectedOnly && static_cast<int> (i) != selectedNoteIdx)
                continue;
            const auto& n = draftNotes[i];
            if (! n.locked)
            {
                changedAny = true;
                break;
            }
        }
        if (! changedAny)
            return;

        pushUndoSnapshot();
        for (size_t i = 0; i < draftNotes.size(); ++i)
        {
            if (selectedOnly && static_cast<int> (i) != selectedNoteIdx)
                continue;
            auto& n = draftNotes[i];
            if (n.locked)
                continue;
            const float currentMidi = n.origMidiCenter + n.centerOffsetCents / 100.0f;
            const float delta = dsp::nearestScaleOffsetCents (currentMidi, ctx.mask);
            n.centerOffsetCents = std::clamp (n.centerOffsetCents + delta, -1200.0f, 1200.0f);
        }
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
    }

    bool VocalPitchEditorView::splitNoteAt (int noteIdx, double splitT)
    {
        if (noteIdx < 0 || noteIdx >= static_cast<int> (draftNotes.size()))
            return false;
        auto& n = draftNotes[static_cast<size_t> (noteIdx)];
        if (n.locked)
            return false;
        const double eStart = effStartOf (n);
        const double eEnd = effEndOf (n);
        if (splitT <= eStart + 0.035 || splitT >= eEnd - 0.035)
            return false;

        pushUndoSnapshot();
        auto& target = draftNotes[static_cast<size_t> (noteIdx)];
        const double frac = (splitT - eStart) / std::max (1.0e-5, eEnd - eStart);
        const double srcSplit = target.startSec + (target.endSec - target.startSec) * frac;

        model::PitchTuneNote right = target;
        model::Id maxId = 0;
        for (const auto& item : draftNotes)
            maxId = std::max (maxId, item.id);
        right.id = maxId + 1;
        right.startSec = srcSplit;
        right.targetStartSec = target.targetStartSec >= 0.0 ? splitT : -1.0;
        target.endSec = srcSplit;
        target.targetEndSec = target.targetEndSec >= 0.0 ? splitT : -1.0;

        // Partition curve anchors cleanly across the split boundary
        std::vector<std::pair<double, float>> leftCurves, rightCurves;
        for (const auto& pt : target.curveAnchors)
        {
            if (pt.first <= srcSplit) leftCurves.push_back (pt);
            else                      rightCurves.push_back (pt);
        }
        target.curveAnchors = std::move (leftCurves);
        right.curveAnchors = std::move (rightCurves);

        draftNotes.insert (draftNotes.begin() + (noteIdx + 1), std::move (right));
        selectedNoteIdx = noteIdx + 1;
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
        return true;
    }

    bool VocalPitchEditorView::joinSelectedWithNext()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx + 1 >= static_cast<int> (draftNotes.size()))
            return false;
        if (draftNotes[static_cast<size_t> (selectedNoteIdx)].locked
            || draftNotes[static_cast<size_t> (selectedNoteIdx + 1)].locked)
            return false;

        pushUndoSnapshot();
        auto& a = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        const auto& b = draftNotes[static_cast<size_t> (selectedNoteIdx + 1)];
        a.endSec = b.endSec;
        if (b.targetEndSec >= 0.0)
            a.targetEndSec = b.targetEndSec;
        else if (a.targetEndSec >= 0.0)
            a.targetEndSec = b.endSec;
        a.curveAnchors.insert (a.curveAnchors.end(), b.curveAnchors.begin(), b.curveAnchors.end());
        std::sort (a.curveAnchors.begin(), a.curveAnchors.end(),
                   [] (const auto& p1, const auto& p2) { return p1.first < p2.first; });
        draftNotes.erase (draftNotes.begin() + (selectedNoteIdx + 1));
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
        return true;
    }

    void VocalPitchEditorView::toggleProtectSelected()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        pushUndoSnapshot();
        auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        n.locked = ! n.locked;
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::resetSelectedNote()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        if (n.locked)
            return;
        pushUndoSnapshot();
        n.centerOffsetCents = 0.0f;
        n.driftCorrection = 0.0f;
        n.vibratoScale = 1.0f;
        n.curveAnchors.clear();
        n.targetStartSec = -1.0;
        n.targetEndSec = -1.0;
        n.gainDb = 0.0f;
        n.formantPreserve = true;
        n.formantShiftSt = 0.0f;
        n.addedVibratoCents = 0.0f;
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::clearSelectedCurve()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        if (n.locked || n.curveAnchors.empty())
            return;
        pushUndoSnapshot();
        n.curveAnchors.clear();
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::toggleSelectedFormantPreserve()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        if (n.locked)
            return;
        pushUndoSnapshot();
        n.formantPreserve = ! n.formantPreserve;
        refreshControls();
        scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::revertToOriginal()
    {
        cancelWorkers();
        pushUndoSnapshot();
        for (auto& n : draftNotes)
        {
            n.centerOffsetCents = 0.0f;
            n.driftCorrection = 0.0f;
            n.vibratoScale = 1.0f;
            n.locked = false;
            n.curveAnchors.clear();
            n.targetStartSec = -1.0;
            n.targetEndSec = -1.0;
            n.gainDb = 0.0f;
            n.formantPreserve = true;
            n.formantShiftSt = 0.0f;
            n.addedVibratoCents = 0.0f;
        }
        draftSibilanceTrimDb = 0.0f;
        draftBreathTrimDb = 0.0f;
        (void) studio.revertClipPitchTune (clipId);
        statusLabelText = "Reverted to original vocal take";
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::addLiveInsertToTrackChannel()
    {
        int ch = -1;
        if (resolveLinkedLiveEffect (&ch) != model::invalidId || ch < 0)
            return;
        studio.checkpoint();
        const auto fxId = studio.project().addEffect (ch, "mrAutoPitch");
        studio.changed();
        preferredLiveId = fxId;
        refreshControls();
        applyAuditionMode (auditionMode);
        repaint();
    }

    void VocalPitchEditorView::exportAudioToMidi (bool toFile, bool includeBend)
    {
        if (draftNotes.empty())
        {
            studio.setMessage ("Analyze the vocal clip before converting Audio to MIDI.");
            return;
        }
        if (! toFile)
        {
            (void) studio.exportPitchTuneToMidiPattern (clipId, draftNotes, includeBend);
            return;
        }
        juce::Component::SafePointer<VocalPitchEditorView> safe (this);
        midiFileChooser = std::make_unique<juce::FileChooser> (
            "Export Vocal Audio to MIDI",
            studio.recordingsFolder().getChildFile ("vocal_melody.mid"),
            "*.mid");
        midiFileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                      [safe, includeBend] (const juce::FileChooser& fc)
        {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f != juce::File())
                (void) safe->studio.exportPitchTuneToMidiFile (safe->clipId, safe->draftNotes, f.withFileExtension (".mid"), includeBend);
        });
    }

    void VocalPitchEditorView::applySuggestedKeyToSongInfo()
    {
        if (! suggestedKey.valid)
            return;
        const model::scale::SongKey sk {
            suggestedKey.tonic,
            suggestedKey.modeIndex == 1 ? model::scale::Mode::minor : model::scale::Mode::major
        };
        studio.setSongKey (sk);
        statusLabelText = "Applied " + juce::String::fromUTF8 (model::scale::songKeyName (sk).c_str()) + " to Song Info";
        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::triggerReturnToLive()
    {
        if (embeddedMode)
        {
            if (onRequestReturnToLive)
                onRequestReturnToLive (true);
            return;
        }
        const auto fxId = resolveLinkedLiveEffect();
        auto cb = onOpenLiveEffect;
        closeWindow();
        if (fxId != model::invalidId && cb)
            cb (fxId);
        else if (fxId == model::invalidId)
            studio.setMessage ("No Mr Vocal PitchTune Live insert on this channel yet.");
    }

    // =========================================================================
    // Rotary Knob Value Get/Set/Format/Commit
    // =========================================================================
    double VocalPitchEditorView::knobValueByIndex (int knobIdx) const noexcept
    {
        if (knobIdx == 6) return static_cast<double> (draftSibilanceTrimDb);
        if (knobIdx == 7) return static_cast<double> (draftBreathTrimDb);
        const auto* n = selectedNote();
        if (n == nullptr)
            return knobIdx >= 0 && knobIdx < 8 ? kKnobSpecs[static_cast<size_t> (knobIdx)].def : 0.0;
        switch (knobIdx)
        {
            case 0: return static_cast<double> (n->centerOffsetCents);
            case 1: return static_cast<double> (n->driftCorrection * 100.0f);
            case 2: return static_cast<double> (n->vibratoScale * 100.0f);
            case 3: return static_cast<double> (n->gainDb);
            case 4: return static_cast<double> (n->formantShiftSt);
            case 5: return static_cast<double> (n->addedVibratoCents);
            default: return 0.0;
        }
    }

    bool VocalPitchEditorView::setKnobValueByIndex (int knobIdx, double value, bool recordUndo, bool triggerRender)
    {
        if (knobIdx < 0 || knobIdx >= 8 || ! std::isfinite (value))
            return false;
        const auto& sp = kKnobSpecs[static_cast<size_t> (knobIdx)];
        const double clamped = std::clamp (std::round (value / sp.step) * sp.step, sp.lo, sp.hi);

        if (knobIdx >= 6)
        {
            if (recordUndo) pushUndoSnapshot();
            if (knobIdx == 6) draftSibilanceTrimDb = static_cast<float> (clamped);
            else              draftBreathTrimDb = static_cast<float> (clamped);
            refreshControls();
            if (triggerRender) scheduleRenderFromDraft();
            repaint();
            return true;
        }

        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return false;
        auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        if (n.locked)
            return false;
        if (recordUndo) pushUndoSnapshot();
        auto& target = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        switch (knobIdx)
        {
            case 0: target.centerOffsetCents = static_cast<float> (clamped); break;
            case 1: target.driftCorrection   = static_cast<float> (clamped / 100.0); break;
            case 2: target.vibratoScale      = static_cast<float> (clamped / 100.0); break;
            case 3: target.gainDb            = static_cast<float> (clamped); break;
            case 4: target.formantShiftSt    = static_cast<float> (clamped); break;
            case 5: target.addedVibratoCents = static_cast<float> (clamped); break;
            default: break;
        }
        refreshControls();
        if (triggerRender) scheduleRenderFromDraft();
        repaint();
        return true;
    }

    juce::String VocalPitchEditorView::formatKnobValue (int knobIdx, double value) const
    {
        if (knobIdx < 0 || knobIdx >= 8)
            return "--";
        const auto& sp = kKnobSpecs[static_cast<size_t> (knobIdx)];
        const double v = std::abs (value) < 0.04 ? 0.0 : value;
        juce::String prefix = (sp.bipolar && v > 0.0) ? "+" : "";
        juce::String numStr = juce::String (v, sp.decimals);
        if (std::string (sp.unit) == "%")
            return prefix + numStr + "%";
        return prefix + numStr + " " + sp.unit;
    }

    bool VocalPitchEditorView::commitKnobText (int knobIdx, const juce::String& text)
    {
        if (knobIdx < 0 || knobIdx >= 8)
            return false;
        const auto& sp = kKnobSpecs[static_cast<size_t> (knobIdx)];
        double parsed = sp.def;
        if (! parseNumericEntry (text, sp.lo, sp.hi, sp.step, parsed))
            return false;
        return setKnobValueByIndex (knobIdx, parsed, true, true);
    }

    void VocalPitchEditorView::setMoreOverlayOpen (bool open)
    {
        if (moreOverlay == nullptr)
            return;
        if (open)
            moreOverlay->rebuildRows();
        moreOverlay->setVisible (open);
        if (open)
        {
            moreOverlay->toFront (true);
            moreOverlay->grabKeyboardFocus();
        }
        repaint();
    }

    bool VocalPitchEditorView::isMoreOverlayOpen() const noexcept
    {
        return moreOverlay != nullptr && moreOverlay->isVisible();
    }

    bool VocalPitchEditorView::handleEscapeKey()
    {
        // 1) Active drag gesture cancels first
        if (dragMode != DragMode::none)
        {
            if (dragMode != DragMode::pan && dragNoteIdx >= 0 && dragNoteIdx < static_cast<int> (draftNotes.size()))
                draftNotes[static_cast<size_t> (dragNoteIdx)] = dragOrigNote;
            if (dragMode == DragMode::pan)
                viewStartSec = dragOrigViewStart;
            dragMode = DragMode::none;
            dragNoteIdx = -1;
            dragMoved = false;
            refreshControls();
            repaint();
            return true;
        }
        // 2) Active inline knob text editor dismisses next
        for (auto& k : knobs)
            if (k != nullptr && k->isEditingText())
            {
                k->dismissEditor();
                return true;
            }
        // 3) Owner-contained overlays dismiss next
        if (isMoreOverlayOpen())
        {
            setMoreOverlayOpen (false);
            return true;
        }
        if (controlsOverlay != nullptr && controlsOverlay->isVisible())
        {
            controlsOverlay->setVisible (false);
            return true;
        }
        // 4) Otherwise return to Live
        triggerReturnToLive();
        return true;
    }

    void VocalPitchEditorView::focusPitchSheet()
    {
        grabKeyboardFocus();
    }

    void VocalPitchEditorView::refreshControls()
    {
        for (int i = 0; i < 6; ++i)
            toolBtns[static_cast<size_t> (i)]->setActiveState (static_cast<int> (activeTool) == i);

        fitBtn->setActiveState (! detailZoomActive);
        detailBtn->setActiveState (detailZoomActive);

        const auto* sel = selectedNote();
        const bool hasSel = (sel != nullptr);
        const bool unlocked = (sel != nullptr && ! sel->locked);

        snapBtn->setActionEnabled (unlocked || (! hasSel && ! draftNotes.empty()));
        joinBtn->setActionEnabled (unlocked && selectedNoteIdx + 1 < static_cast<int> (draftNotes.size())
                                   && ! draftNotes[static_cast<size_t> (selectedNoteIdx + 1)].locked);
        protectBtn->setActionEnabled (hasSel);
        protectBtn->setActiveState (hasSel && sel->locked);
        resetBtn->setActionEnabled (unlocked);

        for (int i = 0; i < 3; ++i)
            auditionBtns[static_cast<size_t> (i)]->setActiveState (static_cast<int> (auditionMode) == i);

        for (int i = 0; i < 6; ++i)
            knobs[static_cast<size_t> (i)]->setDisplayValue (knobValueByIndex (i), unlocked);
        knobs[6]->setDisplayValue (draftSibilanceTrimDb, true);
        knobs[7]->setDisplayValue (draftBreathTrimDb, true);

        if (standaloneUndoBtn != nullptr) standaloneUndoBtn->setActionEnabled (canUndoDraft());
        if (standaloneRedoBtn != nullptr) standaloneRedoBtn->setActionEnabled (canRedoDraft());
    }

    // =========================================================================
    // Resized & Layout
    // =========================================================================
    void VocalPitchEditorView::resized()
    {
        const float s = layoutScale();
        auto place = [&] (ActionHitButton& b, float x, float y, float w, float h)
        {
            b.setFontScale (s);
            b.setBounds (logicalToLocal (x, y, w, h).toNearestInt());
        };

        // Tools row (y = 69..127)
        place (*liveBackBtn, 23.0f, 80.0f, 71.0f, 34.0f);
        float tx = 226.0f;
        for (int i = 0; i < 6; ++i)
        {
            place (*toolBtns[static_cast<size_t> (i)], tx, 81.0f, kToolWidths[static_cast<size_t> (i)], 32.0f);
            tx += kToolWidths[static_cast<size_t> (i)] + 4.0f;
        }
        place (*fitBtn,     610.0f, 81.0f, 60.0f, 32.0f);
        place (*detailBtn,  675.0f, 81.0f, 66.0f, 32.0f);
        place (*zoomOutBtn, 746.0f, 81.0f, 34.0f, 32.0f);
        place (*zoomInBtn,  784.0f, 81.0f, 34.0f, 32.0f);
        place (*analyzeBtn, 837.0f, 81.0f, 98.0f, 32.0f);

        // Selection strip (y = 443..489)
        place (*snapBtn,    184.0f, 452.0f, 66.0f, 28.0f);
        place (*joinBtn,    255.0f, 452.0f, 50.0f, 28.0f);
        place (*protectBtn, 310.0f, 452.0f, 72.0f, 28.0f);
        place (*resetBtn,   387.0f, 452.0f, 62.0f, 28.0f);
        place (*moreBtn,    454.0f, 452.0f, 64.0f, 28.0f);

        float mx = 546.0f;
        for (int i = 0; i < 3; ++i)
        {
            place (*auditionBtns[static_cast<size_t> (i)], mx, 452.0f, kAuditionWidths[static_cast<size_t> (i)], 28.0f);
            mx += kAuditionWidths[static_cast<size_t> (i)] + 4.0f;
        }
        place (*playBtn, 826.0f, 452.0f, 109.0f, 28.0f);

        // 8 Rotary knobs (y = 499..629)
        for (int i = 0; i < 8; ++i)
        {
            const float cx = 24.0f + (static_cast<float> (i) + 0.5f) * (912.0f / 8.0f);
            knobs[static_cast<size_t> (i)]->setScale (s);
            knobs[static_cast<size_t> (i)]->setBounds (logicalToLocal (cx - 52.0f, 503.0f, 104.0f, 122.0f).toNearestInt());
        }

        if (! embeddedMode)
        {
            if (standaloneControlsBtn != nullptr) place (*standaloneControlsBtn, 12.0f, 648.0f, 118.0f, 25.0f);
            if (standaloneUndoBtn != nullptr)     place (*standaloneUndoBtn,    556.0f, 648.0f,  46.0f, 25.0f);
            if (standaloneRedoBtn != nullptr)     place (*standaloneRedoBtn,    606.0f, 648.0f,  46.0f, 25.0f);
            if (controlsOverlay != nullptr)       controlsOverlay->setBounds (getLocalBounds());
        }

        if (moreOverlay != nullptr)
            moreOverlay->setBounds (getLocalBounds());
    }

    // =========================================================================
    // Pitch Evaluation & Organic Envelope Rendering
    // =========================================================================
    float VocalPitchEditorView::evaluateEditedMidiAt (const model::PitchTuneNote& n, double sourceSec, float rawMidi) const noexcept
    {
        if (n.locked)
            return rawMidi;

        if (! n.curveAnchors.empty())
        {
            // Piecewise-linear interpolation across curve anchors inside the note
            if (sourceSec <= n.curveAnchors.front().first)
                return n.curveAnchors.front().second;
            if (sourceSec >= n.curveAnchors.back().first)
                return n.curveAnchors.back().second;
            for (size_t k = 1; k < n.curveAnchors.size(); ++k)
            {
                if (sourceSec <= n.curveAnchors[k].first)
                {
                    const double t0 = n.curveAnchors[k - 1].first;
                    const double t1 = n.curveAnchors[k].first;
                    const double u = (sourceSec - t0) / std::max (1.0e-5, t1 - t0);
                    return static_cast<float> (n.curveAnchors[k - 1].second + u * (n.curveAnchors[k].second - n.curveAnchors[k - 1].second));
                }
            }
        }

        const double dur = std::max (0.02, n.endSec - n.startSec);
        const double u = std::clamp ((sourceSec - n.startSec) / dur, 0.0, 1.0);
        const float dev = rawMidi - n.origMidiCenter;
        // Blend between flattened slow drift and preserved/scaled vibrato
        const float modDev = dev * (1.0f - 0.55f * n.driftCorrection) * n.vibratoScale;
        const float addVib = n.addedVibratoCents * 0.01f
                             * static_cast<float> (std::sin (2.0 * std::numbers::pi * static_cast<double> (n.addedVibratoHz) * (u * dur)));
        return n.origMidiCenter + n.centerOffsetCents * 0.01f + modDev + addVib;
    }

    void VocalPitchEditorView::drawPitchSheet (juce::Graphics& g, float s) const
    {
        const auto& gt = activeTransform();
        const auto ctx = resolveKeyContext();
        const bool isDetail = detailZoomActive;

        // 1) Clean light neutral pitch sheet background
        g.setColour (sheetWhiteLane());
        g.fillRoundedRectangle (gt.sheet, std::clamp (4.0f * s, 2.0f, 6.0f));

        // 2) Alternating off-white semitone lanes + slim left pitch ruler (zero neon lane highlights)
        for (int row = 0; row < gt.numRows; ++row)
        {
            const int midi = gt.hiMidi - row;
            const float y = gt.plot.getY() + static_cast<float> (row) * gt.rowH;
            const bool black = isBlackPitchClass (midi % 12);

            g.setColour (black ? sheetBlackLane() : sheetWhiteLane());
            g.fillRect (gt.plot.getX(), y, gt.plot.getWidth(), gt.rowH + 0.35f);

            g.setColour (black ? sheetRulerBlack() : sheetRulerWhite());
            g.fillRect (gt.piano.getX(), y, gt.piano.getWidth(), gt.rowH + 0.35f);

            // Pitch ruler note label
            const int skip = gt.rowH >= 11.5f * s ? 1 : std::max (1, static_cast<int> (std::ceil (11.5f * s / std::max (1.0f, gt.rowH))));
            if (skip == 1 || ((midi % skip) == 0))
            {
                g.setColour (sheetInk());
                g.setFont (font (std::clamp (std::min (11.0f * s, gt.rowH * 0.72f), 7.0f, 15.0f), Weight::semibold));
                g.drawFittedText (spellPitch (static_cast<float> (midi), ctx.spellingKey, true),
                                  juce::Rectangle<int> (juce::roundToInt (gt.piano.getX()), juce::roundToInt (y),
                                                        juce::roundToInt (gt.piano.getWidth()), std::max (1, juce::roundToInt (gt.rowH))),
                                  juce::Justification::centred, 1, 0.75f);
            }

            if ((midi % 12) == 0)
            {
                g.setColour (sheetOctaveLine());
                g.drawHorizontalLine (juce::roundToInt (y + gt.rowH), gt.sheet.getX(), gt.sheet.getRight());
            }
        }

        // 3) Top time ruler bar + sparse human-readable vertical grid ticks (>= 65 logical px apart)
        g.setColour (sheetRulerWhite());
        g.fillRect (gt.ruler);

        const double step = chooseSparseTimeStep (gt.spanSec, 888.0f);
        const double firstTick = std::ceil (gt.startSec / step) * step;
        const double endSec = gt.startSec + gt.spanSec;
        g.setFont (font (std::clamp (10.5f * s, 7.5f, 15.0f), Weight::semibold));
        for (double t = firstTick; t < endSec - 1.0e-5; t += step)
        {
            const float x = gt.secToX (t);
            if (x < gt.plot.getX() - 0.5f || x > gt.plot.getRight() + 0.5f)
                continue;
            g.setColour (sheetGridLine());
            g.drawVerticalLine (juce::roundToInt (x), gt.ruler.getY() + 1.0f, gt.sheet.getBottom());
            if (x < gt.plot.getRight() - 42.0f * s)
            {
                g.setColour (sheetInk());
                g.drawText (formatTimeAxisLabel (t),
                            juce::Rectangle<float> (x + 4.0f * s, gt.ruler.getY(), 58.0f * s, gt.ruler.getHeight()),
                            juce::Justification::centredLeft, false);
            }
        }

        // Ruler border lines
        g.setColour (sheetOctaveLine());
        g.drawVerticalLine (juce::roundToInt (gt.plot.getX()), gt.sheet.getY(), gt.sheet.getBottom());
        g.drawHorizontalLine (juce::roundToInt (gt.plot.getY()), gt.sheet.getX(), gt.sheet.getRight());

        // 4) Clipped plot: organic voiced note envelopes, contours, original ghost, and playhead
        g.saveState();
        g.reduceClipRegion (gt.plot.toNearestInt());

        auto sampleFrameAt = [this] (double srcSec, float fallbackMidi, float fallbackRmsDb, float& outMidi, float& outNormAmp)
        {
            outMidi = fallbackMidi;
            float rmsDb = fallbackRmsDb;
            if (! analysis.frames.empty())
            {
                const auto it = std::lower_bound (analysis.frames.begin(), analysis.frames.end(), srcSec,
                                                  [] (const dsp::VocalPitchFrame& f, double t) { return f.timeSec < t; });
                const dsp::VocalPitchFrame* best = nullptr;
                if (it != analysis.frames.end() && it->voiced && it->midi > 0.0f && std::abs (it->timeSec - srcSec) < 0.03)
                    best = &(*it);
                else if (it != analysis.frames.begin())
                {
                    const auto prev = std::prev (it);
                    if (prev->voiced && prev->midi > 0.0f && std::abs (prev->timeSec - srcSec) < 0.03)
                        best = &(*prev);
                }
                if (best != nullptr)
                {
                    outMidi = best->midi;
                    rmsDb = best->rmsDb;
                }
            }
            // Smooth visual envelope amplitude 0.20..1.0 from RMS dBFS
            outNormAmp = std::clamp ((rmsDb + 46.0f) / 36.0f, 0.22f, 1.0f);
        };

        bool hasPrevNote = false;
        double prevNoteEnd = 0.0;
        juce::Point<float> prevTraceEnd;

        for (int i = 0; i < static_cast<int> (draftNotes.size()); ++i)
        {
            const auto& n = draftNotes[static_cast<size_t> (i)];
            const double eStart = effStartOf (n);
            const double eEnd = effEndOf (n);
            if (eEnd < gt.startSec || eStart > endSec)
                continue;

            const float x0 = gt.secToX (eStart);
            const float x1 = std::max (x0 + 6.0f * s, gt.secToX (eEnd));
            const float w = x1 - x0;
            const bool sel = (i == selectedNoteIdx);

            const int samples = std::clamp (static_cast<int> (std::ceil (w / std::max (1.5f, 2.0f * s))), 12, 240);
            std::vector<juce::Point<float>> upper (static_cast<size_t> (samples + 1));
            std::vector<juce::Point<float>> lower (static_cast<size_t> (samples + 1));
            std::vector<juce::Point<float>> editedPts (static_cast<size_t> (samples + 1));
            std::vector<juce::Point<float>> origPts (static_cast<size_t> (samples + 1));

            const float yCenter = gt.midiToY (n.origMidiCenter + n.centerOffsetCents * 0.01f);
            float minEnvY = yCenter;
            float maxEnvY = yCenter;

            for (int k = 0; k <= samples; ++k)
            {
                const double u = static_cast<double> (k) / static_cast<double> (samples);
                const double srcSec = n.startSec + (n.endSec - n.startSec) * u;
                const float px = x0 + static_cast<float> (u) * w;

                float rawM = n.origMidiCenter;
                float normAmp = 0.65f;
                sampleFrameAt (srcSec, n.origMidiCenter, n.rmsDb, rawM, normAmp);

                const float editedM = evaluateEditedMidiAt (n, srcSec, rawM);
                const float yEdit = gt.midiToY (editedM);
                const float yOrig = gt.midiToY (rawM);

                // Smooth organic envelope thickness modulated by local amplitude and tapered ends
                const float taper = static_cast<float> (std::pow (std::max (0.0, std::sin (std::numbers::pi * u)), 0.22));
                const float ripple = 1.0f + 0.14f * std::sin (static_cast<float> (u) * 14.0f + n.origMidiCenter);
                const float halfH = (0.10f + normAmp * (isDetail ? 0.68f : 0.44f)) * taper * ripple * gt.rowH;
                const float envCy = 0.65f * yCenter + 0.35f * yEdit;

                upper[static_cast<size_t> (k)] = { px, envCy - halfH };
                lower[static_cast<size_t> (k)] = { px, envCy + halfH };
                editedPts[static_cast<size_t> (k)] = { px, yEdit };
                origPts[static_cast<size_t> (k)] = { px, yOrig };
                minEnvY = std::min (minEnvY, envCy - halfH);
                maxEnvY = std::max (maxEnvY, envCy + halfH);
            }

            // Connect voiced trace between immediately adjacent notes only (< 90 ms gap)
            if (hasPrevNote && (eStart - prevNoteEnd) >= -0.01 && (eStart - prevNoteEnd) < 0.09)
            {
                g.setColour (sheetRedTrace());
                g.drawLine (prevTraceEnd.x, prevTraceEnd.y, editedPts.front().x, editedPts.front().y, std::max (0.9f, 1.15f * s));
            }
            hasPrevNote = true;
            prevNoteEnd = eEnd;
            prevTraceEnd = editedPts.back();

            // Build organic note envelope polygon
            juce::Path blobPath;
            blobPath.startNewSubPath (upper.front());
            for (size_t k = 1; k < upper.size(); ++k)
                blobPath.lineTo (upper[k]);
            for (int k = static_cast<int> (lower.size()) - 1; k >= 0; --k)
                blobPath.lineTo (lower[static_cast<size_t> (k)]);
            blobPath.closeSubPath();

            const float bodyAlpha = (isDetail || sel) ? 0.96f : 0.44f;
            juce::ColourGradient grad (sel ? sheetSelEdge() : sheetBlobEdge(), x0, minEnvY,
                                       sel ? sheetSelEdge() : sheetBlobEdge(), x0, std::max (minEnvY + 2.0f, maxEnvY), false);
            grad.addColour (0.20, sel ? sheetSelMid() : sheetBlobMid());
            grad.addColour (0.50, sel ? sheetSelCore() : sheetBlobCore());
            grad.addColour (0.80, sel ? sheetSelMid() : sheetBlobMid());
            grad.multiplyOpacity (bodyAlpha);
            g.setGradientFill (grad);
            g.fillPath (blobPath);

            g.setColour ((sel ? sheetSelEdge() : sheetBlobEdge()).withAlpha (isDetail || sel ? 0.92f : 0.58f));
            g.strokePath (blobPath, juce::PathStrokeType (std::max (0.7f, (isDetail ? 1.15f : 0.75f) * s)));

            // Dashed original pitch ghost when pitch/drift/vibrato/curve was modified
            const bool pitchModified = std::abs (n.centerOffsetCents) > 0.5f
                                       || n.driftCorrection > 0.01f
                                       || std::abs (n.vibratoScale - 1.0f) > 0.01f
                                       || ! n.curveAnchors.empty();
            if (pitchModified)
            {
                juce::Path origPath;
                origPath.startNewSubPath (origPts.front());
                for (size_t k = 1; k < origPts.size(); ++k)
                    origPath.lineTo (origPts[k]);
                juce::Path dashed;
                const float dashLens[2] { 3.5f * s, 3.0f * s };
                juce::PathStrokeType (std::max (0.9f, 1.15f * s)).createDashedStroke (dashed, origPath, dashLens, 2);
                g.setColour (sheetGhostTrace());
                g.fillPath (dashed);
            }

            // Fine edited fundamental pitch contour
            juce::Path tracePath;
            tracePath.startNewSubPath (editedPts.front());
            for (size_t k = 1; k < editedPts.size(); ++k)
                tracePath.lineTo (editedPts[k]);
            g.setColour (sel ? sheetSelEdge().darker (0.25f) : sheetRedTrace());
            g.strokePath (tracePath, juce::PathStrokeType (std::max (1.0f, (isDetail ? 1.9f : 1.35f) * s),
                                                           juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Fine gold edited contour & edge timing handles on selected Detail note
            if (sel && isDetail)
            {
                g.setColour (sheetSelGold());
                g.strokePath (tracePath, juce::PathStrokeType (std::max (0.9f, 1.15f * s),
                                                               juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                if (! n.locked && w >= 20.0f * s)
                {
                    for (float hx : { x0, x1 })
                    {
                        const juce::Rectangle<float> hRect (hx - 2.2f * s, yCenter - 5.5f * s, 4.4f * s, 11.0f * s);
                        g.setColour (sheetWhiteLane());
                        g.fillRoundedRectangle (hRect, 2.0f * s);
                        g.setColour (sheetSelEdge());
                        g.drawRoundedRectangle (hRect, 2.0f * s, std::max (0.9f, 1.1f * s));
                    }
                }
            }

            // Protected note lock marker
            if (n.locked)
            {
                const juce::Rectangle<float> lockBadge (x0 + 2.0f * s, yCenter - 4.0f * s, 8.0f * s, 8.0f * s);
                g.setColour (colour::band3.darker (0.25f));
                g.fillRoundedRectangle (lockBadge, 2.0f * s);
                g.setColour (sheetWhiteLane());
                g.drawRoundedRectangle (lockBadge, 2.0f * s, 1.0f);
            }
        }

        // Playhead line + triangle marker
        if (const auto* clip = findClip())
        {
            const double songSec = studio.project().secondsAt (studio.playhead());
            const double clipStartSec = studio.project().secondsAt (clip->startBeat);
            const double fileSec = clip->audioOffsetSeconds + (songSec - clipStartSec);
            const float px = gt.secToX (fileSec);
            if (px >= gt.plot.getX() && px <= gt.plot.getRight())
            {
                g.setColour (sheetPlayhead());
                g.drawLine (px, gt.plot.getY(), px, gt.plot.getBottom(), std::max (1.2f, 1.5f * s));
                juce::Path tri;
                tri.startNewSubPath (px - 5.0f * s, gt.plot.getY());
                tri.lineTo (px + 5.0f * s, gt.plot.getY());
                tri.lineTo (px, gt.plot.getY() + 7.0f * s);
                tri.closeSubPath();
                g.fillPath (tri);
            }
        }
        g.restoreState();

        // Crisp outer sheet frame
        g.setColour (cHair());
        g.drawRoundedRectangle (gt.sheet, std::clamp (4.0f * s, 2.0f, 6.0f), 1.0f);
    }

    void VocalPitchEditorView::drawStandaloneChrome (juce::Graphics& g, float s) const
    {
        // Header (0, 0, 960 x 58)
        const auto hdr = logicalToLocal (0.0f, 0.0f, 960.0f, 58.0f);
        g.setColour (cCard());
        g.fillRect (hdr);
        g.setColour (cHair());
        g.drawHorizontalLine (juce::roundToInt (hdr.getBottom()), hdr.getX(), hdr.getRight());

        // Identity badge
        const auto badge = logicalToLocal (14.0f, 11.0f, 37.0f, 37.0f);
        g.setColour (cCard().interpolatedWith (colour::accent, 0.14f));
        g.fillRoundedRectangle (badge, 8.0f * s);
        g.setColour (cCard().interpolatedWith (colour::accent, 0.36f));
        g.drawRoundedRectangle (badge, 8.0f * s, 1.0f);
        tabler::draw (g, tabler::Icon::waveform, badge.reduced (7.0f * s), colour::accent, 1.8f);

        g.setColour (colour::text);
        g.setFont (font (std::clamp (18.5f * s, 11.0f, 26.0f), Weight::semibold));
        g.drawFittedText ("Mr Vocal PitchTune", logicalToLocal (61.0f, 8.0f, 240.0f, 24.0f).toNearestInt(), juce::Justification::centredLeft, 1);
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.0f * s, 8.0f, 16.0f)));
        const auto ctx = resolveKeyContext();
        g.drawFittedText ("Note Editor " + utf8Middot() + " " + ctx.badgeText,
                          logicalToLocal (61.0f, 32.0f, 320.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft, 1);

        // Status readout on right of standalone header
        g.setColour (colour::textDim);
        g.setFont (monoFont (std::clamp (11.0f * s, 8.0f, 15.0f)));
        g.drawFittedText (statusLabelText, logicalToLocal (620.0f, 16.0f, 324.0f, 24.0f).toNearestInt(), juce::Justification::centredRight, 1);

        // Footer bar (y = 639..680)
        const auto ftr = logicalToLocal (12.0f, 639.0f, 936.0f, 41.0f);
        g.setColour (cHair());
        g.drawHorizontalLine (juce::roundToInt (ftr.getY()), ftr.getX(), ftr.getRight());

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.5f * s, 8.0f, 16.0f), Weight::medium));
        g.drawFittedText (currentLook().name, logicalToLocal (390.0f, 648.0f, 160.0f, 24.0f).toNearestInt(), juce::Justification::centredLeft, 1);

        const auto statusPill = logicalToLocal (662.0f, 646.0f, 144.0f, 28.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (statusPill, 5.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (statusPill, 5.0f * s, 1.0f);
        g.setColour (cAqua());
        g.setFont (font (std::clamp (12.0f * s, 8.0f, 16.0f), Weight::semibold));
        g.drawFittedText ("Note Editor", statusPill.toNearestInt(), juce::Justification::centred, 1);
    }

    void VocalPitchEditorView::paint (juce::Graphics& g)
    {
        g.fillAll (cChassis());
        const float s = layoutScale();

        if (! embeddedMode)
            drawStandaloneChrome (g, s);

        // Tools card (12, 69, 936 x 58)
        const auto toolsCard = logicalToLocal (12.0f, 69.0f, 936.0f, 58.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (toolsCard, std::clamp (10.0f * s, 4.0f, 14.0f));
        g.setColour (cHair());
        g.drawRoundedRectangle (toolsCard, std::clamp (10.0f * s, 4.0f, 14.0f), 1.0f);

        g.setColour (colour::text);
        g.setFont (font (std::clamp (16.0f * s, 10.0f, 22.0f), Weight::semibold));
        g.drawFittedText ("Note Editor", logicalToLocal (105.0f, 80.0f, 104.0f, 34.0f).toNearestInt(), juce::Justification::centredLeft, 1);

        const auto sep = logicalToLocal (215.0f, 83.0f, 1.0f, 28.0f);
        g.setColour (cHair());
        g.drawVerticalLine (juce::roundToInt (sep.getX()), sep.getY(), sep.getBottom());

        // Light neutral pitch sheet (16, 127, 928 x 316)
        drawPitchSheet (g, s);

        // Selection strip (14, 443, 932 x 46)
        const auto selCard = logicalToLocal (14.0f, 443.0f, 932.0f, 46.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (selCard, std::clamp (6.0f * s, 3.0f, 9.0f));
        g.setColour (cHair());
        g.drawRoundedRectangle (selCard, std::clamp (6.0f * s, 3.0f, 9.0f), 1.0f);

        const auto ctx = resolveKeyContext();
        juce::String selSummary = "No selection";
        if (const auto* n = selectedNote())
        {
            const float editedMidi = n->origMidiCenter + n->centerOffsetCents * 0.01f;
            selSummary = spellPitch (editedMidi, ctx.spellingKey, true)
                         + "  " + utf8Middot() + "  "
                         + juce::String (effStartOf (*n), 2) + " " + utf8EnDash() + " " + juce::String (effEndOf (*n), 2) + " s";
        }
        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.3f * s, 8.0f, 17.0f), Weight::semibold));
        g.drawFittedText (selSummary, logicalToLocal (24.0f, 450.0f, 154.0f, 32.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);

        // Knobs deck card (12, 499, 936 x 130)
        const auto knobsCard = logicalToLocal (12.0f, 499.0f, 936.0f, 130.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (knobsCard, std::clamp (10.0f * s, 4.0f, 14.0f));
        g.setColour (cHair());
        g.drawRoundedRectangle (knobsCard, std::clamp (10.0f * s, 4.0f, 14.0f), 1.0f);

        // Hairline divider separating 6 Note knobs from 2 Clip-global trims
        const float trimDivX = 24.0f + 6.0f * (912.0f / 8.0f);
        const auto divRect = logicalToLocal (trimDivX, 511.0f, 1.0f, 106.0f);
        g.setColour (cHair());
        g.drawVerticalLine (juce::roundToInt (divRect.getX()), divRect.getY(), divRect.getBottom());
    }

    // =========================================================================
    // Pointer Hit Testing & Direct Manipulation (Frozen Transform During Drag)
    // =========================================================================
    int VocalPitchEditorView::hitTestNote (juce::Point<float> pos, DragMode* edgeOut) const noexcept
    {
        const auto& gt = activeTransform();
        if (! gt.plot.contains (pos))
        {
            if (edgeOut != nullptr) *edgeOut = DragMode::none;
            return -1;
        }
        const float tolY = std::max (9.0f, gt.rowH * 1.35f);
        int bestIdx = -1;
        float bestDist = tolY + 1.0f;
        for (int i = 0; i < static_cast<int> (draftNotes.size()); ++i)
        {
            const auto& n = draftNotes[static_cast<size_t> (i)];
            const float x0 = gt.secToX (effStartOf (n));
            const float x1 = std::max (x0 + 8.0f, gt.secToX (effEndOf (n)));
            if (pos.x < x0 - 3.0f || pos.x > x1 + 3.0f)
                continue;
            const float yc = gt.midiToY (n.origMidiCenter + n.centerOffsetCents * 0.01f);
            const float dy = std::abs (pos.y - yc);
            if (dy < bestDist)
            {
                bestDist = dy;
                bestIdx = i;
            }
        }
        if (bestIdx >= 0 && edgeOut != nullptr)
        {
            const auto& n = draftNotes[static_cast<size_t> (bestIdx)];
            const float x0 = gt.secToX (effStartOf (n));
            const float x1 = std::max (x0 + 8.0f, gt.secToX (effEndOf (n)));
            const float edgeZone = std::min (9.0f, (x1 - x0) * 0.23f);
            if (pos.x <= x0 + edgeZone)      *edgeOut = DragMode::leftEdge;
            else if (pos.x >= x1 - edgeZone) *edgeOut = DragMode::rightEdge;
            else                             *edgeOut = DragMode::pitch;
        }
        else if (edgeOut != nullptr)
        {
            *edgeOut = DragMode::none;
        }
        return bestIdx;
    }

    void VocalPitchEditorView::seekPlayheadToFileSec (double fileSec)
    {
        const auto* clip = findClip();
        if (clip == nullptr)
            return;
        const double clipStartSec = studio.project().secondsAt (clip->startBeat);
        const double targetSongSec = std::max (0.0, clipStartSec + (fileSec - clip->audioOffsetSeconds));
        const double targetBeat = studio.project().beatAt (targetSongSec);
        studio.setPlayhead (targetBeat);
        repaint();
    }

    void VocalPitchEditorView::mouseMove (const juce::MouseEvent& e)
    {
        const auto& gt = activeTransform();
        if (! gt.sheet.contains (e.position))
        {
            setMouseCursor (juce::MouseCursor::NormalCursor);
            return;
        }
        if (activeTool == Tool::hand)
        {
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            return;
        }
        if (activeTool == Tool::curve || activeTool == Tool::split)
        {
            setMouseCursor (juce::MouseCursor::CrosshairCursor);
            return;
        }
        if (activeTool == Tool::pitch)
        {
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            return;
        }
        if (activeTool == Tool::time)
        {
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            return;
        }
        DragMode edge = DragMode::none;
        const int hit = hitTestNote (e.position, &edge);
        if (hit >= 0 && ! draftNotes[static_cast<size_t> (hit)].locked && detailZoomActive
            && (edge == DragMode::leftEdge || edge == DragMode::rightEdge))
        {
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            return;
        }
        setMouseCursor (hit >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void VocalPitchEditorView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const auto& gt = computeGridTransform();
        if (! gt.sheet.contains (e.position))
            return;

        if (e.mods.isPopupMenu())
        {
            const int hit = hitTestNote (e.position, nullptr);
            if (hit >= 0)
                selectNote (hit);
            setMoreOverlayOpen (true);
            return;
        }

        if (activeTool == Tool::hand)
        {
            dragMode = DragMode::pan;
            dragStartPos = e.position;
            dragStartSec = gt.xToSec (e.position.x);
            dragOrigViewStart = viewStartSec;
            dragMoved = false;
            return;
        }

        if (gt.ruler.contains (e.position))
        {
            seekPlayheadToFileSec (gt.xToSec (e.position.x));
            return;
        }

        DragMode edge = DragMode::none;
        const int hit = hitTestNote (e.position, &edge);
        if (hit < 0)
        {
            seekPlayheadToFileSec (gt.xToSec (e.position.x));
            return;
        }

        selectedNoteIdx = hit;
        refreshControls();
        auto& n = draftNotes[static_cast<size_t> (hit)];
        if (n.locked)
        {
            studio.setMessage ("This note is protected. Click Protect to unlock it.");
            repaint();
            return;
        }

        if (activeTool == Tool::split)
        {
            (void) splitNoteAt (hit, gt.xToSec (e.position.x));
            return;
        }

        // Freeze projection transform for the entire drag gesture so extreme pitch drags never shift the canvas
        frozenTransform = gt;
        dragNoteIdx = hit;
        dragStartPos = e.position;
        dragStartSec = frozenTransform.xToSec (e.position.x);
        dragOrigNote = n;
        dragMoved = false;
        dragHasLastCurvePt = false;

        if (activeTool == Tool::curve)
        {
            dragMode = DragMode::curve;
            pushUndoSnapshot();
            dragMoved = true;
            mouseDrag (e);
        }
        else if (activeTool == Tool::time)
        {
            if (edge == DragMode::leftEdge)       dragMode = DragMode::leftEdge;
            else if (edge == DragMode::rightEdge) dragMode = DragMode::rightEdge;
            else                                  dragMode = DragMode::moveTime;
        }
        else if (activeTool == Tool::select && detailZoomActive && (edge == DragMode::leftEdge || edge == DragMode::rightEdge))
        {
            dragMode = edge;
        }
        else
        {
            dragMode = DragMode::pitch;
        }
        repaint();
    }

    void VocalPitchEditorView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragMode == DragMode::none)
            return;

        if (dragMode == DragMode::pan)
        {
            const auto gt = computeGridTransform();
            const double dur = std::max (0.5, clipDurationSec());
            const double dxSec = static_cast<double> (e.position.x - dragStartPos.x)
                                 / static_cast<double> (std::max (1.0f, gt.plot.getWidth())) * viewSpanSec;
            viewStartSec = std::clamp (dragOrigViewStart - dxSec, 0.0, std::max (0.0, dur - viewSpanSec));
            dragMoved = true;
            repaint();
            return;
        }

        if (dragNoteIdx < 0 || dragNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        auto& n = draftNotes[static_cast<size_t> (dragNoteIdx)];
        if (n.locked)
            return;

        if (! dragMoved && dragMode != DragMode::curve)
        {
            if (e.position.getDistanceFrom (dragStartPos) < 2.0f)
                return;
            pushUndoSnapshot();
            dragMoved = true;
        }

        const auto& gt = frozenTransform;
        const double prevEnd = dragNoteIdx > 0 ? (effEndOf (draftNotes[static_cast<size_t> (dragNoteIdx - 1)]) + 0.005) : 0.0;
        const double nextStart = (dragNoteIdx + 1 < static_cast<int> (draftNotes.size()))
                                     ? (effStartOf (draftNotes[static_cast<size_t> (dragNoteIdx + 1)]) - 0.005)
                                     : std::max (effEndOf (dragOrigNote), clipDurationSec());

        if (dragMode == DragMode::pitch)
        {
            const float dy = dragStartPos.y - e.position.y;
            const float scaleMult = e.mods.isShiftDown() ? 0.1f : 1.0f;
            float cents = dragOrigNote.centerOffsetCents + (dy / std::max (2.0f, gt.rowH)) * 100.0f * scaleMult;
            if (e.mods.isAltDown())
                cents = std::round (cents / 100.0f) * 100.0f;
            n.centerOffsetCents = std::clamp (std::round (cents), -1200.0f, 1200.0f);
        }
        else if (dragMode == DragMode::leftEdge)
        {
            const double dt = gt.xToSec (e.position.x) - dragStartSec;
            const double origStart = effStartOf (dragOrigNote);
            const double curEnd = effEndOf (n);
            n.targetStartSec = std::clamp (origStart + dt, prevEnd, std::max (prevEnd, curEnd - 0.035));
        }
        else if (dragMode == DragMode::rightEdge)
        {
            const double dt = gt.xToSec (e.position.x) - dragStartSec;
            const double origEnd = effEndOf (dragOrigNote);
            const double curStart = effStartOf (n);
            n.targetEndSec = std::clamp (origEnd + dt, curStart + 0.035, std::max (curStart + 0.035, nextStart));
        }
        else if (dragMode == DragMode::moveTime)
        {
            const double dt = gt.xToSec (e.position.x) - dragStartSec;
            const double origStart = effStartOf (dragOrigNote);
            const double origEnd = effEndOf (dragOrigNote);
            const double clampedDt = std::clamp (dt, prevEnd - origStart, nextStart - origEnd);
            n.targetStartSec = origStart + clampedDt;
            n.targetEndSec = origEnd + clampedDt;
        }
        else if (dragMode == DragMode::curve)
        {
            const double eStart = effStartOf (n);
            const double eEnd = effEndOf (n);
            const double effT = std::clamp (gt.xToSec (e.position.x), eStart, eEnd);
            const double frac = (effT - eStart) / std::max (1.0e-5, eEnd - eStart);
            const double srcT = n.startSec + (n.endSec - n.startSec) * frac;
            const float targetMidi = std::clamp (gt.yToMidi (e.position.y), 24.0f, 108.0f);

            auto upsertAnchor = [&] (double tVal, float mVal)
            {
                for (auto& pt : n.curveAnchors)
                {
                    if (std::abs (pt.first - tVal) < 0.012)
                    {
                        pt.second = mVal;
                        return;
                    }
                }
                n.curveAnchors.emplace_back (tVal, mVal);
            };

            // Interpolate intermediate points across fast pointer movement so drawn curves have no gaps
            if (dragHasLastCurvePt && std::abs (srcT - dragLastCurveTime) > 0.015)
            {
                const int steps = std::clamp (static_cast<int> (std::ceil (std::abs (srcT - dragLastCurveTime) / 0.012)), 2, 48);
                for (int sIdx = 1; sIdx < steps; ++sIdx)
                {
                    const double a = static_cast<double> (sIdx) / static_cast<double> (steps);
                    upsertAnchor (dragLastCurveTime + (srcT - dragLastCurveTime) * a,
                                  dragLastCurveMidi + (targetMidi - dragLastCurveMidi) * static_cast<float> (a));
                }
            }
            upsertAnchor (srcT, targetMidi);
            std::sort (n.curveAnchors.begin(), n.curveAnchors.end(),
                       [] (const auto& p1, const auto& p2) { return p1.first < p2.first; });
            dragHasLastCurvePt = true;
            dragLastCurveTime = srcT;
            dragLastCurveMidi = targetMidi;
        }

        refreshControls();
        repaint();
    }

    void VocalPitchEditorView::mouseUp (const juce::MouseEvent&)
    {
        if (dragMode == DragMode::none)
            return;
        const bool wasEdit = (dragMode != DragMode::pan) && dragMoved;
        dragMode = DragMode::none;
        dragNoteIdx = -1;
        dragMoved = false;
        dragHasLastCurvePt = false;
        if (wasEdit)
            scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (activeTool == Tool::split || activeTool == Tool::curve)
            return;
        const auto& gt = computeGridTransform();
        if (! gt.plot.contains (e.position))
            return;
        const int hit = hitTestNote (e.position, nullptr);
        if (hit >= 0)
        {
            selectedNoteIdx = hit;
            zoomToDetail();
        }
        else
        {
            fitFullPhrase();
        }
    }

    void VocalPitchEditorView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        const auto& gt = computeGridTransform();
        if (! gt.sheet.contains (e.position) || std::abs (wheel.deltaY) < 1.0e-4f)
            return;
        const double anchor = gt.xToSec (e.position.x);
        zoomByFactor (wheel.deltaY > 0.0f ? 0.80 : 1.25, anchor);
    }

    bool VocalPitchEditorView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
            return handleEscapeKey();

        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
        {
            if (k.getModifiers().isShiftDown()) (void) redoDraft();
            else                                (void) undoDraft();
            return true;
        }

        if (k == juce::KeyPress::spaceKey)
        {
            studio.togglePlay();
            return true;
        }

        if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
        {
            if (! draftNotes.empty())
                selectNote (selectedNoteIdx + (k == juce::KeyPress::leftKey ? -1 : 1));
            return true;
        }

        if (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey)
        {
            if (const auto* n = selectedNote(); n != nullptr && ! n->locked)
            {
                const double step = k.getModifiers().isShiftDown() ? 1.0 : 100.0;
                const double dir = (k == juce::KeyPress::upKey) ? 1.0 : -1.0;
                (void) setKnobValueByIndex (0, static_cast<double> (n->centerOffsetCents) + dir * step, true, true);
                return true;
            }
        }
        return false;
    }
}
