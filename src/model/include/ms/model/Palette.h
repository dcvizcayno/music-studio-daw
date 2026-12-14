#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Make-your-own looks (ADR-0097): a full set of colour tokens worked out from a canvas and one
    signal colour, or from five hex codes, then checked against the same WCAG 2.2 pairs as
    tools/design/contrast.mjs. Colours are 0xAARRGGBB. Pure, so the rules are unit tested. */
namespace ms::model::palette
{
    using Argb = std::uint32_t;

    [[nodiscard]] double luminance (Argb) noexcept;
    /** WCAG contrast ratio of `fg` (blended over `bg` when translucent) against `bg`, 1 to 21. */
    [[nodiscard]] double contrast (Argb fg, Argb bg) noexcept;
    /** Picks whichever of `darkInk` or `lightInk` gives higher WCAG contrast over `bg` (ADR-0129). */
    [[nodiscard]] Argb textOn (Argb bg, Argb darkInk = 0xff000000u, Argb lightInk = 0xffffffffu) noexcept;
    /** Straight mix: 0 gives a, 1 gives b. Alpha is opaque. */
    [[nodiscard]] Argb mix (Argb a, Argb b, double amount) noexcept;
    /** "#1e1622", "1e1622" or "#fff"; nullopt when it is not a colour. */
    [[nodiscard]] std::optional<Argb> parseHex (std::string_view) noexcept;
    [[nodiscard]] std::string toHex (Argb);

    struct Input
    {
        Argb canvas = 0xff0c0e12;
        Argb accent = 0xff8b7cff;
        std::optional<Argb> panel, control, text;  ///< worked out when not given
    };

    /** Five codes in this order: canvas, panel, control, text, accent. Any separator; also takes
        two codes (canvas, accent). nullopt when the count is wrong or a code does not parse. */
    [[nodiscard]] std::optional<Input> parsePalette (std::string_view);

    struct Check
    {
        std::string fg, bg;
        double ratio = 0.0, minimum = 0.0;
        [[nodiscard]] bool passes() const noexcept { return ratio + 1e-9 >= minimum; }
    };

    struct Result
    {
        bool dark = true;
        std::map<std::string, Argb> colours;   ///< every token name Theme knows
        std::vector<Check> checks;             ///< the contrast.mjs pairs, in its order
        std::vector<std::string> adjusted;     ///< tokens moved to pass; plain words for the user

        [[nodiscard]] bool passes() const noexcept;
    };

    /** Works out every token and nudges text, accent and band colours until each required pair
        passes. A given colour is only moved when it cannot pass as it is; `adjusted` says which. */
    [[nodiscard]] Result derive (const Input&);
    /** The contrast.mjs pairs measured on an existing token set (missing tokens fail). */
    [[nodiscard]] std::vector<Check> checkAll (const std::map<std::string, Argb>&);
}
