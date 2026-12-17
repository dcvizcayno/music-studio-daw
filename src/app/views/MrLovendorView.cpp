#include "MrLovendorView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace ml = dsp::mrLovendor;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;

        [[nodiscard]] juce::String formatPercent (double v)
        {
            return juce::String (juce::roundToInt (std::clamp (v, 0.0, 100.0))) + "%";
        }

        [[nodiscard]] juce::String formatHz (double v)
        {
            const double clamped = std::clamp (v, 60.0, 180.0);
            const double rounded = std::round (clamped * 10.0) * 0.1;
            if (std::fabs (rounded - std::round (rounded)) < 0.05)
                return juce::String (juce::roundToInt (rounded)) + " Hz";
            return juce::String (rounded, 1) + " Hz";
        }

        [[nodiscard]] juce::String formatDb (double v, bool alwaysSign = true)
        {
            double r = std::round (v * 10.0) * 0.1;
            if (std::fabs (r) < 0.05)
                r = 0.0;
            const juce::String sign = (alwaysSign && r > 0.0) ? "+" : "";
            return sign + juce::String (r, 1) + " dB";
        }

        [[nodiscard]] juce::String formatPeakDb (float db)
        {
            if (! std::isfinite (db) || db <= -90.0f)
                return "-inf";
            float r = std::round (db * 10.0f) * 0.1f;
            if (std::fabs (r) < 0.05f)
                r = 0.0f;
            return (r > 0.0f ? "+" : "") + juce::String (r, 1);
        }

        [[nodiscard]] juce::Colour ndDarkBacking() noexcept
        {
            return currentLook().id == "high-contrast" ? colour::canvas : colour::onContent;
        }

        [[nodiscard]] juce::Colour ndActiveRedInk() noexcept
        {
            // Keep vivid luminous red with >= 5.5:1 AA contrast against dark tokenized backing on both dark and light Looks.
            return currentLook().dark
                ? colour::record
                : colour::record.interpolatedWith (colour::pianoWhite, 0.30f);
        }

        [[nodiscard]] juce::Colour ndBypassedWhiteInk() noexcept
        {
            return currentLook().id == "high-contrast"
                ? colour::text
                : colour::pianoWhite.brighter (0.35f);
        }

        /** Scrollable, token-styled rendering of the built-in mr-lovendor Help guide. */
        struct HelpPage final : public juce::Component
        {
            explicit HelpPage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                layouts.clear();
                const float w = static_cast<float> (std::max (200, width)) - 2.0f * pad;
                float y = pad;
                auto addBlock = [&] (const juce::String& text, const juce::Font& f, const juce::Colour& c, float gapAfter)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (text, f, c);
                    juce::TextLayout l;
                    l.createLayout (a, w);
                    const float blockH = l.getHeight();
                    layouts.push_back ({ std::move (l), y });
                    y += blockH + gapAfter;
                };
                addBlock (juce::String::fromUTF8 (guide.title.c_str()), font (17.0f, Weight::semibold), colour::text, 6.0f);
                addBlock (juce::String::fromUTF8 (guide.summary.c_str()), font (12.0f), colour::textDim, 14.0f);
                int n = 1;
                for (const auto& s : guide.steps)
                {
                    addBlock (juce::String (n++) + ". " + juce::String::fromUTF8 (s.title.c_str()), font (13.0f, Weight::semibold), colour::text, 3.0f);
                    addBlock (juce::String::fromUTF8 (s.body.c_str()), font (12.0f), colour::textDim, s.hint.empty() ? 14.0f : 4.0f);
                    if (! s.hint.empty())
                        addBlock (juce::String::fromUTF8 (s.hint.c_str()), font (11.0f), colour::textDim, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : layouts)
                    b.layout.draw (g, juce::Rectangle<float> (pad, b.y, static_cast<float> (getWidth()) - 2.0f * pad, b.layout.getHeight()));
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 18.0f;
            const model::guides::Guide& guide;
            std::vector<Block> layouts;
        };

        struct HelpContent final : public juce::Component
        {
            explicit HelpContent (const model::guides::Guide& g) : page (g)
            {
                viewport.setViewedComponent (&page, false);
                viewport.setScrollBarsShown (true, false);
                viewport.setWantsKeyboardFocus (true);
                addAndMakeVisible (viewport);
            }
            ~HelpContent() override { viewport.setViewedComponent (nullptr, false); }

            void resized() override
            {
                viewport.setBounds (getLocalBounds());
                const int w = viewport.getMaximumVisibleWidth();
                page.setSize (w, page.layoutFor (w));
            }

            void parentHierarchyChanged() override
            {
                if (isShowing())
                    viewport.grabKeyboardFocus();
            }

            HelpPage page;
            juce::Viewport viewport;
        };

        juce::Component::SafePointer<juce::DialogWindow>& helpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    // =========================================================================================
    /** Clickable ND toggle button: red active label and white bypassed label on a dark tokenized
        backing for both light and dark themes, with explicit state text, power icon, active/bypassed
        shape cue, keyboard Space/Enter handling, and accessible pressed state. */
    struct MrLovendorView::NdToggleButton final : public juce::Button
    {
        NdToggleButton() : juce::Button ("ND")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
            setTitle ("ND Low-End Branch");
            setDescription ("Toggle ND bass lift and harmonic branch. Red when active, white when bypassed.");
            setTooltip ("Toggle ND branch only (red = Active, white = Bypassed; Space or Enter toggles). Bypass ND to remove the built-in +1.0 dB lift.");
        }

        void setScale (float s) noexcept { uiScale = s; }
        void setHostBypassed (bool b) noexcept { if (hostByp != b) { hostByp = b; repaint(); } }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (1.0f);
            const float rad = std::clamp (8.0f * uiScale, 4.0f, 12.0f);
            const bool active = getToggleState();

            auto bg = ndDarkBacking();
            if (down)
                bg = bg.brighter (0.14f);
            else if (highlighted)
                bg = bg.brighter (0.08f);

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);

            const auto ink = active ? ndActiveRedInk() : ndBypassedWhiteInk();
            const auto borderCol = hasKeyboardFocus (false)
                ? colour::accent
                : (active ? ink.withAlpha (0.85f) : colour::lineStrong);
            g.setColour (borderCol);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 2.0f : 1.4f);

            auto inner = r.reduced (std::max (6.0f, 10.0f * uiScale), 2.0f);

            // Power icon on left
            const float iconSz = std::clamp (r.getHeight() * 0.48f, 10.0f, 20.0f);
            auto iconBox = inner.removeFromLeft (iconSz);
            tabler::draw (g, tabler::Icon::power, iconBox.withSizeKeepingCentre (iconSz, iconSz),
                          hostByp ? ink.withMultipliedAlpha (0.55f) : ink, 1.9f);
            inner.removeFromLeft (std::max (4.0f, 7.0f * uiScale));

            // Shape cue on right (solid dot when active, hollow ring when bypassed -> never color-only)
            const float dotSz = std::clamp (r.getHeight() * 0.24f, 5.0f, 9.5f);
            auto dotBox = inner.removeFromRight (dotSz + 2.0f).withSizeKeepingCentre (dotSz, dotSz);
            g.setColour (hostByp ? ink.withMultipliedAlpha (0.55f) : ink);
            if (active)
                g.fillEllipse (dotBox);
            else
                g.drawEllipse (dotBox, 1.5f);
            inner.removeFromRight (std::max (4.0f, 6.0f * uiScale));

            // Explicit ND label + state text
            const float ndFontSz = std::clamp (r.getHeight() * 0.44f, 10.0f, 20.0f);
            const float stFontSz = std::clamp (r.getHeight() * 0.30f, 8.0f, 13.0f);
            const juce::String stateTxt = active ? "ON" : "BYPASSED";

            g.setColour (hostByp ? ink.withMultipliedAlpha (0.65f) : ink);
            g.setFont (font (ndFontSz, Weight::semibold));
            const float ndW = std::max (22.0f * uiScale, juce::GlyphArrangement::getStringWidth (font (ndFontSz, Weight::semibold), "ND") + 4.0f);
            auto ndBox = inner.removeFromLeft (ndW);
            g.drawText ("ND", ndBox, juce::Justification::centredLeft, false);

            // Subtle divider + explicit state text
            inner.removeFromLeft (std::max (3.0f, 5.0f * uiScale));
            g.setFont (font (stFontSz, Weight::semibold));
            g.drawFittedText (stateTxt, inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                triggerClick();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        float uiScale = 1.0f;
        bool hostByp = false;
    };

    // =========================================================================================
    /** Resettable post-master CLIP warning button. */
    struct MrLovendorView::ClipButton final : public juce::Button
    {
        ClipButton() : juce::Button ("CLIP")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Post-master clip indicator");
            setTooltip ("Lights when post-master output reaches 0 dBFS. Click or press Space/Enter to reset.");
        }

        void setScale (float s) noexcept { uiScale = s; }
        void setLatched (bool c) noexcept { if (latched != c) { latched = c; repaint(); } }
        [[nodiscard]] bool isLatched() const noexcept { return latched; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (5.0f * uiScale, 3.0f, 7.0f);

            if (latched)
            {
                const auto fill = down ? colour::danger.darker (0.15f)
                                       : highlighted ? colour::danger.brighter (0.1f)
                                                     : colour::danger;
                g.setColour (fill);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::danger);
                g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);
                g.setColour (textOnColour (fill));
            }
            else
            {
                g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
                g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);
                g.setColour (colour::textDim);
            }

            g.setFont (monoFont (std::clamp (10.5f * uiScale, 7.5f, 13.0f)));
            g.drawFittedText (latched ? "CLIP!" : "CLIP", r.reduced (3.0f, 0.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.72f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                triggerClick();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        float uiScale = 1.0f;
        bool latched = false;
    };

    // =========================================================================================
    /** Real post-master Output VU meter (-18 dBFS peak sine = 0 VU, ~300 ms ballistics).
        Displays the louder channel on a clean tokenized arc scale, respects Reduced Motion by
        showing stationary numeric readouts without needle animation, and marks Bypass clearly. */
    struct MrLovendorView::OutputVuMeter final : public juce::Component, public juce::SettableTooltipClient
    {
        OutputVuMeter()
        {
            setTitle ("Post-master Output VU meter");
            setTooltip ("Post-master output level (louder channel, 0 VU = -18 dBFS peak sine, ~300 ms response). Not gain reduction.");
        }

        void setState (float vu, bool isBypassed, bool hasSig, float s)
        {
            const bool changed = std::fabs (vu - vuDb) > 0.05f || bypassed != isBypassed || hasSignal != hasSig
                              || std::fabs (s - uiScale) > 0.01f;
            vuDb = vu;
            bypassed = isBypassed;
            hasSignal = hasSig;
            uiScale = s;
            if (changed)
                repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = uiScale;
            const float rad = std::clamp (8.0f * s, 4.0f, 12.0f);

            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r, rad, 1.1f);

            auto inner = r.reduced (std::max (4.0f, 7.0f * s), std::max (3.0f, 5.0f * s));
            const bool reducedMotion = setup::reducedMotionEnabled();

            // Header micro-bar inside VU frame
            const float hdrH = std::clamp (13.0f * s, 9.0f, 16.0f);
            auto hdr = inner.removeFromTop (hdrH);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (9.5f * s, 7.0f, 12.0f), Weight::semibold));
            g.drawText ("OUTPUT VU", hdr.removeFromLeft (hdr.getWidth() * 0.55f).toNearestInt(),
                        juce::Justification::centredLeft, true);
            g.setFont (monoFont (std::clamp (8.5f * s, 6.5f, 11.0f)));
            g.drawText (bypassed ? "BYPASSED" : "-18=0VU", hdr.toNearestInt(),
                        juce::Justification::centredRight, true);

            if (bypassed)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::semibold));
                g.drawText ("HOST BYPASSED", inner.toNearestInt(), juce::Justification::centred, true);
                return;
            }

            if (reducedMotion)
            {
                // Stationary numeric readout without needle animation under Reduced Motion
                const float clampedVu = std::clamp (vuDb, -20.0f, 3.0f);
                const juce::String vuText = hasSignal
                    ? ((clampedVu > 0.05f ? "+" : "") + juce::String (clampedVu, 1) + " VU")
                    : "-inf VU";
                g.setColour (clampedVu >= 0.0f && hasSignal ? colour::danger : colour::accent);
                g.setFont (monoFont (std::clamp (18.0f * s, 11.0f, 24.0f)));
                g.drawText (vuText, inner.toNearestInt(), juce::Justification::centred, true);
                return;
            }

            // Analog arc scale (-20 .. +3 VU)
            const float pivotX = inner.getCentreX();
            const float pivotY = inner.getBottom() + inner.getHeight() * 0.28f;
            const float radius = std::min (inner.getWidth() * 0.56f, inner.getHeight() * 1.02f);
            const float startAng = -0.82f;   // radians from 12 o'clock (-47 deg)
            const float endAng   =  0.82f;   // +47 deg
            const float zeroNorm = 20.0f / 23.0f; // 0 VU position on [-20, +3]
            const float zeroAng  = startAng + zeroNorm * (endAng - startAng);

            // Standard arc (-20..0 VU) and red zone (0..+3 VU)
            juce::Path baseArc, redArc;
            baseArc.addCentredArc (pivotX, pivotY, radius, radius, 0.0f, startAng, zeroAng, true);
            redArc.addCentredArc (pivotX, pivotY, radius, radius, 0.0f, zeroAng, endAng, true);

            g.setColour (colour::lineStrong);
            g.strokePath (baseArc, juce::PathStrokeType (std::max (1.5f, 2.2f * s)));
            g.setColour (colour::danger);
            g.strokePath (redArc, juce::PathStrokeType (std::max (2.0f, 3.0f * s)));

            // Tick marks and labels
            struct Tick { float vu; const char* lbl; };
            static constexpr Tick ticks[] = {
                { -20.0f, "-20" }, { -10.0f, "-10" }, { -7.0f, "-7" }, { -3.0f, "-3" }, { 0.0f, "0" }, { 3.0f, "+3" }
            };
            g.setFont (monoFont (std::clamp (8.5f * s, 6.5f, 11.0f)));
            for (const auto& t : ticks)
            {
                const float norm = (t.vu + 20.0f) / 23.0f;
                const float a = startAng + norm * (endAng - startAng);
                const float sinA = std::sin (a), cosA = std::cos (a);
                const float r0 = radius - 3.5f * s;
                const float r1 = radius + 3.5f * s;
                g.setColour (t.vu >= 0.0f ? colour::danger : colour::textDim);
                g.drawLine (pivotX + r0 * sinA, pivotY - r0 * cosA,
                            pivotX + r1 * sinA, pivotY - r1 * cosA, std::max (1.0f, 1.3f * s));
                if (s >= 0.65f || t.vu == -20.0f || t.vu == 0.0f || t.vu == 3.0f)
                {
                    const float rl = radius - 12.0f * s;
                    const float lx = pivotX + rl * sinA;
                    const float ly = pivotY - rl * cosA;
                    g.drawText (t.lbl, juce::Rectangle<float> (lx - 14.0f * s, ly - 6.0f * s, 28.0f * s, 12.0f * s).toNearestInt(),
                                juce::Justification::centred, false);
                }
            }

            // Needle clipped to meter inner region
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (inner.toNearestInt());

                const float clampedVu = hasSignal ? std::clamp (vuDb, -20.0f, 3.0f) : -20.0f;
                const float needleNorm = (clampedVu + 20.0f) / 23.0f;
                const float a = startAng + needleNorm * (endAng - startAng);
                const float sinA = std::sin (a), cosA = std::cos (a);
                const float tipR = radius + 2.0f * s;
                const float baseR = radius * 0.25f;

                g.setColour (clampedVu >= 0.0f && hasSignal ? colour::danger : colour::accent);
                g.drawLine (pivotX + baseR * sinA, pivotY - baseR * cosA,
                            pivotX + tipR * sinA, pivotY - tipR * cosA,
                            std::max (1.6f, 2.2f * s));

                // Pivot cap
                const float capR = std::clamp (4.5f * s, 2.5f, 6.0f);
                g.setColour (colour::lineStrong);
                g.fillEllipse (pivotX - capR, inner.getBottom() - capR * 0.5f, capR * 2.0f, capR * 2.0f);
            }
        }

        float vuDb = -20.0f;
        bool bypassed = false;
        bool hasSignal = false;
        float uiScale = 1.0f;
    };

    // =========================================================================================
    float MrLovendorView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrLovendorDefaultScale, static_cast<double> (defaultScale)));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrLovendorView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrLovendorDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrLovendorView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrLovendorDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    MrLovendorView::MrLovendorView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // DI section controls
        diPowerSwitch.setTitle ("DI Power");
        diPowerSwitch.setTooltip ("Bypass or enable DI color branch only (keeps ND and Level/Mix intact; Space or Enter toggles)");
        diPowerSwitch.setClickingTogglesState (false);
        diPowerSwitch.onClick = [this]
        {
            const float next = diPowerSwitch.getToggleState() ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["diPower"] = next; }, true);
        };
        addAndMakeVisible (diPowerSwitch);

        diLevelKnob.setTitle ("DI Level");
        diLevelKnob.setTooltip ("Compensated DI color intensity (0-100%; stays level-matched at 100% Mix; double-click resets to 0%)");
        wireKnob (diLevelKnob, "diLevel");

        diMixKnob.setTitle ("DI Mix");
        diMixKnob.setTooltip ("DI parallel dry/wet blend (0-100%; 0% leaves ND fully audible; double-click resets to 50%)");
        wireKnob (diMixKnob, "diMix");

        // ND section controls
        ndToggle = std::make_unique<NdToggleButton>();
        ndToggle->onClick = [this]
        {
            const float next = ndToggle->getToggleState() ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["ndPower"] = next; }, true);
        };
        addAndMakeVisible (*ndToggle);

        ndFreqKnob.setSkewFactorFromMidPoint (std::sqrt (60.0 * 180.0));
        ndFreqKnob.setTitle ("ND Frequency");
        ndFreqKnob.setTooltip ("ND center frequency (60-180 Hz continuous logarithmic travel; moves the built-in +1.0 dB lift and harmonics; double-click resets to 100 Hz)");
        wireKnob (ndFreqKnob, "ndFrequency");

        ndBoostKnob.setTitle ("ND Boost");
        ndBoostKnob.setTooltip ("Additional ND low-end boost (0-10 dB) over the built-in +1.0 dB base lift (+11.0 dB max). Bypass ND to remove the base lift.");
        wireKnob (ndBoostKnob, "ndBoost");

        ndOutputKnob.setTitle ("ND Output");
        ndOutputKnob.setTooltip ("Clean ND branch output trim (-10 to +10 dB). Trims the ND branch only; use Master Volume for the combined output.");
        wireKnob (ndOutputKnob, "ndOutput");

        // Master section controls
        helpBtn.setTitle ("Mr Lovendor Help");
        helpBtn.setTooltip ("Open the Mr Lovendor guide (routing, controls, metering, and starting workflows)");
        helpBtn.onClick = [this] { showHelp(); };
        addAndMakeVisible (helpBtn);

        vuMeter = std::make_unique<OutputVuMeter>();
        addAndMakeVisible (*vuMeter);

        clipBtn = std::make_unique<ClipButton>();
        clipBtn->onClick = [this] { resetClipLatch(); };
        addAndMakeVisible (*clipBtn);

        masterKnob.setTitle ("Master Volume");
        masterKnob.setTooltip ("Clean post-sum Master Volume (-24 to +12 dB; double-click resets to 0.0 dB). Ignored in host global bypass.");
        wireKnob (masterKnob, "masterVolume");

        // Unified v5 PluginChrome (header, footer, Controls - 8 drawer, zoom menu, 50%-200% resize grip)
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrLovendor, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (clampScale (next));
        };
        chrome->onSaveDefaultScale = [] (float next) { MrLovendorView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrLovendorView::resetDefaultScale(); };
        chrome->attachToHost();

        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrLovendorView::~MrLovendorView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrLovendorView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrLovendorView::effect() const { return studio.project().findEffect (effectId); }

    int MrLovendorView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrLovendorView::readParam (const char* id, float fallback) const
    {
        if (const auto* e = effect())
            if (const auto it = e->params.find (id); it != e->params.end() && std::isfinite (it->second))
                return it->second;
        return fallback;
    }

    void MrLovendorView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrLovendorView::wireKnob (ui::Knob& knob, const char* paramId)
    {
        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrLovendorView::setPreviewTelemetry (float vuDb, float peakLeftDb, float peakRightDb, bool clipped)
    {
        previewActive = true;
        previewTel.vuDb = vuDb;
        previewTel.peakLeftDb = peakLeftDb;
        previewTel.peakRightDb = peakRightDb;
        previewTel.clipped = clipped;
        previewTel.hasSignal = std::max (peakLeftDb, peakRightDb) > -90.0f || vuDb > -39.0f;
        shownVuDb = vuDb;
        if (vuMeter != nullptr)
            vuMeter->setState (shownVuDb, bypassed, previewTel.hasSignal, currentScale());
        if (clipBtn != nullptr)
            clipBtn->setLatched (clipped);
        repaint();
    }

    void MrLovendorView::clearPreviewTelemetry()
    {
        previewActive = false;
        previewTel = {};
        repaint();
    }

    std::unique_ptr<juce::Component> MrLovendorView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-lovendor");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    void MrLovendorView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-lovendor");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Lovendor: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)),
                          std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Lovendor - Help";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.componentToCentreAround = this;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = o.launchAsync();
    }

    void MrLovendorView::setControlsDrawerOpen (bool open)
    {
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrLovendorView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrLovendorView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    juce::String MrLovendorView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Init / First Lift");
    }

    bool MrLovendorView::isClipLatched() const noexcept
    {
        return clipBtn != nullptr && clipBtn->isLatched();
    }

    juce::Button& MrLovendorView::ndToggleButton() noexcept { return *ndToggle; }
    juce::Button& MrLovendorView::clipResetButton() noexcept { return *clipBtn; }

    void MrLovendorView::resetClipLatch()
    {
        if (previewActive)
        {
            previewTel.clipped = false;
            if (clipBtn != nullptr)
                clipBtn->setLatched (false);
            repaint();
            return;
        }
        if (const auto* fx = studio.player().builtInEffect (effectId))
            ml::resetClip (const_cast<dsp::Effect&> (*fx));   // lock-free latch owned by the audio thread's atomics
        liveTel.clipped = false;
        if (clipBtn != nullptr)
            clipBtn->setLatched (false);
        repaint();
    }

    void MrLovendorView::projectChanged() { refresh(); }

    void MrLovendorView::visibilityChanged() { updateTimerState(); }
    void MrLovendorView::parentHierarchyChanged() { updateTimerState(); }

    void MrLovendorView::updateTimerState()
    {
        if (isShowing())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else if (isTimerRunning())
        {
            stopTimer();
        }
    }

    void MrLovendorView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed  = e->bypassed;
        diPowerOn = readParam ("diPower", 0.0f) >= 0.5f;
        ndPowerOn = readParam ("ndPower", 1.0f) >= 0.5f;

        if (chrome != nullptr)
            chrome->refreshFromModel();

        diPowerSwitch.setToggleState (diPowerOn, juce::dontSendNotification);
        if (ndToggle != nullptr)
        {
            ndToggle->setToggleState (ndPowerOn, juce::dontSendNotification);
            ndToggle->setHostBypassed (bypassed);
        }

        if (! diLevelKnob.isMouseButtonDown())
            diLevelKnob.setValue (readParam ("diLevel", 0.0f), juce::dontSendNotification);
        if (! diMixKnob.isMouseButtonDown())
            diMixKnob.setValue (readParam ("diMix", 50.0f), juce::dontSendNotification);
        if (! ndFreqKnob.isMouseButtonDown())
            ndFreqKnob.setValue (readParam ("ndFrequency", 100.0f), juce::dontSendNotification);
        if (! ndBoostKnob.isMouseButtonDown())
            ndBoostKnob.setValue (readParam ("ndBoost", 0.0f), juce::dontSendNotification);
        if (! ndOutputKnob.isMouseButtonDown())
            ndOutputKnob.setValue (readParam ("ndOutput", 0.0f), juce::dontSendNotification);
        if (! masterKnob.isMouseButtonDown())
            masterKnob.setValue (readParam ("masterVolume", 0.0f), juce::dontSendNotification);

        const float hostAlpha = bypassed ? 0.50f : 1.0f;
        const float diAlpha   = bypassed ? 0.50f : (diPowerOn ? 1.0f : 0.58f);
        const float ndAlpha   = bypassed ? 0.50f : (ndPowerOn ? 1.0f : 0.58f);

        diPowerSwitch.setAlpha (hostAlpha);
        diLevelKnob.setAlpha (diAlpha);
        diMixKnob.setAlpha (diAlpha);

        ndFreqKnob.setAlpha (ndAlpha);
        ndBoostKnob.setAlpha (ndAlpha);
        ndOutputKnob.setAlpha (ndAlpha);

        masterKnob.setAlpha (hostAlpha);

        if (vuMeter != nullptr)
        {
            const auto& activeTel = previewActive ? previewTel : liveTel;
            vuMeter->setState (previewActive ? previewTel.vuDb : shownVuDb, bypassed, activeTel.hasSignal, currentScale());
        }

        repaint();
    }

    void MrLovendorView::timerCallback()
    {
        if (! isShowing())
        {
            stopTimer();
            return;
        }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (const int ch = channel(); ch >= 0)
        {
            auto followKnob = [this, ch] (ui::Knob& k, const char* id)
            {
                if (! k.isMouseButtonDown())
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                        k.setValue (*v, juce::dontSendNotification);
            };
            followKnob (diLevelKnob, "diLevel");
            followKnob (diMixKnob, "diMix");
            followKnob (ndFreqKnob, "ndFrequency");
            followKnob (ndBoostKnob, "ndBoost");
            followKnob (ndOutputKnob, "ndOutput");
            followKnob (masterKnob, "masterVolume");

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "diPower"))
            {
                diPowerOn = *v >= 0.5f;
                diPowerSwitch.setToggleState (diPowerOn, juce::dontSendNotification);
            }
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "ndPower"))
            {
                ndPowerOn = *v >= 0.5f;
                if (ndToggle != nullptr)
                    ndToggle->setToggleState (ndPowerOn, juce::dontSendNotification);
            }
        }

        if (previewActive)
            return;

        ml::Telemetry next;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
                next = ml::readTelemetry (*fx);
        }

        const bool reducedMotion = setup::reducedMotionEnabled();
        const float targetVu = next.hasSignal ? next.vuDb : -20.0f;
        const float nextShown = reducedMotion ? targetVu : (shownVuDb + (targetVu - shownVuDb) * 0.35f);

        const bool peaksChanged = std::fabs (next.peakLeftDb - liveTel.peakLeftDb) > 0.1f
                               || std::fabs (next.peakRightDb - liveTel.peakRightDb) > 0.1f
                               || next.clipped != liveTel.clipped
                               || next.hasSignal != liveTel.hasSignal;
        const bool vuChanged = std::fabs (nextShown - shownVuDb) > 0.05f;

        liveTel = next;
        shownVuDb = nextShown;

        if (vuMeter != nullptr)
            vuMeter->setState (shownVuDb, bypassed, liveTel.hasSignal, currentScale());
        if (clipBtn != nullptr)
            clipBtn->setLatched (liveTel.clipped);

        if (peaksChanged || vuChanged)
            repaint (rects.masterCard.toNearestInt().expanded (2));
    }

    void MrLovendorView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrLovendorView::keyPressed (const juce::KeyPress& k)
    {
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = k.getTextCharacter();
            if (ch == '+' || ch == '=')
            {
                if (onScaleRequested)
                    onScaleRequested (clampScale (currentScale() + 0.25f));
                return true;
            }
            if (ch == '-' || ch == '_')
            {
                if (onScaleRequested)
                    onScaleRequested (clampScale (currentScale() - 0.25f));
                return true;
            }
            if (ch == '0')
            {
                if (onScaleRequested)
                    onScaleRequested (defaultScale);
                return true;
            }
        }
        return false;
    }

    void MrLovendorView::resized()
    {
        const float s = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), s);

        const auto content = chrome != nullptr
            ? chrome->contentArea (getLocalBounds(), s)
            : getLocalBounds().reduced (12);

        const int gap = std::max (6, juce::roundToInt (12.0f * s));
        const int totalW = content.getWidth();
        const int diW = juce::roundToInt (static_cast<float> (totalW - 2 * gap) * 0.30f);
        const int ndW = juce::roundToInt (static_cast<float> (totalW - 2 * gap) * 0.40f);
        const int masterW = std::max (80, totalW - 2 * gap - diW - ndW);

        auto row = content;
        const auto diArea     = row.removeFromLeft (diW);
        row.removeFromLeft (gap);
        const auto ndArea     = row.removeFromLeft (ndW);
        row.removeFromLeft (gap);
        const auto masterArea = row.withWidth (masterW);

        rects.diCard     = diArea.toFloat();
        rects.ndCard     = ndArea.toFloat();
        rects.masterCard = masterArea.toFloat();

        const int padX = std::max (6, juce::roundToInt (14.0f * s));
        const int padY = std::max (5, juce::roundToInt (11.0f * s));
        const bool showCaptions = s >= 0.70f;
        const int lblH = std::max (11, juce::roundToInt (16.0f * s));
        const int roH  = std::max (15, juce::roundToInt (22.0f * s));
        const int capH = showCaptions ? std::max (10, juce::roundToInt (14.0f * s)) : 0;

        // ------------------------ 1. DI COLOR CARD ------------------------
        {
            auto inner = diArea.reduced (padX, padY);
            const int topH = std::clamp (juce::roundToInt (30.0f * s), 19, 44);
            auto topRow = inner.removeFromTop (topH);
            const int swW = std::clamp (juce::roundToInt (96.0f * s), 60, 148);
            const int swH = std::clamp (juce::roundToInt (26.0f * s), 17, 36);
            diPowerSwitch.setBounds (topRow.removeFromRight (swW).withSizeKeepingCentre (swW, swH));
            rects.diTitle = topRow;

            if (showCaptions)
                rects.diSubtitle = inner.removeFromTop (std::max (10, juce::roundToInt (14.0f * s)));
            else
                rects.diSubtitle = {};

            inner.removeFromTop (std::max (2, juce::roundToInt (6.0f * s)));

            const int mixZoneH = std::max (52, juce::roundToInt (static_cast<float> (inner.getHeight()) * 0.40f));
            auto mixZone   = inner.removeFromBottom (mixZoneH);
            auto levelZone = inner;

            // Prominent DI Level knob
            rects.diLevelLabel = levelZone.removeFromTop (lblH);
            if (showCaptions)
                rects.diLevelCaption = levelZone.removeFromBottom (capH);
            else
                rects.diLevelCaption = {};
            rects.diLevelReadout = levelZone.removeFromBottom (roH);
            const int levelDia = std::clamp (std::min (levelZone.getWidth(), levelZone.getHeight()) - 2,
                                             32, juce::roundToInt (114.0f * s));
            diLevelKnob.setBounds (levelZone.withSizeKeepingCentre (levelDia, levelDia));

            // Smaller DI Mix knob
            mixZone.removeFromTop (std::max (2, juce::roundToInt (4.0f * s)));
            rects.diMixLabel   = mixZone.removeFromTop (lblH);
            rects.diMixReadout = mixZone.removeFromBottom (roH);
            const int mixDia = std::clamp (std::min (mixZone.getWidth(), mixZone.getHeight()) - 2,
                                           28, juce::roundToInt (72.0f * s));
            diMixKnob.setBounds (mixZone.withSizeKeepingCentre (mixDia, mixDia));
        }

        // ------------------------ 2. ND LOW-END CARD ------------------------
        {
            auto inner = ndArea.reduced (padX, padY);
            const int ndBtnH = std::clamp (juce::roundToInt (36.0f * s), 21, 56);
            const int ndBtnW = std::min (inner.getWidth(), std::max (104, juce::roundToInt (216.0f * s)));
            auto topRow = inner.removeFromTop (ndBtnH);
            if (ndToggle != nullptr)
            {
                ndToggle->setScale (s);
                ndToggle->setBounds (topRow.withSizeKeepingCentre (ndBtnW, ndBtnH));
            }

            if (showCaptions)
                rects.ndSubtitle = inner.removeFromTop (std::max (10, juce::roundToInt (15.0f * s)));
            else
                rects.ndSubtitle = {};

            inner.removeFromTop (std::max (2, juce::roundToInt (6.0f * s)));

            const int outZoneH = std::max (54, juce::roundToInt (static_cast<float> (inner.getHeight()) * 0.43f));
            auto outZone  = inner.removeFromBottom (outZoneH);
            auto pairZone = inner;

            // Equally prominent Frequency & Boost knobs side by side
            const int colGap = std::max (4, juce::roundToInt (10.0f * s));
            const int colW   = std::max (40, (pairZone.getWidth() - colGap) / 2);
            auto freqZone  = pairZone.removeFromLeft (colW);
            pairZone.removeFromLeft (colGap);
            auto boostZone = pairZone;

            rects.ndFreqLabel   = freqZone.removeFromTop (lblH);
            if (showCaptions)
                freqZone.removeFromBottom (capH);
            rects.ndFreqReadout = freqZone.removeFromBottom (roH);
            const int mainDia = std::clamp (std::min (freqZone.getWidth(), freqZone.getHeight()) - 2,
                                            30, juce::roundToInt (90.0f * s));
            ndFreqKnob.setBounds (freqZone.withSizeKeepingCentre (mainDia, mainDia));

            rects.ndBoostLabel = boostZone.removeFromTop (lblH);
            if (showCaptions)
                rects.ndBoostCaption = boostZone.removeFromBottom (capH);
            else
                rects.ndBoostCaption = {};
            rects.ndBoostReadout = boostZone.removeFromBottom (roH);
            ndBoostKnob.setBounds (boostZone.withSizeKeepingCentre (mainDia, mainDia));

            // Labeled ND Output trim knob
            outZone.removeFromTop (std::max (2, juce::roundToInt (4.0f * s)));
            rects.ndOutputLabel = outZone.removeFromTop (lblH);
            if (showCaptions)
                rects.ndOutputCaption = outZone.removeFromBottom (capH);
            else
                rects.ndOutputCaption = {};
            rects.ndOutputReadout = outZone.removeFromBottom (roH);
            const int outDia = std::clamp (std::min (outZone.getWidth(), outZone.getHeight()) - 2,
                                           28, juce::roundToInt (70.0f * s));
            ndOutputKnob.setBounds (outZone.withSizeKeepingCentre (outDia, outDia));
        }

        // ------------------------ 3. MASTER OUTPUT CARD ------------------------
        {
            auto inner = masterArea.reduced (padX, padY);
            const int topH = std::clamp (juce::roundToInt (28.0f * s), 19, 40);
            auto topRow = inner.removeFromTop (topH);
            const int helpW = s < 0.70f ? 26 : std::clamp (juce::roundToInt (52.0f * s), 38, 76);
            helpBtn.setButtonText (s < 0.70f ? "?" : "Help");
            helpBtn.setBounds (topRow.removeFromRight (helpW).withSizeKeepingCentre (helpW, std::clamp (juce::roundToInt (24.0f * s), 17, 34)));
            rects.masterTitle = topRow;

            inner.removeFromTop (std::max (3, juce::roundToInt (6.0f * s)));

            // Post-master Output VU meter
            const int vuH = std::clamp (juce::roundToInt (104.0f * s), 48, 180);
            auto vuBox = inner.removeFromTop (vuH);
            if (vuMeter != nullptr)
            {
                vuMeter->setBounds (vuBox);
                const auto& activeTel = previewActive ? previewTel : liveTel;
                vuMeter->setState (previewActive ? previewTel.vuDb : shownVuDb, bypassed, activeTel.hasSignal, s);
            }

            inner.removeFromTop (std::max (3, juce::roundToInt (6.0f * s)));

            // Stereo L / R sample peaks + resettable CLIP button
            const int pkRowH = std::clamp (juce::roundToInt (24.0f * s), 16, 34);
            auto pkRow = inner.removeFromTop (pkRowH);
            const int clipW = std::clamp (juce::roundToInt (52.0f * s), 34, 78);
            if (clipBtn != nullptr)
            {
                clipBtn->setScale (s);
                clipBtn->setBounds (pkRow.removeFromRight (clipW));
            }
            pkRow.removeFromRight (std::max (4, juce::roundToInt (6.0f * s)));
            const int pkGap = std::max (3, juce::roundToInt (5.0f * s));
            const int pkHalf = std::max (24, (pkRow.getWidth() - pkGap) / 2);
            rects.peakLeftRect = pkRow.removeFromLeft (pkHalf);
            pkRow.removeFromLeft (pkGap);
            rects.peakRightRect = pkRow;

            inner.removeFromTop (std::max (3, juce::roundToInt (8.0f * s)));

            // Clearly separated Master Volume knob
            rects.masterVolLabel = inner.removeFromTop (lblH);
            if (showCaptions)
                rects.masterVolCaption = inner.removeFromBottom (capH);
            else
                rects.masterVolCaption = {};
            rects.masterVolReadout = inner.removeFromBottom (roH);
            const int mDia = std::clamp (std::min (inner.getWidth(), inner.getHeight()) - 2,
                                         28, juce::roundToInt (78.0f * s));
            masterKnob.setBounds (inner.withSizeKeepingCentre (mDia, mDia));
        }
    }

    void MrLovendorView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), s, true);

        // Draw the three parallel deck cards
        PluginChrome::paintDeckCard (g, rects.diCard, s);
        PluginChrome::paintDeckCard (g, rects.ndCard, s);
        PluginChrome::paintDeckCard (g, rects.masterCard, s);

        const auto secFont = font (std::clamp (12.5f * s, 8.5f, 16.0f), Weight::semibold);
        const auto subFont = font (std::clamp (10.0f * s, 7.5f, 12.5f), Weight::regular);
        const auto lblFont = font (std::clamp (11.0f * s, 8.0f, 14.0f), Weight::semibold);
        const auto capFont = font (std::clamp (9.5f * s, 7.0f, 12.0f), Weight::regular);
        const auto pkFont  = monoFont (std::clamp (10.5f * s, 7.5f, 13.0f));

        // 1. DI section labels & readouts
        g.setColour (colour::text);
        g.setFont (secFont);
        g.drawFittedText ("DI COLOR", rects.diTitle, juce::Justification::centredLeft, 1, 0.72f);

        if (! rects.diSubtitle.isEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (subFont);
            g.drawText (diPowerOn ? "Parallel saturation (active)" : "Parallel saturation (bypassed)",
                        rects.diSubtitle, juce::Justification::centredLeft, true);
        }

        g.setColour (colour::text);
        g.setFont (lblFont);
        g.drawFittedText ("LEVEL", rects.diLevelLabel, juce::Justification::centred, 1, 0.75f);
        PluginChrome::paintKnobReadout (g, rects.diLevelReadout, formatPercent (diLevelKnob.getValue()), s);
        if (! rects.diLevelCaption.isEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (capFont);
            g.drawText ("Compensated color", rects.diLevelCaption, juce::Justification::centred, true);
        }

        g.setColour (colour::text);
        g.setFont (lblFont);
        g.drawFittedText ("MIX", rects.diMixLabel, juce::Justification::centred, 1, 0.75f);
        PluginChrome::paintKnobReadout (g, rects.diMixReadout, formatPercent (diMixKnob.getValue()), s);

        // 2. ND section labels & readouts
        if (! rects.ndSubtitle.isEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (subFont);
            g.drawText ("Parallel bass bell + 2nd/3rd harmonics", rects.ndSubtitle, juce::Justification::centred, true);
        }

        g.setColour (colour::text);
        g.setFont (lblFont);
        g.drawFittedText ("FREQUENCY", rects.ndFreqLabel, juce::Justification::centred, 1, 0.75f);
        PluginChrome::paintKnobReadout (g, rects.ndFreqReadout, formatHz (ndFreqKnob.getValue()), s);

        g.setColour (colour::text);
        g.setFont (lblFont);
        g.drawFittedText ("BOOST", rects.ndBoostLabel, juce::Justification::centred, 1, 0.75f);
        PluginChrome::paintKnobReadout (g, rects.ndBoostReadout, formatDb (ndBoostKnob.getValue(), true), s);
        if (! rects.ndBoostCaption.isEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (capFont);
            g.drawText ("+1.0 dB base lift", rects.ndBoostCaption, juce::Justification::centred, true);
        }

        g.setColour (colour::text);
        g.setFont (lblFont);
        g.drawFittedText ("ND OUTPUT", rects.ndOutputLabel, juce::Justification::centred, 1, 0.75f);
        PluginChrome::paintKnobReadout (g, rects.ndOutputReadout, formatDb (ndOutputKnob.getValue(), true), s);
        if (! rects.ndOutputCaption.isEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (capFont);
            g.drawText ("ND branch trim", rects.ndOutputCaption, juce::Justification::centred, true);
        }

        // 3. Master section labels, stereo peaks & readout
        g.setColour (colour::text);
        g.setFont (secFont);
        g.drawFittedText ("MASTER OUTPUT", rects.masterTitle, juce::Justification::centredLeft, 1, 0.72f);

        const auto& tel = previewActive ? previewTel : liveTel;
        auto drawPeakBox = [&] (const juce::Rectangle<int>& box, const char* chName, float pkDb)
        {
            const auto rf = box.toFloat().reduced (0.5f);
            const float rad = std::clamp (5.0f * s, 3.0f, 7.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (colour::line);
            g.drawRoundedRectangle (rf, rad, 1.0f);

            const bool hot = ! bypassed && pkDb >= -0.5f;
            g.setColour (hot ? colour::danger : colour::text);
            g.setFont (pkFont);
            const juce::String txt = bypassed
                ? (juce::String (chName) + " --")
                : (juce::String (chName) + " " + formatPeakDb (pkDb));
            g.drawFittedText (txt, box.reduced (3, 0), juce::Justification::centred, 1, 0.72f);
        };
        drawPeakBox (rects.peakLeftRect, "L", tel.peakLeftDb);
        drawPeakBox (rects.peakRightRect, "R", tel.peakRightDb);

        g.setColour (colour::text);
        g.setFont (lblFont);
        g.drawFittedText ("MASTER VOLUME", rects.masterVolLabel, juce::Justification::centred, 1, 0.75f);
        PluginChrome::paintKnobReadout (g, rects.masterVolReadout, formatDb (masterKnob.getValue(), true), s);
        if (! rects.masterVolCaption.isEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (capFont);
            g.drawText ("Post-sum output", rects.masterVolCaption, juce::Justification::centred, true);
        }
    }
}
