#include "LookAndFeel.h"

namespace ms::ui
{
    StudioLookAndFeel::StudioLookAndFeel()
    {
        applyTokens();
    }

    void StudioLookAndFeel::applyTokens()
    {
        auto scheme = currentLook().dark ? LookAndFeel_V4::getDarkColourScheme() : LookAndFeel_V4::getLightColourScheme();
        scheme.setUIColour (ColourScheme::windowBackground, colour::panel);
        scheme.setUIColour (ColourScheme::widgetBackground, colour::control);
        scheme.setUIColour (ColourScheme::menuBackground, colour::raised);
        scheme.setUIColour (ColourScheme::outline, colour::line);
        scheme.setUIColour (ColourScheme::defaultText, colour::text);
        scheme.setUIColour (ColourScheme::defaultFill, colour::accent);
        scheme.setUIColour (ColourScheme::highlightedText, colour::text);
        scheme.setUIColour (ColourScheme::highlightedFill, colour::accentSoft);
        scheme.setUIColour (ColourScheme::menuText, colour::text);
        setColourScheme (scheme);

        setColour (juce::ResizableWindow::backgroundColourId, colour::panel);
        setColour (juce::DocumentWindow::textColourId, colour::text);
        setColour (juce::TextButton::buttonColourId, colour::control);
        setColour (juce::TextButton::buttonOnColourId, colour::accent);
        setColour (juce::TextButton::textColourOffId, colour::text);
        setColour (juce::TextButton::textColourOnId, colour::onAccent);
        setColour (juce::ComboBox::backgroundColourId, colour::control);
        setColour (juce::ComboBox::outlineColourId, colour::hairline);
        setColour (juce::ComboBox::textColourId, colour::text);
        setColour (juce::ComboBox::arrowColourId, colour::textDim);
        setColour (juce::Label::textColourId, colour::text);
        setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        setColour (juce::TextEditor::textColourId, colour::text);
        setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
        setColour (juce::TextEditor::outlineColourId, colour::hairline);
        setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        setColour (juce::CaretComponent::caretColourId, colour::accent);
        setColour (juce::PopupMenu::backgroundColourId, colour::raised);
        setColour (juce::PopupMenu::textColourId, colour::text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, colour::controlHover);
        setColour (juce::PopupMenu::highlightedTextColourId, colour::text);
        setColour (juce::ScrollBar::thumbColourId, colour::lineStrong);
        setColour (juce::Slider::thumbColourId, colour::text);
        setColour (juce::Slider::trackColourId, colour::accent);
        setColour (juce::Slider::rotarySliderFillColourId, colour::accent);
        setColour (juce::Slider::rotarySliderOutlineColourId, colour::control);
        setColour (juce::Slider::textBoxTextColourId, colour::text);
        setColour (juce::Slider::textBoxBackgroundColourId, colour::canvas);
        setColour (juce::Slider::textBoxOutlineColourId, colour::hairline);
        setColour (juce::ListBox::backgroundColourId, colour::panel);
        setColour (juce::ListBox::textColourId, colour::text);
        setColour (juce::ToggleButton::textColourId, colour::text);
        setColour (juce::ToggleButton::tickColourId, colour::accent);
        setColour (juce::ToggleButton::tickDisabledColourId, colour::textFaint);
        setColour (juce::TooltipWindow::backgroundColourId, colour::raised);
        setColour (juce::TooltipWindow::textColourId, colour::text);
        setColour (juce::AlertWindow::backgroundColourId, colour::raised);
        setColour (juce::AlertWindow::textColourId, colour::text);
        setColour (juce::AlertWindow::outlineColourId, colour::line);
        setColour (juce::GroupComponent::outlineColourId, colour::line);
        setColour (juce::GroupComponent::textColourId, colour::textDim);
        setColour (juce::TreeView::backgroundColourId, colour::panel);
        setColour (juce::TreeView::selectedItemBackgroundColourId, colour::accentSoft);
        setColour (juce::DirectoryContentsDisplayComponent::highlightColourId, colour::accentSoft);
        setColour (juce::DirectoryContentsDisplayComponent::textColourId, colour::text);
        setColour (juce::FileChooserDialogBox::titleTextColourId, colour::text);
    }

    juce::Typeface::Ptr StudioLookAndFeel::getTypefaceForFont (const juce::Font& f)
    {
        if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
            return font (f.getHeight(), f.isBold() ? Weight::semibold : Weight::regular).getTypefacePtr();
        return LookAndFeel_V4::getTypefaceForFont (f);
    }

