#include <ms/model/Palette.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace ms::model::palette
{
    namespace
    {
        double channel (unsigned v) noexcept
        {
            const auto c = v / 255.0;
            return c <= 0.03928 ? c / 12.92 : std::pow ((c + 0.055) / 1.055, 2.4);
        }

        unsigned red (Argb c) noexcept { return (c >> 16) & 255u; }
        unsigned green (Argb c) noexcept { return (c >> 8) & 255u; }
        unsigned blue (Argb c) noexcept { return c & 255u; }
        unsigned alpha (Argb c) noexcept { return (c >> 24) & 255u; }

        Argb rgb (double r, double g, double b) noexcept
        {
            const auto byte = [] (double v) { return static_cast<Argb> (std::clamp (std::lround (v), 0L, 255L)); };
            return 0xff000000u | (byte (r) << 16) | (byte (g) << 8) | byte (b);
        }

        Argb withAlpha (Argb c, unsigned a) noexcept { return (c & 0x00ffffffu) | (static_cast<Argb> (a) << 24); }

        struct Pair { const char* fg; const char* bg; double minimum; };
        // Same pairs and minimums as tools/design/contrast.mjs (the advisory lineStrong pair is left out).
        constexpr std::array<Pair, 17> pairs { {
            { "text", "canvas", 4.5 }, { "text", "panel", 4.5 }, { "text", "control", 4.5 },
            { "text", "controlHover", 4.5 }, { "text", "controlDown", 4.5 },
            { "textDim", "panel", 4.5 }, { "textDim", "control", 4.5 }, { "textFaint", "panel", 3.0 },
            { "onAccent", "accent", 4.5 }, { "accent", "panel", 3.0 },
            { "band1", "panel", 3.0 }, { "band2", "panel", 3.0 }, { "band3", "panel", 3.0 }, { "band4", "panel", 3.0 },
            { "band5", "panel", 3.0 }, { "band6", "panel", 3.0 }, { "band7", "panel", 3.0 },
        } };

        /** Moves `c` toward `toward` in small steps until it reaches `minimum` against `bg`. */
        Argb pushUntil (Argb c, Argb toward, Argb bg, double minimum)
        {
            for (int step = 0; step <= 40 && contrast (c, bg) < minimum; ++step)
                c = mix (c, toward, 0.06);
            return contrast (c, bg) >= minimum ? c : toward;
        }

        // Semantic and content colours that are not worked out from the canvas: the shipped dark
        // and light looks' values (Studio Night, Paper Atelier), which already pass on their panels.
        const std::map<std::string, Argb> darkBase {
            { "record", 0xffff4d5e }, { "success", 0xff3ddc97 }, { "warning", 0xfff5b440 }, { "danger", 0xffff5a5f },
            { "mute", 0xfff5b440 }, { "solo", 0xff4fc3f7 }, { "meterLow", 0xff3ddc97 }, { "meterMid", 0xffe4d54a },
            { "meterHigh", 0xffff5a5f }, { "onContent", 0xff101216 },
            { "band1", 0xff7d6bff }, { "band2", 0xffa98bff }, { "band3", 0xff4f9dff }, { "band4", 0xff36cbe6 },
            { "band5", 0xff4fd9a0 }, { "band6", 0xfff2c14e }, { "band7", 0xffff8a9e } };
        const std::map<std::string, Argb> lightBase {
            { "record", 0xffd62f3c }, { "success", 0xff2e9e6a }, { "warning", 0xffb7790b }, { "danger", 0xffcf3434 },
            { "mute", 0xffb7790b }, { "solo", 0xff2d7fb0 }, { "meterLow", 0xff2e9e6a }, { "meterMid", 0xffd3a92a },
            { "meterHigh", 0xffd23c3c }, { "onContent", 0xff101216 },
            { "band1", 0xff5a49d6 }, { "band2", 0xff8565d6 }, { "band3", 0xff2f6fd0 }, { "band4", 0xff13889e },
            { "band5", 0xff1f8a5f }, { "band6", 0xffa8720c }, { "band7", 0xffc2405a } };
    }

    double luminance (Argb c) noexcept
    {
        return 0.2126 * channel (red (c)) + 0.7152 * channel (green (c)) + 0.0722 * channel (blue (c));
    }

    double contrast (Argb fg, Argb bg) noexcept
    {
        const auto a = alpha (fg) / 255.0;
        const auto blended = rgb (red (fg) * a + red (bg) * (1 - a), green (fg) * a + green (bg) * (1 - a), blue (fg) * a + blue (bg) * (1 - a));
        auto x = luminance (blended), y = luminance (bg);
        if (x < y)
            std::swap (x, y);
        return (x + 0.05) / (y + 0.05);
    }

    Argb textOn (Argb bg, Argb darkInk, Argb lightInk) noexcept
    {
        const auto opaqueBg = 0xff000000u | (bg & 0x00ffffffu);
        return contrast (darkInk, opaqueBg) >= contrast (lightInk, opaqueBg) ? darkInk : lightInk;
    }

    Argb mix (Argb a, Argb b, double t) noexcept
    {
        t = std::clamp (t, 0.0, 1.0);
        return rgb (red (a) + (static_cast<double> (red (b)) - red (a)) * t,
                    green (a) + (static_cast<double> (green (b)) - green (a)) * t,
                    blue (a) + (static_cast<double> (blue (b)) - blue (a)) * t);
    }

    std::optional<Argb> parseHex (std::string_view s) noexcept
    {
        while (! s.empty() && std::isspace (static_cast<unsigned char> (s.front()))) s.remove_prefix (1);
        while (! s.empty() && std::isspace (static_cast<unsigned char> (s.back()))) s.remove_suffix (1);
        if (! s.empty() && s.front() == '#')
            s.remove_prefix (1);
        if (s.size() != 3 && s.size() != 6)
            return std::nullopt;
        Argb value = 0;
        for (const auto ch : s)
        {
            const auto c = static_cast<unsigned char> (std::tolower (static_cast<unsigned char> (ch)));
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (digit < 0)
                return std::nullopt;
            value = (value << 4) | static_cast<Argb> (digit);
            if (s.size() == 3)
                value = (value << 4) | static_cast<Argb> (digit);
        }
        return 0xff000000u | value;
    }

    std::string toHex (Argb c)
    {
        char buffer[8];
        std::snprintf (buffer, sizeof (buffer), "#%06x", static_cast<unsigned> (c & 0xffffffu));
        return buffer;
    }

    std::optional<Input> parsePalette (std::string_view text)
    {
        std::vector<Argb> codes;
        std::string token;
        const auto flush = [&]() -> bool {
            if (token.empty())
                return true;
            const auto c = parseHex (token);
            token.clear();
            if (! c)
                return false;
            codes.push_back (*c);
            return true;
        };
        for (const auto ch : text)
        {
            if (std::isxdigit (static_cast<unsigned char> (ch)) || ch == '#')
            {
                if (ch == '#' && ! flush())
                    return std::nullopt;
                token += ch;
            }
            else if (! flush())
                return std::nullopt;
        }
        if (! flush())
            return std::nullopt;

        Input in;
        if (codes.size() == 2)
        {
            in.canvas = codes[0];
            in.accent = codes[1];
            return in;
        }
        if (codes.size() != 5)
            return std::nullopt;
        in.canvas = codes[0];
        in.panel = codes[1];
        in.control = codes[2];
        in.text = codes[3];
        in.accent = codes[4];
        return in;
    }

    bool Result::passes() const noexcept
    {
        return std::all_of (checks.begin(), checks.end(), [] (const Check& c) { return c.passes(); });
    }

    std::vector<Check> checkAll (const std::map<std::string, Argb>& colours)
    {
        std::vector<Check> out;
        for (const auto& p : pairs)
        {
            Check c { p.fg, p.bg, 0.0, p.minimum };
            const auto f = colours.find (p.fg), b = colours.find (p.bg);
            if (f != colours.end() && b != colours.end())
                c.ratio = contrast (f->second, b->second);
            out.push_back (c);
        }
        return out;
    }

    Result derive (const Input& in)
    {
        Result r;
        const auto rawCanvas = in.canvas | 0xff000000u;
        const auto rawPanel = in.panel ? (*in.panel | 0xff000000u) : std::optional<Argb> {};
        // When the user supplies an explicit panel (5-code palette), anchor dark/light polarity
        // to the panel surface so mixed-polarity palettes (e.g. dark canvas + light panel) choose
        // the readable ink polarity instead of fighting their primary UI surface.
        r.dark = luminance (rawPanel.value_or (rawCanvas)) < 0.18;
        const Argb white = 0xffffffff, black = 0xff000000;
        const auto lift = r.dark ? white : black;       // ink & highlight direction
        const auto baseTarget = r.dark ? black : white; // surface grounding direction (opposite ink)
        auto& c = r.colours;

        auto ensureSurfaceSupportsText = [&] (Argb surf, Argb anchor, const char* label) -> Argb {
            if (contrast (lift, surf) >= 4.5)
                return surf;
            const auto before = surf;
            // First step toward the panel anchor to preserve the palette's hue family, then toward baseTarget.
            for (int step = 0; step < 40 && contrast (lift, surf) < 4.5; ++step)
            {
                const auto next = mix (surf, anchor, 0.10);
                if (next == surf)
                    break;
                surf = next;
            }
            for (int step = 0; step < 40 && contrast (lift, surf) < 4.5; ++step)
            {
                const auto next = mix (surf, baseTarget, 0.10);
                if (next == surf)
                    break;
                surf = next;
            }
            if (contrast (lift, surf) < 4.5)
                surf = baseTarget;
            if (surf != before && label != nullptr)
                r.adjusted.push_back (std::string (label) + " was adjusted to " + toHex (surf) + " so text stays readable.");
            return surf;
        };

        // Dark looks lift the panel a step above the canvas; light looks make it a brighter sheet.
        Argb panel = rawPanel.value_or (r.dark ? mix (rawCanvas, white, 0.035) : mix (rawCanvas, white, 0.55));
        panel = ensureSurfaceSupportsText (panel, baseTarget, rawPanel ? "Panel" : nullptr);
        Argb canvas = ensureSurfaceSupportsText (rawCanvas, panel, "Canvas");

        c["canvas"] = canvas;
        c["panel"] = panel;
        c["raised"] = r.dark ? mix (panel, white, 0.035) : mix (panel, white, 0.6);

        Argb control = in.control ? (*in.control | 0xff000000u) : mix (panel, lift, r.dark ? 0.07 : 0.05);
        control = ensureSurfaceSupportsText (control, panel, in.control ? "Control" : nullptr);
        c["control"] = control;
        c["controlHover"] = ensureSurfaceSupportsText (mix (control, lift, r.dark ? 0.05 : 0.04), panel, nullptr);
        c["controlDown"] = ensureSurfaceSupportsText (mix (control, lift, r.dark ? 0.1 : 0.08), panel, nullptr);
        c["hairline"] = mix (panel, lift, r.dark ? 0.07 : 0.08);
        c["line"] = mix (panel, lift, r.dark ? 0.12 : 0.13);
        c["lineStrong"] = mix (panel, lift, r.dark ? 0.2 : 0.24);

        // Text: given or a near-white / near-black tinted by the canvas. The darkest surface it
        // sits on decides whether it passes (controlDown on dark looks, canvas on light ones).
        const auto hardest = [&] (Argb fg) {
            double worst = 99.0;
            for (const char* bg : { "canvas", "panel", "control", "controlHover", "controlDown" })
                worst = std::min (worst, contrast (fg, c[bg]));
            return worst;
        };
        auto text = in.text ? (*in.text | 0xff000000u) : mix (lift, canvas, 0.08);
        if (hardest (text) < 4.5)
        {
            const auto before = text;
            for (int i = 0; i < 40 && hardest (text) < 4.5; ++i)
            {
                const auto next = mix (text, lift, 0.1);
                if (next == text)
                    break;
                text = next;
            }
            if (hardest (text) < 4.5)
                text = lift;
            if (in.text && text != before)
                r.adjusted.push_back ("Text was made " + std::string (r.dark ? "lighter" : "darker") + " to stay readable.");
        }
        c["text"] = text;
        auto dim = mix (text, panel, 0.35);
        for (int step = 0; step < 40 && std::min (contrast (dim, panel), contrast (dim, control)) < 4.5 && dim != text; ++step)
        {
            const auto next = mix (dim, text, 0.1);
            if (next == dim)
            {
                dim = text;
                break;
            }
            dim = next;
        }
        if (std::min (contrast (dim, panel), contrast (dim, control)) < 4.5)
            dim = text;
        c["textDim"] = dim;
        c["textFaint"] = pushUntil (mix (text, panel, 0.55), text, panel, 3.0);

        // Signal colour: it must stand out from the panel (3:1) and carry a label (4.5:1).
        auto accent = in.accent | 0xff000000u;
        const auto accentGiven = accent;
        accent = pushUntil (accent, r.dark ? white : black, panel, 3.0);
        const auto bestOn = [&] (Argb a) { return contrast (canvas, a) >= contrast (white, a) && contrast (canvas, a) >= contrast (black, a) ? canvas
                                                  : contrast (white, a) >= contrast (black, a) ? white : black; };
        auto onAccent = bestOn (accent);
        for (int i = 0; i < 30 && contrast (onAccent, accent) < 4.5; ++i)
        {
            accent = mix (accent, onAccent == white ? black : white, 0.05);
            onAccent = bestOn (accent);
        }
        if (accent != accentGiven)
            r.adjusted.push_back ("The signal colour was shifted to " + toHex (accent) + " so it stands out and labels on it stay readable.");
        c["accent"] = accent;
        c["accentSoft"] = withAlpha (accent, r.dark ? 0x33u : 0x29u);
        c["onAccent"] = onAccent;
        c["playhead"] = r.dark ? mix (accent, white, 0.3) : accent;

        for (const auto& [name, value] : r.dark ? darkBase : lightBase)
            c[name] = value;
        for (int band = 1; band <= 7; ++band)
        {
            const auto name = "band" + std::to_string (band);
            const auto before = c[name];
            c[name] = pushUntil (before, text, panel, 3.0);
            if (c[name] != before)
                r.adjusted.push_back ("Band colour " + std::to_string (band) + " was adjusted to show on the panel.");
        }

        c["gridBar"] = mix (panel, lift, r.dark ? 0.1 : 0.14);
        c["gridBeat"] = mix (panel, lift, r.dark ? 0.05 : 0.07);
        c["gridStep"] = mix (panel, lift, r.dark ? 0.025 : 0.035);
        c["blackKeyRow"] = r.dark ? mix (canvas, black, 0.15) : mix (panel, black, 0.05);
        c["whiteKeyRow"] = r.dark ? mix (panel, white, 0.035) : mix (panel, white, 0.4);
        c["meterTrack"] = r.dark ? mix (canvas, black, 0.3) : mix (panel, black, 0.1);

        r.checks = checkAll (c);
        return r;
    }
}
