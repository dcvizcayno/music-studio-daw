#include "InstrumentIcons.h"

#include <InstrumentIconData.h>

#include <map>
#include <memory>
#include <string>

namespace ms::ui
{
    namespace
    {
        struct Loaded
        {
            std::unique_ptr<juce::Drawable> drawable;
            juce::Colour current { juce::Colours::black };   // the SVGs are stored with black strokes
        };

        /** Parsed once, on the message thread, the first time any icon is drawn. */
        std::map<std::string, Loaded>& library()
        {
            static std::map<std::string, Loaded> icons = [] {
                std::map<std::string, Loaded> out;
                for (int i = 0; i < InstrumentIconData::namedResourceListSize; ++i)
                {
                    const auto* resource = InstrumentIconData::namedResourceList[i];
                    int size = 0;
                    const auto* data = InstrumentIconData::getNamedResource (resource, size);
                    const juce::String file (InstrumentIconData::getNamedResourceOriginalFilename (resource));
                    if (data == nullptr || ! file.endsWithIgnoreCase (".svg"))
                        continue;
                    if (auto xml = juce::parseXML (juce::String::fromUTF8 (data, size)))
                        if (auto drawable = juce::Drawable::createFromSVG (*xml))
                            out[file.dropLastCharacters (4).toStdString()] = { std::move (drawable), juce::Colours::black };
                }
                return out;
            }();
            return icons;
        }
    }

    const juce::Colour& familyColour (model::icons::Family family) noexcept
    {
        using F = model::icons::Family;
        switch (family)
        {
            case F::vocals: return colour::band7;
            case F::drums: return colour::band6;
            case F::guitars: return colour::band5;
            case F::keys: return colour::band2;
            case F::synths: return colour::band4;
            case F::bass: return colour::band3;
            case F::strings: return colour::band1;
            case F::brass: return colour::band6;
            case F::winds: return colour::band4;
        }
        return colour::textDim;
    }

    bool drawInstrumentIcon (juce::Graphics& g, const model::icons::Icon& icon, juce::Rectangle<float> box, juce::Colour c)
    {
        if (! icon.valid() || box.isEmpty())
            return false;
        auto& icons = library();
        const auto it = icons.find (std::string (icon.id));
        if (it == icons.end() || it->second.drawable == nullptr)
            return false;
        auto& loaded = it->second;
        const auto wanted = c.withAlpha (1.0f);
        if (loaded.current != wanted)
        {
            loaded.drawable->replaceColour (loaded.current, wanted);
            loaded.current = wanted;
        }
        loaded.drawable->drawWithin (g, box, juce::RectanglePlacement::centred, c.getFloatAlpha());
        return true;
    }

    bool drawInstrumentIcon (juce::Graphics& g, const model::icons::Icon& icon, juce::Rectangle<float> box)
    {
        return drawInstrumentIcon (g, icon, box, familyColour (icon.family));
    }
}