    void StudioLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base,
                                                  bool highlighted, bool down)
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const bool on = b.getToggleState();
        auto fill = on ? b.findColour (juce::TextButton::buttonOnColourId) : base;

        if (! on)
            fill = down ? colour::controlDown : highlighted ? colour::controlHover : fill;
        else if (highlighted)
            fill = fill.brighter (0.08f);

        if (! b.isEnabled())
            fill = fill.withMultipliedAlpha (0.5f);

        g.setColour (fill);
        g.fillRoundedRectangle (r, size::radius);
        g.setColour (on ? fill.brighter (0.15f) : colour::hairline.brighter (0.1f));
        g.drawRoundedRectangle (r, size::radius, 1.0f);
    }

    juce::Font StudioLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
    {
        return font (std::min (type::body, static_cast<float> (buttonHeight) * 0.5f), Weight::medium);
    }

    void StudioLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool)
    {
        auto r = b.getLocalBounds().toFloat();
        const auto boxSize = 16.0f;
        auto box = r.removeFromLeft (boxSize + 8.0f).withSizeKeepingCentre (boxSize, boxSize);
        const bool on = b.getToggleState();

        g.setColour (on ? colour::accent : highlighted ? colour::controlHover : colour::control);
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (on ? colour::accent.brighter (0.2f) : colour::line);
        g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);

        if (on)
        {
            juce::Path tick;
            tick.startNewSubPath (box.getX() + 4.0f, box.getCentreY());
            tick.lineTo (box.getX() + 7.0f, box.getBottom() - 4.5f);
            tick.lineTo (box.getRight() - 4.0f, box.getY() + 4.5f);
            g.setColour (colour::onAccent);
            g.strokePath (tick, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        g.setColour (b.isEnabled() ? colour::text : colour::textFaint);
        g.setFont (font (type::body));
        g.drawText (b.getButtonText(), r, juce::Justification::centredLeft);
    }

    void StudioLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                              float start, float end, juce::Slider& s)
    {
        const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
        const auto diameter = std::min (bounds.getWidth(), bounds.getHeight()) - 4.0f;
        const auto centre = bounds.getCentre();
        const auto radius = diameter * 0.5f;
        const auto angle = start + pos * (end - start);
        const auto stroke = std::clamp (diameter * 0.068f, 2.2f, 4.2f);

        // Exact v5 knob standard: 17 radial tick marks (5 thicker major + 12 minor) around dial perimeter
        if (diameter >= 32.0f)
        {
            constexpr int tickIntervals = 16; // 17 marks total: 0..16, major at 0, 4, 8, 12, 16
            const float tickOuter = radius;
            for (int i = 0; i <= tickIntervals; ++i)
            {
                const bool major = (i % 4 == 0);
                const float frac = static_cast<float> (i) / static_cast<float> (tickIntervals);
                const float ta = start + frac * (end - start);
                const float tickInner = tickOuter - (major ? std::max (3.5f, diameter * 0.065f) : std::max (2.0f, diameter * 0.036f));
                g.setColour (major ? colour::textDim : colour::lineStrong);
                g.drawLine ({ centre.getPointOnCircumference (tickInner, ta),
                              centre.getPointOnCircumference (tickOuter, ta) },
                            major ? 1.45f : 0.95f);
            }
        }

        const float arcRadius = (diameter >= 32.0f ? radius - std::max (4.5f, diameter * 0.085f) : radius) - stroke * 0.5f;

        // Track arc (colour::lineStrong per v5 standard)
        juce::Path track;
        track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, start, end, true);
        g.setColour (colour::lineStrong);
        g.strokePath (track, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Value arc: zero-anchored for bipolar ranges (min < 0 && max > 0), start-anchored otherwise.
        const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
        const float zeroProp = bipolar ? static_cast<float> (juce::jlimit (0.0, 1.0, s.valueToProportionOfLength (0.0))) : 0.0f;
        const auto from = bipolar ? (start + zeroProp * (end - start)) : start;
        if (std::abs (angle - from) > 0.01f)
        {
            juce::Path value;
            value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                                 std::min (from, angle), std::max (from, angle), true);
            g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId));
            g.strokePath (value, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Subtle recessed drop + metallic rim + knob cap
        const auto capRadius = std::max (4.0f, arcRadius - stroke * 0.5f - 2.4f);
        g.setColour (colour::canvas);
        g.fillEllipse (juce::Rectangle<float> (capRadius * 2.06f, capRadius * 2.06f).withCentre (centre.translated (0.0f, 1.2f)));
        g.setColour (colour::control);
        g.fillEllipse (juce::Rectangle<float> (capRadius * 2.0f, capRadius * 2.0f).withCentre (centre));
        g.setColour (s.hasKeyboardFocus (false) ? colour::accent : colour::line);
        g.drawEllipse (juce::Rectangle<float> (capRadius * 2.0f, capRadius * 2.0f).withCentre (centre),
                       s.hasKeyboardFocus (false) ? 1.6f : 1.0f);

        // Clean high-contrast pointer on cap + circular endpoint dot on value ring
        const auto pointerStart = centre.getPointOnCircumference (capRadius * 0.38f, angle);
        const auto pointerEnd = centre.getPointOnCircumference (capRadius * 0.88f, angle);
        g.setColour (colour::text);
        g.drawLine ({ pointerStart, pointerEnd }, std::clamp (diameter * 0.042f, 1.6f, 2.8f));

        if (diameter >= 30.0f)
        {
            const auto dotPt = centre.getPointOnCircumference (arcRadius, angle);
            const float dotR = std::clamp (stroke * 0.78f, 2.2f, 3.4f);
            g.setColour (colour::text);
            g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
            g.setColour (colour::raised);
            g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), 1.1f);
        }
    }

    void StudioLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                              juce::Slider::SliderStyle style, juce::Slider& s)
    {
        const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();

        if (style == juce::Slider::LinearVertical)
        {
            // Mixer fader: slot, unity mark, cap.
            const auto slot = juce::Rectangle<float> (4.0f, bounds.getHeight()).withCentre (bounds.getCentre());
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (slot, 2.0f);

            const auto filled = slot.withTop (pos);
            g.setColour (s.findColour (juce::Slider::trackColourId).withAlpha (0.9f));
            g.fillRoundedRectangle (filled, 2.0f);

            const auto cap = juce::Rectangle<float> (std::min (bounds.getWidth(), 30.0f), 14.0f).withCentre ({ bounds.getCentreX(), pos });
            g.setColour (colour::controlDown);
            g.fillRoundedRectangle (cap, 3.0f);
            g.setColour (colour::lineStrong.brighter (0.2f));
            g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (colour::text);
            g.fillRect (cap.withSizeKeepingCentre (cap.getWidth() - 10.0f, 1.5f));
            return;
        }

        if (style == juce::Slider::LinearHorizontal || style == juce::Slider::LinearBar)
        {
            const auto slot = juce::Rectangle<float> (bounds.getWidth(), 4.0f).withCentre (bounds.getCentre());
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (slot, 2.0f);
            g.setColour (s.findColour (juce::Slider::trackColourId));
            g.fillRoundedRectangle (slot.withRight (pos), 2.0f);
            g.setColour (colour::text);
            g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ pos, bounds.getCentreY() }));
            return;
        }

        LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, 0.0f, 0.0f, style, s);
    }

    juce::Label* StudioLookAndFeel::createSliderTextBox (juce::Slider& s)
    {
        auto* label = LookAndFeel_V4::createSliderTextBox (s);
        label->setFont (monoFont (type::caption));
        label->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
        label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
        return label;
    }

    void StudioLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
    {
        const auto r = juce::Rectangle<int> (w, h).toFloat().reduced (0.5f);
        g.setColour (box.isMouseOver (true) ? colour::controlHover : colour::control);
        g.fillRoundedRectangle (r, size::radius);
        g.setColour (box.hasKeyboardFocus (false) ? colour::accent : colour::hairline.brighter (0.1f));
        g.drawRoundedRectangle (r, size::radius, 1.0f);

        juce::Path arrow;
        const auto cx = static_cast<float> (w) - 14.0f;
        const auto cy = static_cast<float> (h) * 0.5f;
        arrow.startNewSubPath (cx - 4.0f, cy - 2.0f);
        arrow.lineTo (cx, cy + 2.0f);
        arrow.lineTo (cx + 4.0f, cy - 2.0f);
        g.setColour (colour::textDim);
        g.strokePath (arrow, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void StudioLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
    {
        label.setBounds (8, 1, box.getWidth() - 28, box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
    }

    void StudioLookAndFeel::drawMenuBarBackground (juce::Graphics& g, int w, int h, bool, juce::MenuBarComponent&)
    {
        g.fillAll (colour::panel);
        g.setColour (colour::hairline);
        g.fillRect (0, h - 1, w, 1);
    }

    void StudioLookAndFeel::drawMenuBarItem (juce::Graphics& g, int w, int h, int index, const juce::String& text, bool over,
                                             bool open, bool, juce::MenuBarComponent& bar)
    {
        if (open || over)
        {
            g.setColour (open ? colour::controlDown : colour::controlHover);
            g.fillRoundedRectangle (juce::Rectangle<float> (0.0f, 2.0f, static_cast<float> (w), static_cast<float> (h - 4)), 4.0f);
        }
        g.setColour (open || over ? colour::text : colour::textDim);
        g.setFont (getMenuBarFont (bar, index, text));
        g.drawText (text, 0, 0, w, h, juce::Justification::centred, false);
    }

    void StudioLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
    {
        g.fillAll (colour::raised);
        g.setColour (colour::line);
        g.drawRect (0, 0, w, h);
    }

    void StudioLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool separator, bool active,
                                               bool highlighted, bool ticked, bool hasSub, const juce::String& text,
                                               const juce::String& shortcut, const juce::Drawable*, const juce::Colour*)
    {
        if (separator)
        {
            g.setColour (colour::hairline);
            g.fillRect (area.withSizeKeepingCentre (area.getWidth() - 16, 1));
            return;
        }

        auto r = area.reduced (4, 1);
        if (highlighted && active)
        {
            g.setColour (colour::controlHover);
            g.fillRoundedRectangle (r.toFloat(), 4.0f);
        }

        auto textArea = r.reduced (10, 0);
        auto tickArea = textArea.removeFromLeft (16);
        if (ticked)
        {
            g.setColour (colour::accent);
            g.fillEllipse (tickArea.toFloat().withSizeKeepingCentre (6.0f, 6.0f));
        }

        g.setColour (active ? colour::text : colour::textFaint);
        g.setFont (font (type::body));
        g.drawText (text, textArea, juce::Justification::centredLeft);

        if (shortcut.isNotEmpty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::label));
            g.drawText (shortcut, textArea, juce::Justification::centredRight);
        }

        if (hasSub)
        {
            juce::Path arrow;
            const auto cx = static_cast<float> (textArea.getRight()) - 4.0f;
            const auto cy = static_cast<float> (textArea.getCentreY());
            arrow.startNewSubPath (cx - 2.0f, cy - 4.0f);
            arrow.lineTo (cx + 2.0f, cy);
            arrow.lineTo (cx - 2.0f, cy + 4.0f);
            g.setColour (colour::textDim);
            g.strokePath (arrow, juce::PathStrokeType (1.5f));
        }
    }

    void StudioLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                                           int thumbStart, int thumbSize, bool over, bool down)
    {
        juce::Rectangle<float> thumb = vertical ? juce::Rectangle<int> (x, thumbStart, w, thumbSize).toFloat()
                                                : juce::Rectangle<int> (thumbStart, y, thumbSize, h).toFloat();
        thumb = thumb.reduced (vertical ? 2.5f : 1.0f, vertical ? 1.0f : 2.5f);
        g.setColour (down ? colour::textFaint : over ? colour::lineStrong.brighter (0.2f) : colour::lineStrong);
        g.fillRoundedRectangle (thumb, std::min (thumb.getWidth(), thumb.getHeight()) * 0.5f);
    }

    void StudioLookAndFeel::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor&)
    {
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (juce::Rectangle<int> (w, h).toFloat(), size::radiusSmall);
    }

    void StudioLookAndFeel::drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& editor)
    {
        g.setColour (editor.hasKeyboardFocus (true) ? colour::accent : colour::hairline);
        g.drawRoundedRectangle (juce::Rectangle<int> (w, h).toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
    }

    juce::Rectangle<int> StudioLookAndFeel::getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent)
    {
        const auto f = font (type::label);
        const auto w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, text)) + 20;
        const auto h = 26;
        return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 12,
                                     pos.y > parent.getCentreY() ? pos.y - (h + 8) : pos.y + 16, w, h)
            .constrainedWithin (parent);
    }

    void StudioLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int w, int h)
    {
        const auto r = juce::Rectangle<int> (w, h).toFloat();
        g.setColour (colour::raised.brighter (0.05f));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        g.setColour (colour::text);
        g.setFont (font (type::label));
        g.drawText (text, r.reduced (10.0f, 0.0f), juce::Justification::centredLeft);
    }

    void StudioLookAndFeel::drawStretchableLayoutResizerBar (juce::Graphics& g, int w, int h, bool vertical, bool over, bool dragging)
    {
        g.fillAll (colour::canvas);
        g.setColour (dragging ? colour::accent : over ? colour::lineStrong : colour::hairline);
        if (vertical)
            g.fillRect (w / 2, 0, 1, h);
        else
            g.fillRect (0, h / 2, w, 1);
    }
}
