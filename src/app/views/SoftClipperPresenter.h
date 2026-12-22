// Mr Soft clipper v5.1 window (ADR-0210). Part of EffectEditor.cpp: it is included there once, after
// EffectEditor::Cell and the Saturator presenter whose tokens (sat...) it shares, and nowhere else.

namespace
{
    constexpr int kClipDriveIdx = 0, kClipCeilingIdx = 1, kClipSoftnessIdx = 2, kClipOutputIdx = 3, kClipMixIdx = 4, kClipOversampleIdx = 5;
}

struct EffectEditor::SoftClipperPresenter final
{
    struct Dial
    {
        int param;
        float cx, radius;
        const char* low;
        const char* high;
        bool fromTop;   // the arc grows down from the maximum: 0 dB is the neutral end
    };

    // In signal order.
    static constexpr std::array<Dial, 5> dials { {
        { kClipDriveIdx,    112.0f, 52.0f, "0", "+24", false },
        { kClipCeilingIdx,  262.0f, 41.0f, "-12", "0", true },
        { kClipSoftnessIdx, 398.0f, 41.0f, "Hard", "Soft", false },
        { kClipOutputIdx,   534.0f, 41.0f, "-12", "+6", false },
        { kClipMixIdx,      670.0f, 41.0f, "Dry", "Wet", false } } };
    static constexpr float dialY = 362.0f, labelY = 438.0f;

    static constexpr float minInDb = -36.0f, maxInDb = 6.0f, minOutDb = -36.0f, maxOutDb = 6.0f;
    static constexpr double historySeconds = 3.0;

    [[nodiscard]] juce::Colour dialColour (int param) const
    {
        const bool on = ! bypassed;
        switch (param)
        {
            case kClipDriveIdx:    return satCopper (on);
            case kClipCeilingIdx:
            case kClipSoftnessIdx: return satGold (on);
            case kClipMixIdx:      return satCyan (on);
            default:               return satOutputAccent (on);
        }
    }

    // ------------------------------------------------------------------ dials
    struct KnobLnf final : public juce::LookAndFeel_V4
    {
        explicit KnobLnf (SoftClipperPresenter& p) : presenter (p) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override
        {
            const auto& d = dials[static_cast<size_t> (static_cast<int> (s.getProperties().getWithDefault ("clipDial", 0)))];
            const auto r = juce::Rectangle<int> (x, y, w, h).toFloat();
            const auto c = r.getCentre();
            const float sc = std::min (r.getWidth(), r.getHeight()) / ((d.radius + 16.0f) * 2.0f);
            const float arc = d.radius * sc;
            const auto accent = presenter.dialColour (d.param);
            const bool dark = currentLook().dark;
            const auto circle = [&] (float radius) { return juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c); };

            for (int i = 0; i <= 40; ++i)
            {
                const bool major = i % 5 == 0;
                if (! major && presenter.isSmall())
                    continue;
                const float a = a0 + (a1 - a0) * static_cast<float> (i) / 40.0f;
                g.setColour (colour::textDim.withAlpha (major ? 0.9f : 0.45f));
                g.drawLine ({ c.getPointOnCircumference (arc + 6.0f * sc, a), c.getPointOnCircumference (arc + (major ? 12.0f : 9.0f) * sc, a) },
                            std::max (0.8f, (major ? 1.4f : 0.9f) * sc));
            }

            const juce::PathStrokeType round (std::max (2.2f, 4.0f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            juce::Path track, value;
            track.addCentredArc (c.x, c.y, arc, arc, 0.0f, a0, a1, true);
            g.setColour (satStroke());
            g.strokePath (track, round);

            const float angle = a0 + pos * (a1 - a0);
            const auto& sp = presenter.spec (d.param);
            const float zero = d.param == kClipOutputIdx ? a0 + (0.0f - sp.min) / (sp.max - sp.min) * (a1 - a0) : (d.fromTop ? a1 : a0);
            if (std::abs (angle - zero) > 0.01f)
            {
                value.addCentredArc (c.x, c.y, arc, arc, 0.0f, std::min (zero, angle), std::max (zero, angle), true);
                if (! presenter.bypassed)
                {
                    g.setColour (accent.withAlpha (0.14f));
                    g.strokePath (value, juce::PathStrokeType (std::max (4.0f, 10.0f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                g.setColour (accent);
                g.strokePath (value, round);
            }

            const auto light = dark ? colour::text : colour::panel;
            const auto shade = dark ? colour::canvas : colour::control.darker (0.14f);
            const float outer = arc - 4.0f * sc, face = arc - 12.0f * sc;
            g.setGradientFill ({ colour::control.interpolatedWith (light, dark ? 0.45f : 0.72f), c.x, c.y - outer, shade, c.x, c.y + outer, false });
            g.fillEllipse (circle (outer));
            g.setColour (dark ? colour::canvas : colour::lineStrong);
            g.drawEllipse (circle (outer), std::max (0.7f, 1.1f * sc));
            g.setGradientFill ({ colour::control.interpolatedWith (light, dark ? 0.14f : 0.6f), c.x, c.y - face, colour::control.interpolatedWith (shade, 0.45f), c.x, c.y + face, false });
            g.fillEllipse (circle (face));
            g.setColour (satHairline());
            g.drawEllipse (circle (face), std::max (0.6f, 0.9f * sc));

            g.setColour (colour::text);
            g.drawLine ({ c.getPointOnCircumference (face, angle), c.getPointOnCircumference (arc - 5.0f * sc, angle) }, std::max (1.6f, 2.9f * sc));
            const auto dot = c.getPointOnCircumference (arc, angle);
            const float dotR = std::max (2.0f, 3.4f * sc);
            g.setColour (accent);
            g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dot));
            g.setColour (colour::canvas);
            g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dot), std::max (0.7f, 1.1f * sc));

            const auto text = PluginChrome::formatParamValue (sp, s.getValue());
            const auto number = text.upToFirstOccurrenceOf (" ", false, false), unit = text.fromFirstOccurrenceOf (" ", false, false);
            const float size = std::clamp ((d.param == kClipDriveIdx ? 21.0f : 17.0f) * sc, 9.0f, 42.0f);
            g.setColour (satReadable (accent));
            g.setFont (monoFont (size).boldened());
            auto box = circle (face).reduced (1.0f, 0.0f);
            if (unit.isNotEmpty())
            {
                g.drawFittedText (number, box.withHeight (size * 1.2f).withCentre ({ c.x, c.y - size * 0.22f }).toNearestInt(), juce::Justification::centred, 1, 0.7f);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.5f * sc, 7.5f, 22.0f), Weight::semibold));
                g.drawText (unit, box.withHeight (15.0f * sc).withCentre ({ c.x, c.y + size * 0.72f }), juce::Justification::centred, false);
            }
            else
                g.drawFittedText (number, box.toNearestInt(), juce::Justification::centred, 1, 0.7f);

