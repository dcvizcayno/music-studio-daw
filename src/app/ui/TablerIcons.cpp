#include "TablerIcons.h"

#include <array>

namespace ms::ui::tabler
{
    namespace
    {
        // Clean 24x24 outline SVG paths matching the Tabler Icons outline collection (MIT License, v3.29.0).
        // Parsed once lazily off the audio thread and cached as juce::Path.
        const char* svgPathFor (Icon icon) noexcept
        {
            switch (icon)
            {
                case Icon::gauge:
                    return "M12 12 m-9 0 a9 9 0 1 0 18 0 a9 9 0 1 0 -18 0 M12 12 m-1 0 a1 1 0 1 0 2 0 a1 1 0 1 0 -2 0 M13.41 10.59 L16 8 M7 12 a5 5 0 0 1 5 -5";
                case Icon::filter:
                    return "M4 4 h16 v2.172 a2 2 0 0 1 -.586 1.414 l-4.414 4.414 v7 l-6 2 v-8.5 l-4.48 -4.928 a2 2 0 0 1 -.52 -1.345 v-2.227 z";
                case Icon::waveform:
                    return "M3 12 h2 l2 -6 l3 12 l3 -9 l2 6 l2 -3 h4";
                case Icon::tape:
                    return "M3 7 a2 2 0 0 1 2 -2 h14 a2 2 0 0 1 2 2 v10 a2 2 0 0 1 -2 2 h-14 a2 2 0 0 1 -2 -2 z M8 12 m-2 0 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0 M16 12 m-2 0 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0 M8 14 h8";
                case Icon::sliders:
                    return "M4 10 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0 M6 4 v4 M6 12 v8 M10 16 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0 M12 4 v10 M12 18 v2 M16 7 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0 M18 4 v1 M18 9 v11";
                case Icon::headphones:
                    return "M4 13 m0 2 a2 2 0 0 1 2 -2 h1 a2 2 0 0 1 2 2 v3 a2 2 0 0 1 -2 2 h-1 a2 2 0 0 1 -2 -2 z M15 13 m0 2 a2 2 0 0 1 2 -2 h1 a2 2 0 0 1 2 2 v3 a2 2 0 0 1 -2 2 h-1 a2 2 0 0 1 -2 -2 z M4 15 v-3 a8 8 0 0 1 16 0 v3";
                case Icon::lock:
                    return "M5 13 a2 2 0 0 1 2 -2 h10 a2 2 0 0 1 2 2 v6 a2 2 0 0 1 -2 2 h-10 a2 2 0 0 1 -2 -2 z M11 16 a1 1 0 1 0 2 0 a1 1 0 1 0 -2 0 M8 11 v-4 a4 4 0 1 1 8 0 v4";
                case Icon::lockOpen:
                    return "M5 13 a2 2 0 0 1 2 -2 h10 a2 2 0 0 1 2 2 v6 a2 2 0 0 1 -2 2 h-10 a2 2 0 0 1 -2 -2 z M11 16 a1 1 0 1 0 2 0 a1 1 0 1 0 -2 0 M8 11 v-5 a4 4 0 0 1 8 0";
                case Icon::cpu:
                    return "M5 5 m0 1 a1 1 0 0 1 1 -1 h12 a1 1 0 0 1 1 1 v12 a1 1 0 0 1 -1 1 h-12 a1 1 0 0 1 -1 -1 z M9 9 h6 v6 h-6 z M3 10 h2 M3 14 h2 M10 3 v2 M14 3 v2 M21 10 h-2 M21 14 h-2 M14 21 v-2 M10 21 v-2";
                case Icon::chevronLeft:
                    return "M15 6 l-6 6 l6 6";
                case Icon::chevronRight:
                    return "M9 6 l6 6 l-6 6";
                case Icon::search:
                    return "M10 10 m-7 0 a7 7 0 1 0 14 0 a7 7 0 1 0 -14 0 M21 21 l-6 -6";
                case Icon::restore:
                    return "M3.06 13 a9 9 0 1 0 .49 -4.087 M3 4.001 v5 h5";
                case Icon::copyArrowRight:
                    return "M5 12 h14 M13 18 l6 -6 M13 6 l6 6";
                case Icon::copyArrowLeft:
                    return "M5 12 h14 M5 12 l6 6 M5 12 l6 -6";
                case Icon::power:
                    return "M7 6 a7.75 7.75 0 1 0 10 0 M12 4 v8";
                case Icon::zoomIn:
                    return "M10 10 m-7 0 a7 7 0 1 0 14 0 a7 7 0 1 0 -14 0 M7 10 h6 M10 7 v6 M21 21 l-6 -6";
                case Icon::resizeCorner:
                    return "M16 4 l4 0 l0 4 M14 10 l6 -6 M8 20 l-4 0 l0 -4 M4 20 l6 -6";
                case Icon::play:
                    return "M7 4 v16 l13 -8 z";
                case Icon::pause:
                    return "M6 5 m0 1 a1 1 0 0 1 1 -1 h2 a1 1 0 0 1 1 1 v12 a1 1 0 0 1 -1 1 h-2 a1 1 0 0 1 -1 -1 z M14 5 m0 1 a1 1 0 0 1 1 -1 h2 a1 1 0 0 1 1 1 v12 a1 1 0 0 1 -1 1 h-2 a1 1 0 0 1 -1 -1 z";
                case Icon::sparkles:
                    return "M16 18 a2 2 0 0 1 2 2 a2 2 0 0 1 2 -2 a2 2 0 0 1 -2 -2 a2 2 0 0 1 -2 2 z M16 6 a2 2 0 0 1 2 2 a2 2 0 0 1 2 -2 a2 2 0 0 1 -2 -2 a2 2 0 0 1 -2 2 z M9 18 a6 6 0 0 1 6 -6 a6 6 0 0 1 -6 -6 a6 6 0 0 1 -6 6 a6 6 0 0 1 6 6 z";
                case Icon::palette:
                    return "M12 21 a9 9 0 0 1 0 -18 c4.97 0 9 3.582 9 8 c0 1.06 -.474 2.078 -1.318 2.828 c-.844 .75 -1.989 1.172 -3.182 1.172 h-2.5 a2 2 0 0 0 -1 3.75 a1.3 1.3 0 0 1 -1 2.25 M8.5 10.5 m-1 0 a1 1 0 1 0 2 0 a1 1 0 1 0 -2 0 M12.5 7.5 m-1 0 a1 1 0 1 0 2 0 a1 1 0 1 0 -2 0 M16.5 10.5 m-1 0 a1 1 0 1 0 2 0 a1 1 0 1 0 -2 0";
                case Icon::folderOpen:
                    return "M5 19 l2.757 -7.351 a1 1 0 0 1 .936 -.649 h12.307 a1 1 0 0 1 .986 1.164 l-.996 5.211 a2 2 0 0 1 -1.964 1.625 h-14.026 a2 2 0 0 1 -2 -2 v-11 a2 2 0 0 1 2 -2 h4 l3 3 h7 a2 2 0 0 1 2 2 v2";
                case Icon::refresh:
                    return "M20 11 a8.1 8.1 0 0 0 -15.5 -2 m-.5 -4 v4 h4 M4 13 a8.1 8.1 0 0 0 15.5 2 m.5 4 v-4 h-4";
                case Icon::trash:
                    return "M4 7 h16 M10 11 v6 M14 11 v6 M5 7 l1 12 a2 2 0 0 0 2 2 h8 a2 2 0 0 0 2 -2 l1 -12 M9 7 v-3 a1 1 0 0 1 1 -1 h4 a1 1 0 0 1 1 1 v3";
                case Icon::undo:
                    return "M9 14 l-4 -4 l4 -4 M5 10 h11 a4 4 0 1 1 0 8 h-1";
                case Icon::redo:
                    return "M15 14 l4 -4 l-4 -4 M19 10 h-11 a4 4 0 1 0 0 8 h1";
                case Icon::star:
                    return "M12 17.75 l-6.172 3.245 l1.179 -6.873 l-5 -4.867 l6.9 -1 l3.086 -6.253 l3.086 6.253 l6.9 1 l-5 4.867 l1.179 6.873 z";
                case Icon::download:
                    return "M4 17 v2 a2 2 0 0 0 2 2 h12 a2 2 0 0 0 2 -2 v-2 M7 11 l5 5 l5 -5 M12 4 v12";
                case Icon::upload:
                    return "M4 17 v2 a2 2 0 0 0 2 2 h12 a2 2 0 0 0 2 -2 v-2 M7 9 l5 -5 l5 5 M12 4 v12";
                case Icon::share:
                    return "M6 12 m-3 0 a3 3 0 1 0 6 0 a3 3 0 1 0 -6 0 M18 6 m-3 0 a3 3 0 1 0 6 0 a3 3 0 1 0 -6 0 M18 18 m-3 0 a3 3 0 1 0 6 0 a3 3 0 1 0 -6 0 M8.7 10.7 l6.6 -3.4 M8.7 13.3 l6.6 3.4";
                case Icon::duplicate:
                    return "M7 7 m0 2.667 a2.667 2.667 0 0 1 2.667 -2.667 h8.666 a2.667 2.667 0 0 1 2.667 2.667 v8.666 a2.667 2.667 0 0 1 -2.667 2.667 h-8.666 a2.667 2.667 0 0 1 -2.667 -2.667 z M4.012 16.737 a2.005 2.005 0 0 1 -1.012 -1.737 v-10 c0 -1.1 .9 -2 2 -2 h10 c.75 0 1.158 .385 1.5 1";
                case Icon::edit:
                    return "M7 7 h-1 a2 2 0 0 0 -2 2 v9 a2 2 0 0 0 2 2 h9 a2 2 0 0 0 2 -2 v-1 M20.385 6.585 a2.1 2.1 0 0 0 -2.97 -2.97 l-8.415 8.385 v3 h3 l8.385 -8.415 z M16 5 l3 3";
                case Icon::check:
                    return "M5 12 l5 5 l10 -10";
                case Icon::alertTriangle:
                    return "M12 9 v4 M10.363 3.591 l-8.106 13.534 a1.914 1.914 0 0 0 1.636 2.871 h16.214 a1.914 1.914 0 0 0 1.636 -2.87 l-8.106 -13.536 a1.914 1.914 0 0 0 -3.274 0 z M12 16 h.01";
                case Icon::eye:
                    return "M10 12 a2 2 0 1 0 4 0 a2 2 0 0 0 -4 0 M21 12 c-2.4 4 -5.4 6 -9 6 c-3.6 0 -6.6 -2 -9 -6 c2.4 -4 5.4 -6 9 -6 c3.6 0 6.6 2 9 6";
                case Icon::closeX:
                    return "M18 6 l-12 12 M6 6 l12 12";
                case Icon::plus:
                    return "M12 5 v14 M5 12 h14";
                case Icon::externalLink:
                    return "M12 6 h-6 a2 2 0 0 0 -2 2 v10 a2 2 0 0 0 2 2 h10 a2 2 0 0 0 2 -2 v-6 M11 13 l9 -9 M15 4 h5 v5";
                case Icon::shieldCheck:
                    return "M11.46 20.846 a12 12 0 0 1 -7.96 -14.846 a12 12 0 0 0 8.5 -3 a12 12 0 0 0 8.5 3 a12 12 0 0 1 -.09 7.06 M15 19 l2 2 l4 -4";
            }
            return "M12 12 m-8 0 a8 8 0 1 0 16 0 a8 8 0 1 0 -16 0";
        }

