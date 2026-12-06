#include "Theme.h"

#include <BinaryData.h>

namespace ms::ui
{
    namespace
    {
        struct Typefaces
        {
            juce::Typeface::Ptr regular, medium, semibold, mono;

            Typefaces()
            {
                regular  = juce::Typeface::createSystemTypefaceFor (BinaryData::InterRegular_ttf, BinaryData::InterRegular_ttfSize);
                medium   = juce::Typeface::createSystemTypefaceFor (BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
                semibold = juce::Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize);
                mono     = juce::Typeface::createSystemTypefaceFor (BinaryData::JetBrainsMonoMedium_ttf, BinaryData::JetBrainsMonoMedium_ttfSize);
            }
        };

        Typefaces& typefaces()
        {
            static Typefaces t;
            return t;
        }
    }

    juce::Font font (float height, Weight weight)
    {
        auto& t = typefaces();
        auto tf = weight == Weight::semibold ? t.semibold : weight == Weight::medium ? t.medium : t.regular;
        return juce::Font (juce::FontOptions (tf).withHeight (height));
    }

    juce::Font monoFont (float height)
    {
        return juce::Font (juce::FontOptions (typefaces().mono).withHeight (height));
    }

    void drawPanelHeader (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title)
    {
        g.setColour (colour::raised);
        g.fillRect (area);
        g.setColour (colour::hairline);
        g.fillRect (area.removeFromBottom (1));
        g.setColour (colour::textDim);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText (title.toUpperCase(), area.reduced (space::md, 0), juce::Justification::centredLeft);
    }

    void drawSunkenField (juce::Graphics& g, juce::Rectangle<float> area)
    {
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (area, size::radius);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (area.reduced (0.5f), size::radius, 1.0f);
    }

    juce::Colour contentColour (std::uint32_t argb)
    {
        return juce::Colour (argb);
    }
}