            if (s.hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawEllipse (circle (arc + 14.0f * sc), std::max (1.4f, 1.8f * sc));
            }
        }

        SoftClipperPresenter& presenter;
    };

    /** Arrow, Page, Home, End and Enter on a focused dial. */
    struct KnobKeys final : public juce::KeyListener
    {
        KnobKeys (SoftClipperPresenter& p, size_t i) : presenter (p), dial (i) {}
        bool keyPressed (const juce::KeyPress& k, juce::Component*) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                presenter.labels[dial]->beginEdit();
                return true;
            }
            return presenter.handleValueKey (dials[dial].param, k);
        }
        SoftClipperPresenter& presenter;
        size_t dial;
    };

    // ------------------------------------------------------------------ small controls
    /** Everything clickable that is not a dial: draws itself through `draw` and runs `action`. */
    struct Button final : public juce::Component, public juce::SettableTooltipClient
    {
        Button (const juce::String& title, const juce::String& tip, std::function<void (juce::Graphics&, Button&)> d, std::function<void()> a)
            : draw (std::move (d)), action (std::move (a))
        {
            setTitle (title);
            setTooltip (tip);
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::button,
                                                                 juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press, action));
        }
        void paint (juce::Graphics& g) override
        {
            draw (g, *this);
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.75f), 5.0f, 1.6f);
            }
        }
        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override { action(); }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k != juce::KeyPress::returnKey && k != juce::KeyPress::spaceKey)
                return false;
            action();
            return true;
        }
        std::function<void (juce::Graphics&, Button&)> draw;
        std::function<void()> action;
        bool hovered = false;
    };

    /** A dial's name; click it to type an exact value. */
    struct Label final : public juce::Component, public juce::SettableTooltipClient
    {
        Label (SoftClipperPresenter& p, int paramIndex) : presenter (p), param (paramIndex)
        {
            const juce::String name (p.spec (param).name);
            setTitle ("Edit " + name);
            setTooltip ("Click or press Enter to type an exact " + name + " value");
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }
        void paint (juce::Graphics& g) override
        {
            if (editor != nullptr)
                return;
            const auto r = getLocalBounds().toFloat();
            if (hovered || hasKeyboardFocus (false))
            {
                g.setColour (colour::controlHover.withAlpha (0.55f));
                g.fillRoundedRectangle (r.reduced (1.0f), 5.0f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.75f), 5.0f, 1.4f);
            }
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((presenter.isSmall() ? 16.0f : 14.5f) * presenter.scale, 9.5f, 29.0f), Weight::semibold));
            g.drawText (presenter.spec (param).name, r, juce::Justification::centred, true);
        }
        void resized() override
        {
            if (editor != nullptr)
                editor->setBounds (getLocalBounds().reduced (2, 1));
        }
        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override { beginEdit(); }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k != juce::KeyPress::returnKey && k != juce::KeyPress::spaceKey)
                return false;
            beginEdit();
            return true;
        }
        void beginEdit()
        {
            if (editor != nullptr)
                return;
            editor = std::make_unique<juce::TextEditor>();
            editor->setJustification (juce::Justification::centred);
            editor->setSelectAllWhenFocused (true);
            editor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            editor->setColour (juce::TextEditor::textColourId, colour::text);
            editor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            editor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            editor->setFont (monoFont (std::clamp (12.5f * presenter.scale, 9.5f, 20.0f)));
            editor->setText (PluginChrome::formatParamValue (presenter.spec (param), presenter.value (param)), false);
            editor->onReturnKey = [this] { endEdit (true); };
            editor->onEscapeKey = [this] { endEdit (false); };
            editor->onFocusLost = [this] { endEdit (true); };
            addAndMakeVisible (*editor);
            resized();
            editor->grabKeyboardFocus();
            repaint();
        }
        void endEdit (bool commit)
        {
            if (editor == nullptr || closing)
                return;
            const juce::ScopedValueSetter<bool> guard (closing, true);
            const auto text = editor->getText();
            // The editor is still on the stack here, so it goes away on the next message.
            editor->setVisible (false);
            juce::MessageManager::callAsync ([old = std::shared_ptr<juce::TextEditor> (std::move (editor))] {});
            if (commit)
                presenter.commitText (param, text);
            repaint();
        }
        SoftClipperPresenter& presenter;
        int param;
        bool hovered = false, closing = false;
        std::unique_ptr<juce::TextEditor> editor;
    };

    // ------------------------------------------------------------------ the picture
    struct Plot final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit Plot (SoftClipperPresenter& p) : presenter (p)
        {
            setTitle ("Clipping plot, Ceiling handle");
            setTooltip ("Drag up or down to set the Ceiling (Shift for precision, double-click to reset)");
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        [[nodiscard]] juce::Rectangle<float> area() const
        {
            const auto r = getLocalBounds().toFloat();
            const float x = presenter.sx, y = presenter.sy;
            return { r.getX() + 42.0f * x, r.getY() + 8.0f * y, std::max (20.0f, r.getWidth() - 56.0f * x), std::max (20.0f, r.getHeight() - 31.0f * y) };
        }
        [[nodiscard]] static float yFor (float db, juce::Rectangle<float> a)
        {
            return a.getBottom() - a.getHeight() * std::clamp ((db - minOutDb) / (maxOutDb - minOutDb), 0.0f, 1.0f);
        }
        [[nodiscard]] static float xFor (float db, juce::Rectangle<float> a)
        {
            return a.getX() + a.getWidth() * std::clamp ((db - minInDb) / (maxInDb - minInDb), 0.0f, 1.0f);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = presenter.scale;
            const auto r = getLocalBounds().toFloat();
            const auto a = area();
            const bool curve = presenter.viewMode == 0;
            const float radius = std::clamp (7.0f * s, 3.5f, 12.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, radius);
            g.setColour (satHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);

            g.setFont (monoFont (std::clamp ((presenter.isSmall() ? 12.5f : 11.5f) * s, 8.0f, 19.0f)));
            const auto label = [] (float db) { return db < 0.0f ? satUtf8Minus() + juce::String (juce::roundToInt (-db)) : db > 0.0f ? "+" + juce::String (juce::roundToInt (db)) : juce::String ("0"); };
            for (float db = maxOutDb; db >= minOutDb; db -= 6.0f)
            {
                const float y = yFor (db, a);
                const bool named = static_cast<int> (std::lround (db)) % 12 == 0;
                g.setColour (std::abs (db) < 0.1f ? satStroke() : satHairline());
                g.drawLine (a.getX(), y, a.getRight(), y, 1.0f);
                if (named)
                {
                    g.setColour (colour::textDim);
                    g.drawText (label (db), juce::Rectangle<float> (0.0f, y - 8.0f * s, a.getX() - 6.0f * presenter.sx, 16.0f * s), juce::Justification::centredRight, false);
                }
            }
            const auto below = [&] (float x, const juce::String& text, juce::Justification just)
            {
                const float w = 60.0f * presenter.sx;
                const float left = just.testFlags (juce::Justification::left) ? x : just.testFlags (juce::Justification::right) ? x - w : x - w * 0.5f;
                g.setColour (colour::textDim);
                g.drawText (text, juce::Rectangle<float> (left, a.getBottom() + 4.0f * presenter.sy, w, 15.0f * presenter.sy), just, false);
            };
            const auto side = [] (bool first, bool last) { return first ? juce::Justification::centredLeft : last ? juce::Justification::centredRight : juce::Justification::centred; };
            if (curve)
                for (float db = minInDb; db <= maxInDb; db += 6.0f)
                {
                    const float x = xFor (db, a);
                    g.setColour (std::abs (db) < 0.1f ? satStroke() : satHairline());
                    g.drawLine (x, a.getY(), x, a.getBottom(), 1.0f);
                    if (static_cast<int> (std::lround (db)) % 12 == 0)
                        below (x, label (db), side (db <= minInDb, false));
                }
            else
                for (int i = 0; i <= 3; ++i)
                {
                    const float x = a.getX() + a.getWidth() * static_cast<float> (i) / 3.0f;
                    g.setColour (satHairline());
                    g.drawLine (x, a.getY(), x, a.getBottom(), 1.0f);
                    below (x, i == 3 ? juce::String ("Now") : satUtf8Minus() + juce::String (3 - i) + " s", side (i == 0, i == 3));
                }

            {
                const juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (a.getSmallestIntegerContainer());
                if (curve) paintCurve (g, a); else paintHistory (g, a);
            }

            // The ceiling and its handle
            const float y = yFor (presenter.value (kClipCeilingIdx), a);
            const auto gold = satGold (! presenter.bypassed);
            const float dash[2] { std::max (2.5f, 4.0f * s), std::max (2.5f, 3.0f * s) };
            g.setColour (gold);
            g.drawDashedLine ({ a.getX(), y, a.getRight(), y }, dash, 2, std::max (1.0f, 1.4f * s));
            const float big = std::max (4.0f, 6.0f * s), small = std::max (1.8f, 2.8f * s), hx = a.getRight() - big - 4.0f * s;
            g.setColour (colour::canvas);
            g.fillEllipse (hx - big, y - big, big * 2.0f, big * 2.0f);
            g.setColour (gold);
            g.drawEllipse (hx - big, y - big, big * 2.0f, big * 2.0f, std::max (1.2f, 1.7f * s));
            g.fillEllipse (hx - small, y - small, small * 2.0f, small * 2.0f);

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.75f), radius, 1.6f);
            }
        }

        void paintCurve (juce::Graphics& g, juce::Rectangle<float> a) const
        {
            const float s = presenter.scale;
            const auto set = presenter.settings();
            const auto copper = satCopper (! presenter.bypassed);
            // Without clipping: the same drive, mix and output, with the shaper left out.
            juce::Path straight, shaped, shaved;
            constexpr int steps = 240;
            for (int i = 0; i <= steps; ++i)
            {
                const float in = minInDb + (maxInDb - minInDb) * static_cast<float> (i) / steps;
                const juce::Point<float> p (xFor (in, a), pointY (EffectEditor::softClipperOutputDb (in, set), a));
                const juce::Point<float> q (p.x, pointY (EffectEditor::softClipperUnclippedDb (in, set), a));
                if (i == 0) { shaped.startNewSubPath (p); straight.startNewSubPath (q); }
                else        { shaped.lineTo (p); straight.lineTo (q); }
            }
            shaved = shaped;
            for (int i = steps; i >= 0; --i)
            {
                const float in = minInDb + (maxInDb - minInDb) * static_cast<float> (i) / steps;
                shaved.lineTo (xFor (in, a), pointY (EffectEditor::softClipperUnclippedDb (in, set), a));
            }
            shaved.closeSubPath();
            g.setColour (copper.withAlpha (0.16f));
            g.fillPath (shaved);

            const float inDb = presenter.inputDb();
            if (inDb > minInDb && ! presenter.bypassed)
            {
                auto under = shaped;
                under.lineTo (a.getRight(), a.getBottom());
                under.lineTo (a.getX(), a.getBottom());
                under.closeSubPath();
                const juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (juce::Rectangle<float>::leftTopRightBottom (a.getX(), a.getY(), xFor (inDb, a), a.getBottom()).getSmallestIntegerContainer());
                g.setGradientFill ({ copper.withAlpha (0.55f), 0.0f, a.getY(), copper.withAlpha (0.08f), 0.0f, a.getBottom(), false });
                g.fillPath (under);
            }

            const float dash[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
            juce::Path dashed;
            juce::PathStrokeType (std::max (1.2f, 1.7f * s)).createDashedStroke (dashed, straight, dash, 2);
            g.setColour (satCyan (! presenter.bypassed));
            g.fillPath (dashed);
            g.setColour (copper);
            g.strokePath (shaped, juce::PathStrokeType (std::max (1.8f, 2.6f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            if (inDb > minInDb && ! presenter.bypassed)
            {
                const float r = std::clamp (4.8f * s, 3.0f, 9.0f), x = xFor (inDb, a), y = pointY (EffectEditor::softClipperOutputDb (inDb, set), a);
                g.setColour (colour::text);
                g.fillEllipse (x - r, y - r, r * 2.0f, r * 2.0f);
                g.setColour (copper);
                g.drawEllipse (x - r, y - r, r * 2.0f, r * 2.0f, std::max (1.2f, 1.8f * s));
            }
        }

        void paintHistory (juce::Graphics& g, juce::Rectangle<float> a) const
        {
            const auto set = presenter.settings();
            const int columns = std::max (8, juce::roundToInt (a.getWidth() / std::max (3.0f, 4.0f * presenter.scale)));
            const float pitch = a.getWidth() / static_cast<float> (columns), bar = std::max (1.0f, pitch * 0.72f);
            const double step = historySeconds / columns;
            const int probes = std::max (1, static_cast<int> (std::ceil (step / ui::LiveLevels::binSeconds)));
            const auto kept = satCyan (! presenter.bypassed), cut = satCopper (! presenter.bypassed);
            bool any = false;
            for (int i = 0; i < columns; ++i)
            {
                float in = 0.0f;
                for (int p = 0; p < probes; ++p)
                {
                    const double ago = step * (columns - 1 - i + static_cast<double> (p) / probes);
                    in = std::max ({ in, presenter.levels.inputAgo (ago, 0), presenter.levels.inputAgo (ago, 1) });
                }
                if (in <= 0.0f)
                    continue;
                const float driven = 20.0f * std::log10 (in) + set.driveDb;
                if (driven <= minOutDb)
                    continue;
                any = true;
                const float x = a.getX() + pitch * static_cast<float> (i) + (pitch - bar) * 0.5f;
                const float held = yFor (EffectEditor::softClipperShapedDb (driven, set), a), wanted = yFor (driven, a);
                g.setColour (kept.withMultipliedAlpha (0.62f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x, held, x + bar, a.getBottom()));
                if (held - wanted > 0.4f)
                {
                    g.setColour (cut);
                    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x, wanted, x + bar, held));
                }
            }
            if (! any)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (13.0f * presenter.scale, 9.0f, 20.0f), Weight::medium));
                g.drawText (presenter.bypassed ? "Bypassed" : "Play the song to see which peaks are clipped", a, juce::Justification::centred, true);
            }
        }

        [[nodiscard]] static float pointY (float db, juce::Rectangle<float> a)
        {
            // Not clamped, so lines leave the picture at their own angle.
            return a.getBottom() - a.getHeight() * (std::max (db, -90.0f) - minOutDb) / (maxOutDb - minOutDb);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            presenter.beginCeilingDrag();
            anchorY = e.position.y;
            anchorDb = presenter.value (kClipCeilingIdx);
            moved = false;
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! presenter.ceilingDrag.has_value() || (! moved && std::abs (e.position.y - anchorY) < 2.0f))
                return;
            moved = true;
            const float perPixel = (maxOutDb - minOutDb) / area().getHeight() * (e.mods.isShiftDown() ? 0.125f : 1.0f);
            anchorDb -= (e.position.y - anchorY) * perPixel;
            anchorY = e.position.y;
            presenter.dragCeilingTo (anchorDb);
        }
        void mouseUp (const juce::MouseEvent&) override { presenter.endCeilingDrag (false); }
        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            presenter.endCeilingDrag (false);
            presenter.setParam (kClipCeilingIdx, presenter.spec (kClipCeilingIdx).defaultValue);
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && presenter.ceilingDrag.has_value())
            {
                presenter.endCeilingDrag (true);
                return true;
            }
            return presenter.handleValueKey (kClipCeilingIdx, k);
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        SoftClipperPresenter& presenter;
        float anchorY = 0.0f, anchorDb = 0.0f;
        bool moved = false;
    };

    // ------------------------------------------------------------------ help
    struct HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (SoftClipperPresenter& p) : presenter (p)
        {
            setTitle ("Mr Soft clipper Help");
            setWantsKeyboardFocus (true);
            closeBtn.setTooltip ("Close help (Esc)");
            closeBtn.onClick = [this] { presenter.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);
            body.setMultiLine (true);
            body.setReadOnly (true);
            body.setCaretVisible (false);
            body.setPopupMenuEnabled (false);
            juce::String text;
            if (const auto* guide = guides::find ("mr-soft-clipper"))
            {
                text << juce::String::fromUTF8 (guide->summary.c_str()) << "\n\n";
                int n = 0;
                for (const auto& step : guide->steps)
                {
                    text << ++n << ". " << juce::String::fromUTF8 (step.title.c_str()) << "\n" << juce::String::fromUTF8 (step.body.c_str()) << "\n";
                    if (! step.hint.empty())
                        text << "Tip: " << juce::String::fromUTF8 (step.hint.c_str()) << "\n";
                    text << "\n";
                }
            }
            body.setText (text.trimEnd(), false);
            addAndMakeVisible (body);
        }
        void applyTheme()
        {
            body.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            body.setColour (juce::TextEditor::textColourId, colour::text);
            body.setColour (juce::TextEditor::outlineColourId, satHairline());
            body.applyColourToAllText (colour::text);
            body.applyFontToAllText (font (std::clamp (13.0f * presenter.scale, 10.0f, 18.0f), Weight::regular));
            repaint();
        }
        [[nodiscard]] juce::Rectangle<int> header() const
        {
            return getLocalBounds().reduced (std::max (10, juce::roundToInt (14.0f * presenter.scale)), std::max (6, juce::roundToInt (10.0f * presenter.scale)))
                .removeFromTop (std::max (22, juce::roundToInt (28.0f * presenter.scale)));
        }
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float radius = std::clamp (12.0f * presenter.scale, 6.0f, 18.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, radius);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.5f);
            g.setColour (colour::text);
            g.setFont (font (std::clamp (15.0f * presenter.scale, 11.0f, 22.0f), Weight::semibold));
            g.drawText ("Mr Soft clipper " + satUtf8Middot() + " Control Guide", header(), juce::Justification::centredLeft, true);
        }
        void resized() override
        {
            const auto h = header();
            closeBtn.setBounds (h.withLeft (h.getRight() - std::max (52, juce::roundToInt (68.0f * presenter.scale))));
            body.setBounds (h.getX(), h.getBottom() + 8, h.getWidth(), std::max (40, getHeight() - h.getBottom() - 8 - h.getY()));
            applyTheme();
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k != juce::KeyPress::escapeKey)
                return false;
            presenter.setHelpOpen (false);
            return true;
        }
        SoftClipperPresenter& presenter;
        juce::TextButton closeBtn { "Close" };
        juce::TextEditor body;
    };

    // ------------------------------------------------------------------ building
    explicit SoftClipperPresenter (EffectEditor& o) : owner (o), knobLnf (*this)
    {
        for (auto* c : owner.cells)
        {
            c->softClipperHostMode = true;
            c->toBack();
        }
        for (size_t i = 0; i < dials.size(); ++i)
        {
            auto& knob = cell (dials[i].param).knob;
            knob.setRotaryParameters (juce::degreesToRadians (221.0f), juce::degreesToRadians (499.0f), true);
            knob.setMouseDragSensitivity (162);
            knob.setWantsKeyboardFocus (true);
            knob.getProperties().set ("clipDial", static_cast<int> (i));
            knob.setLookAndFeel (&knobLnf);
            keys[i] = std::make_unique<KnobKeys> (*this, i);
            knob.addKeyListener (keys[i].get());
            knob.onValueChange = [this, before = knob.onValueChange, i]
            {
                if (before)
                    before();
                describe (i);
                plot.repaint();
            };
            labels[i] = std::make_unique<Label> (*this, dials[i].param);
            owner.addAndMakeVisible (*labels[i], 0);
        }
        cell (kClipOversampleIdx).setVisible (false);

        const auto tab = [this] (int mode, const char* name, const char* tip)
        {
            return std::make_unique<Button> (juce::String (name) + " view", tip,
                [this, mode, name] (juce::Graphics& g, Button& b)
                {
                    const auto r = b.getLocalBounds().toFloat();
                    const float radius = std::clamp (4.0f * scale, 2.5f, 8.0f);
                    const bool on = viewMode == mode;
                    if (on || b.hovered)
                    {
                        g.setColour (on ? colour::raised : colour::controlHover.withAlpha (0.45f));
                        g.fillRoundedRectangle (r, radius);
                    }
                    if (on)
                    {
                        g.setColour (colour::lineStrong);
                        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
                    }
                    g.setColour (on ? satReadable (satOutputAccent (! bypassed)) : colour::textDim);
                    g.setFont (font (std::clamp ((isSmall() ? 14.5f : 13.4f) * scale, 9.0f, 24.0f), Weight::semibold));
                    g.drawText (name, r, juce::Justification::centred, true);
                },
                [this, mode] { setViewMode (mode); });
        };
        tabs[0] = tab (0, "Curve", "How loud each level comes out");
        tabs[1] = tab (1, "Peaks", "The last three seconds, and what was clipped off");

        for (int i = 0; i < 2; ++i)
            sampling[static_cast<size_t> (i)] = std::make_unique<Button> (i == 0 ? "No oversampling" : "4x oversampling",
                i == 0 ? "1x direct: no added latency" : "4x oversampling: cleaner when driven hard, 16 samples of latency",
                [this, i] (juce::Graphics& g, Button& b)
                {
                    const bool on = oversampling() == (i == 1);
                    const auto r = b.getLocalBounds().toFloat();
                    const float radius = std::clamp (5.0f * scale, 2.5f, 9.0f);
                    if (on || b.hovered)
                    {
                        g.setColour (on ? colour::accent : colour::controlHover.withAlpha (0.45f));
                        g.fillRoundedRectangle (r, radius);
                    }
                    g.setColour (on ? colour::onAccent : colour::textDim);
                    g.setFont (font (std::clamp (16.0f * scale, 10.0f, 28.0f), Weight::semibold));
                    g.drawText ((i == 0 ? "1" : "4") + satUtf8Times(), r, juce::Justification::centred, false);
                },
                [this, i]
                {
                    if (oversampling() != (i == 1))
                        setParam (kClipOversampleIdx, static_cast<float> (i));
                });

        helpBtn = std::make_unique<Button> ("Help", "Open Mr Soft clipper control guide",
            [this] (juce::Graphics& g, Button& b)
            {
                const auto r = b.getLocalBounds().toFloat();
                const float radius = std::clamp (6.0f * scale, 3.0f, 10.0f);
                const bool open = isHelpOpen();
                g.setColour (open ? colour::accent : b.hovered ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r, radius);
                g.setColour (open ? colour::accent : colour::line);
                g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
                g.setColour (open ? colour::onAccent : colour::text);
                g.setFont (font (std::clamp (12.5f * scale, 8.5f, 20.0f), Weight::semibold));
                g.drawText ("Help", r, juce::Justification::centred, true);
            },
            [this] { setHelpOpen (! isHelpOpen()); });

        int order = 10;
        for (auto* c : std::initializer_list<juce::Component*> { tabs[0].get(), tabs[1].get(), &plot })
        {
            owner.addAndMakeVisible (*c, 0);
            c->setExplicitFocusOrder (order++);
        }
        for (size_t i = 0; i < dials.size(); ++i)
        {
            cell (dials[i].param).knob.setExplicitFocusOrder (order++);
            labels[i]->setExplicitFocusOrder (order++);
        }
        for (auto* c : std::initializer_list<juce::Component*> { sampling[0].get(), sampling[1].get(), helpBtn.get() })
        {
            owner.addAndMakeVisible (*c, 0);
            c->setExplicitFocusOrder (order++);
        }
        owner.addChildComponent (help, 0);
    }

    ~SoftClipperPresenter()
    {
        for (size_t i = 0; i < dials.size(); ++i)
        {
            auto& knob = cell (dials[i].param).knob;
            knob.removeKeyListener (keys[i].get());
            knob.setLookAndFeel (nullptr);
        }
    }

    // ------------------------------------------------------------------ values
    [[nodiscard]] Cell& cell (int param) const { return *owner.cells[param]; }
    [[nodiscard]] static const dsp::ParamSpec& spec (int param) { return dsp::paramSpecs (dsp::EffectType::softClipper)[static_cast<size_t> (param)]; }
    [[nodiscard]] float value (int param) const { return owner.readParam (spec (param).id, spec (param).defaultValue); }
    [[nodiscard]] bool oversampling() const { return value (kClipOversampleIdx) >= 0.5f; }
    [[nodiscard]] bool isSmall() const noexcept { return scale < 0.70f; }
    [[nodiscard]] bool isHelpOpen() const noexcept { return help.isVisible(); }
    [[nodiscard]] EffectEditor::SoftClipperSettings settings() const
    {
        return { value (kClipDriveIdx), value (kClipCeilingIdx), value (kClipSoftnessIdx), value (kClipOutputIdx), value (kClipMixIdx) };
    }
    [[nodiscard]] float inputDb() const noexcept
    {
        const float peak = std::max (levels.inputPeak (0), levels.inputPeak (1));
        return peak > 1.0e-6f ? 20.0f * std::log10 (peak) : -120.0f;
    }

    void gesture (int param, bool begin)
    {
        if (begin)
            owner.studio.checkpoint();
        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec (param).id, begin);
    }
    void write (int param, float v)
    {
        const auto& sp = spec (param);
        owner.edit ([&sp, v = std::clamp (v, sp.min, sp.max)] (model::Effect& e) { e.params[sp.id] = v; }, false);
    }
    void setParam (int param, float v)
    {
        gesture (param, true);
        write (param, v);
        gesture (param, false);
    }
    bool commitText (int param, const juce::String& text)
    {
        const auto t = text.trim().replace (satUtf8Minus(), "-");
        const auto number = t.retainCharacters ("+-.0123456789");
        if (! number.containsAnyOf ("0123456789"))
            return false;
        const bool percent = param == kClipSoftnessIdx || param == kClipMixIdx;
        setParam (param, number.getFloatValue() * (percent ? 0.01f : 1.0f));
        return true;
    }
    bool handleValueKey (int param, const juce::KeyPress& k)
    {
        const auto& sp = spec (param);
        const bool percent = param == kClipSoftnessIdx || param == kClipMixIdx;
        const float step = (percent ? 0.02f : 0.5f) * (k.getModifiers().isShiftDown() ? 0.2f : 1.0f);
        const auto code = k.getKeyCode();
        if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)       setParam (param, value (param) + step);
        else if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey) setParam (param, value (param) - step);
        else if (code == juce::KeyPress::pageUpKey)                                  setParam (param, value (param) + step * 10.0f);
        else if (code == juce::KeyPress::pageDownKey)                                setParam (param, value (param) - step * 10.0f);
        else if (code == juce::KeyPress::homeKey)                                    setParam (param, sp.min);
        else if (code == juce::KeyPress::endKey)                                     setParam (param, sp.max);
        else return false;
        return true;
    }

    void beginCeilingDrag()
    {
        endCeilingDrag (false);
        ceilingDrag = value (kClipCeilingIdx);
        gesture (kClipCeilingIdx, true);
    }
    void dragCeilingTo (float db)
    {
        if (ceilingDrag.has_value())
            write (kClipCeilingIdx, std::round (db * 10.0f) / 10.0f);
    }
    void endCeilingDrag (bool cancel)
    {
        if (! ceilingDrag.has_value())
            return;
        if (cancel)
            write (kClipCeilingIdx, *ceilingDrag);
        ceilingDrag.reset();
        gesture (kClipCeilingIdx, false);
    }

    void setViewMode (int mode)
    {
        viewMode = mode == 1 ? 1 : 0;
        for (auto& t : tabs)
            t->repaint();
        plot.repaint();
        owner.repaint();
    }
    void setHelpOpen (bool open)
    {
        if (open && owner.isControlsDrawerOpen())
            owner.setControlsDrawerOpen (false);
        help.setVisible (open);
        if (open)
        {
            help.toFront (true);
            help.grabKeyboardFocus();
        }
        helpBtn->repaint();
    }

    /** Names and tooltips read aloud with the current value. */
    void describe (size_t i)
    {
        const auto& sp = spec (dials[i].param);
        const auto text = PluginChrome::formatParamValue (sp, value (dials[i].param));
        auto& knob = cell (dials[i].param).knob;
        knob.setTitle (juce::String (sp.name) + ": " + text);
        knob.setTooltip (juce::String (sp.name) + " (" + text + "). Drag, Shift for precision, double-click to reset");
    }

    // ------------------------------------------------------------------ updates
    void refreshFromModel()
    {
        const auto* e = owner.effect();
        bypassed = e != nullptr && e->bypassed;
        for (size_t i = 0; i < dials.size(); ++i)
            describe (i);
        for (auto& b : sampling)
            b->repaint();
        for (auto& t : tabs)
            t->repaint();
        plot.repaint();
    }

    void onTimerTick()
    {
        const auto* fx = owner.studio.player().builtInEffect (owner.effectId);
        const float now = fx != nullptr && ! bypassed && std::isfinite (fx->gainReductionDb()) ? fx->gainReductionDb() : 0.0f;
        const float before = clippedDb;
        clippedDb = now < clippedDb || setup::reducedMotionEnabled() ? now : clippedDb + (now - clippedDb) * 0.2f;
        if (clippedDb > -0.05f)
            clippedDb = 0.0f;

        const bool metersBefore = levels.hasBeenLive();
        const bool moved = levels.update (fx, owner.studio.player().sampleRateInUse(), historySeconds);
        if (metersBefore != levels.hasBeenLive())
            layout (owner.getLocalBounds(), owner.currentScale());
        if (moved)
            plot.repaint();
        if (moved || std::abs (before - clippedDb) > 0.01f)
            owner.repaint (upperDeck());

        bool automated = false;
        if (const auto ch = owner.channel(); ch >= 0)
            for (auto* c : owner.cells)
                if (const auto v = owner.studio.automatedValue (model::AutomationTarget::effectParam, ch, owner.effectId, c->spec.id))
                {
                    c->setValue (*v);
                    automated = true;
                }
        if (automated)
            refreshFromModel();
    }

    void lookAndFeelChanged()
    {
        for (size_t i = 0; i < dials.size(); ++i)
            cell (dials[i].param).knob.setLookAndFeel (&knobLnf);
        help.applyTheme();
    }

    // ------------------------------------------------------------------ layout and paint
    [[nodiscard]] juce::Rectangle<float> at (float x, float y, float w, float h) const
    {
        return { origin.x + x * sx, origin.y + y * sy, w * sx, h * sy };
    }
    [[nodiscard]] juce::Rectangle<int> upperDeck() const { return at (12.0f, 78.0f, 936.0f, 205.0f).getSmallestIntegerContainer(); }

    void layout (juce::Rectangle<int> bounds, float newScale)
    {
        scale = newScale;
        origin = bounds.getPosition().toFloat();
        sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
        sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
        const auto box = [this] (float x, float y, float w, float h) { return at (x, y, w, h).toNearestInt(); };
        const bool meters = levels.hasBeenLive();
        const float left = meters ? 75.0f : 24.0f;
        tabs[0]->setBounds (box (left + 3.0f, 88.0f, 90.0f, 23.0f));
        tabs[1]->setBounds (box (left + 95.0f, 88.0f, 90.0f, 23.0f));
        plot.setBounds (box (left, 119.0f, meters ? 805.0f : 912.0f, 158.0f));
        for (size_t i = 0; i < dials.size(); ++i)
        {
            const float half = dials[i].radius + 16.0f;
            cell (dials[i].param).setBounds (box (dials[i].cx - half, dialY - half, half * 2.0f, half * 2.0f));
            labels[i]->setBounds (box (dials[i].cx - 52.0f, labelY - 12.0f, 104.0f, 24.0f));
        }
        sampling[0]->setBounds (box (788.0f, 338.0f, 68.0f, 30.0f));
        sampling[1]->setBounds (box (856.0f, 338.0f, 68.0f, 30.0f));

        // Left of the footer's family label and zoom, as in the other editors.
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * sy));
        const int footY = bounds.getBottom() - footH - std::max (2, juce::roundToInt (6.0f * sy));
        const int btnH = std::clamp (juce::roundToInt (28.0f * sy), 19, 32);
        const int right = bounds.getRight() - std::max (8, juce::roundToInt (12.0f * sx)) - std::clamp (juce::roundToInt (20.0f * sy), 14, 24)
                        - std::clamp (juce::roundToInt (56.0f * sx), 42, 72) - 8 - std::clamp (juce::roundToInt (78.0f * sx), 52, 104) - 6;
        const int helpW = std::clamp (juce::roundToInt (68.0f * sx), 44, 96);
        helpBtn->setBounds (right - helpW - 6, footY + (footH - btnH) / 2, helpW, btnH);

        help.setBounds (owner.chrome->contentArea (bounds, scale).reduced (std::max (8, juce::roundToInt (18.0f * sx)), std::max (6, juce::roundToInt (10.0f * sy))));
    }

    void paintMeter (juce::Graphics& g, float centre, const char* title, float left, float right) const
    {
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (12.2f * scale, 8.5f, 20.0f), Weight::semibold));
        g.drawText (title, at (centre - 24.0f, 92.0f, 48.0f, 18.0f), juce::Justification::centred, false);
        const auto whole = at (centre, 126.0f, 9.0f, 128.0f);
        juce::ColourGradient fill (colour::danger, 0.0f, whole.getY(), satCyan (true), 0.0f, whole.getBottom(), false);
        fill.addColour (0.12, satGold (true));
        fill.addColour (0.29, colour::accent);
        const std::array<float, 2> peaks { left, right };
        for (size_t ch = 0; ch < 2; ++ch)
        {
            const auto bar = at (centre + 13.0f * static_cast<float> (ch) - 11.0f, 126.0f, 9.0f, 128.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (bar, std::max (1.0f, 2.0f * scale));
            g.setColour (satHairline());
            g.drawRoundedRectangle (bar, std::max (1.0f, 2.0f * scale), 1.0f);
            const float db = peaks[ch] > 1.0e-6f ? 20.0f * std::log10 (peaks[ch]) : -120.0f;
            const float h = bar.getHeight() * std::clamp ((db + 54.0f) / 60.0f, 0.0f, 1.0f);
            if (h > 0.5f)
            {
                if (bypassed) g.setColour (colour::textDim.withAlpha (0.55f)); else g.setGradientFill (fill);
                g.fillRect (bar.withTop (bar.getBottom() - h));
            }
            g.setColour (colour::canvas);
            for (int i = 1; i < 32; ++i)
                g.fillRect (bar.getX(), bar.getY() + bar.getHeight() * static_cast<float> (i) / 32.0f, bar.getWidth(), std::max (0.5f, 0.84f * sy));
            const float zero = bar.getBottom() - bar.getHeight() * 54.0f / 60.0f;
            g.setColour (colour::danger);
            g.drawLine (bar.getX() - sx, zero, bar.getRight() + sx, zero, std::max (1.0f, 1.25f * scale));
        }
        const float peak = std::max (left, right);
        g.setColour (peak > 1.0f ? colour::danger : colour::text);
        g.setFont (monoFont (std::clamp (12.4f * scale, 8.5f, 20.0f)).boldened());
        g.drawText (EffectEditor::formatSaturatorPeakDb (peak), at (centre - 28.0f, 261.0f, 56.0f, 18.0f), juce::Justification::centred, false);
    }

    void paint (juce::Graphics& g) const
    {
        const bool meters = levels.hasBeenLive();
        const auto panel = [&] (juce::Rectangle<float> r)
        {
            const float radius = std::clamp (11.0f * scale, 6.0f, 18.0f);
            g.setGradientFill ({ colour::panel.interpolatedWith (colour::text, 0.05f), 0.0f, r.getY(), colour::panel.interpolatedWith (colour::canvas, 0.12f), 0.0f, r.getBottom(), false });
            g.fillRoundedRectangle (r, radius);
            g.setColour (satHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
        };
        panel (at (12.0f, 78.0f, 936.0f, 205.0f));
        panel (at (12.0f, 291.0f, 936.0f, 165.0f));

        const float left = meters ? 75.0f : 24.0f, right = meters ? 880.0f : 936.0f;
        const auto well = [&] (juce::Rectangle<float> r)
        {
            const float radius = std::clamp (6.0f * scale, 3.0f, 10.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, radius);
            g.setColour (satStroke());
            g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
        };
        well (at (left, 85.0f, 188.0f, 29.0f));
        well (at (785.0f, 335.0f, 142.0f, 36.0f));

        // What the two colours mean
        const auto copper = satCopper (! bypassed), cyan = satCyan (! bypassed);
        const std::array<std::pair<const char*, juce::Colour>, 2> key { viewMode == 0
            ? std::array<std::pair<const char*, juce::Colour>, 2> { { { "Unclipped", cyan }, { "Clipped", copper } } }
            : std::array<std::pair<const char*, juce::Colour>, 2> { { { "Kept", cyan }, { "Clipped off", copper } } } };
        g.setFont (font (std::clamp ((isSmall() ? 14.5f : 13.2f) * scale, 9.0f, 22.0f), Weight::semibold));
        for (size_t i = 0; i < key.size(); ++i)
        {
            const float x = left + 212.0f + 126.0f * static_cast<float> (i);
            const auto line = at (x, 98.8f, 22.0f, 2.4f);
            g.setColour (key[i].second);
            if (viewMode == 0 && i == 0)
            {
                const float dash[2] { std::max (3.0f, 5.0f * scale), std::max (2.0f, 4.0f * scale) };
                g.drawDashedLine ({ line.getX(), line.getCentreY(), line.getRight(), line.getCentreY() }, dash, 2, std::max (1.5f, 2.3f * scale));
            }
            else
                g.fillRect (line.withHeight (std::max (1.5f, line.getHeight())));
            g.setColour (colour::text);
            g.drawText (key[i].first, at (x + 29.0f, 88.0f, 96.0f, 24.0f), juce::Justification::centredLeft, true);
        }

        // Measured by the effect: the deepest cut of the latest moment
        g.setColour (colour::textDim);
        g.drawText ("Clipping", at (right - 190.0f, 88.0f, 96.0f, 24.0f), juce::Justification::centredRight, true);
        g.setColour (clippedDb < 0.0f ? satReadable (copper) : colour::textDim);
        g.setFont (monoFont (std::clamp (14.0f * scale, 9.5f, 22.0f)).boldened());
        g.drawText (clippedDb < 0.0f ? satUtf8Minus() + juce::String (-clippedDb, 1) + " dB" : juce::String ("0.0 dB"),
                    at (right - 88.0f, 88.0f, 84.0f, 24.0f), juce::Justification::centredRight, true);

        if (meters)
        {
            paintMeter (g, 45.0f, "IN", levels.inputPeak (0), levels.inputPeak (1));
            paintMeter (g, 915.0f, "OUT", levels.outputPeak (0), levels.outputPeak (1));
        }

        if (! isSmall())
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * scale, 8.0f, 19.0f), Weight::semibold));
            for (const auto& d : dials)
            {
                const float y = dialY + d.radius * 0.81f, out = d.radius + 13.0f;
                g.drawText (juce::String (d.low).replace ("-", satUtf8Minus()), at (d.cx - out - 20.0f, y, 40.0f, 18.0f), juce::Justification::centred, false);
                g.drawText (d.high, at (d.cx + out - 20.0f, y, 40.0f, 18.0f), juce::Justification::centred, false);
            }
        }

        g.setColour (satHairline());
        g.fillRect (at (762.0f, 306.0f, 1.0f, 135.0f).withWidth (1.0f));
        g.fillRect (at (795.0f, 387.0f, 122.0f, 1.0f).withHeight (1.0f));
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((isSmall() ? 15.2f : 14.2f) * scale, 9.5f, 24.0f), Weight::semibold));
        g.drawText ("Oversampling", at (776.0f, 304.0f, 160.0f, 24.0f), juce::Justification::centred, true);
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (13.0f * scale, 9.0f, 21.0f), Weight::medium));
        g.drawText ("Latency", at (776.0f, 394.0f, 160.0f, 22.0f), juce::Justification::centred, false);
        g.setColour (satReadable (satOutputAccent (! bypassed)));
        g.setFont (monoFont (std::clamp (14.0f * scale, 9.5f, 22.0f)).boldened());
        g.drawText (oversampling() ? "16 samples" : "0 samples", at (776.0f, 418.0f, 160.0f, 24.0f), juce::Justification::centred, false);
    }

    EffectEditor& owner;
    KnobLnf knobLnf;
    ui::LiveLevels levels;
    std::array<std::unique_ptr<KnobKeys>, 5> keys;
    std::array<std::unique_ptr<Label>, 5> labels;
    std::array<std::unique_ptr<Button>, 2> tabs, sampling;
    std::unique_ptr<Button> helpBtn;
    Plot plot { *this };
    HelpOverlay help { *this };

    int viewMode = 0;   // 0 Curve, 1 Peaks (display only)
    bool bypassed = false;
    float clippedDb = 0.0f;
    std::optional<float> ceilingDrag;   // the value before the drag
    juce::Point<float> origin;
    float scale = 1.0f, sx = 1.0f, sy = 1.0f;
};