        constexpr std::size_t kIconCount = static_cast<std::size_t> (Icon::shieldCheck) + 1u;
    }

    const juce::Path& path (Icon icon)
    {
        static std::array<juce::Path, kIconCount> cache;
        static std::array<bool, kIconCount> loaded {};
        const auto idx = static_cast<std::size_t> (icon);
        if (idx >= kIconCount)
            return cache[0];
        if (! loaded[idx])
        {
            cache[idx] = juce::Drawable::parseSVGPath (svgPathFor (icon));
            loaded[idx] = true;
        }
        return cache[idx];
    }

    void draw (juce::Graphics& g, Icon icon, juce::Rectangle<float> box, juce::Colour colour, float strokeWidth)
    {
        if (box.isEmpty())
            return;
        const auto& p = path (icon);
        const auto transform = juce::RectanglePlacement (juce::RectanglePlacement::centred)
                                   .getTransformToFit ({ 0.0f, 0.0f, 24.0f, 24.0f }, box);
        const float scale = std::min (box.getWidth(), box.getHeight()) / 24.0f;
        const float scaledStroke = std::max (1.1f, strokeWidth * scale);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (scaledStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), transform);
    }

    const char* sourceRevision() noexcept
    {
        return "tabler-icons v3.29.0 (MIT, https://github.com/tabler/tabler-icons)";
    }
}
