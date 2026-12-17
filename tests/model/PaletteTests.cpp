#include <ms/model/InstrumentIcons.h>
#include <ms/model/Palette.h>
#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <set>
#include <string>

using namespace ms::model;

TEST_CASE ("Contrast matches the WCAG formula", "[palette]")
{
    CHECK_THAT (palette::contrast (0xffffffff, 0xff000000), Catch::Matchers::WithinAbs (21.0, 0.01));
    CHECK_THAT (palette::contrast (0xff777777, 0xff777777), Catch::Matchers::WithinAbs (1.0, 0.001));
    // contrast.mjs reports 4.48:1 for #777777 on white, the classic just-fails case
    CHECK (palette::contrast (0xff777777, 0xffffffff) < 4.5);
    CHECK (palette::contrast (0xff767676, 0xffffffff) >= 4.5);
}

TEST_CASE ("Hex codes and five-code palettes parse", "[palette]")
{
    CHECK (palette::parseHex ("#1e1622") == 0xff1e1622u);
    CHECK (palette::parseHex ("FFF") == 0xffffffffu);
    CHECK_FALSE (palette::parseHex ("#12345").has_value());
    CHECK_FALSE (palette::parseHex ("zzzzzz").has_value());
    CHECK (palette::toHex (0xff1e1622) == "#1e1622");

    const auto five = palette::parsePalette ("#16101a, #1e1622 #2a1f30;#f3e9f0\n#ff8fb1");
    REQUIRE (five.has_value());
    CHECK (five->canvas == 0xff16101au);
    CHECK (five->panel == 0xff1e1622u);
    CHECK (five->control == 0xff2a1f30u);
    CHECK (five->text == 0xfff3e9f0u);
    CHECK (five->accent == 0xffff8fb1u);

    const auto two = palette::parsePalette ("#0b1517 #5fe3c0");
    REQUIRE (two.has_value());
    CHECK_FALSE (two->panel.has_value());
    CHECK_FALSE (palette::parsePalette ("#000 #111 #222").has_value());
    CHECK_FALSE (palette::parsePalette ("#000 #11g").has_value());
}

TEST_CASE ("A canvas and one signal colour give a full token set that passes", "[palette]")
{
    const std::pair<palette::Argb, palette::Argb> inputs[] {
        { 0xff16101a, 0xffff8fb1 }, { 0xff0b1517, 0xff5fe3c0 }, { 0xff140d0a, 0xffff9a4d },
        { 0xfff4f1ea, 0xff2f6f4f }, { 0xff000000, 0xffffd400 }, { 0xffffffff, 0xffffff00 },
        { 0xff808080, 0xff808080 }, { 0xff202020, 0xff222222 } };
    for (const auto& [canvas, accent] : inputs)
    {
        palette::Input in;
        in.canvas = canvas;
        in.accent = accent;
        const auto r = palette::derive (in);
        INFO ("canvas " << palette::toHex (canvas) << " accent " << palette::toHex (accent));
        CHECK (r.colours.size() == 39);
        CHECK (r.checks.size() == 17);
        for (const auto& c : r.checks)
        {
            INFO (c.fg << " on " << c.bg << " " << c.ratio);
            CHECK (c.passes());
        }
    }
}

TEST_CASE ("Given colours are kept when they pass and reported when moved", "[palette]")
{
    palette::Input good;
    good.canvas = 0xff16101a;
    good.accent = 0xffff8fb1;
    good.text = 0xfff3e9f0;
    const auto kept = palette::derive (good);
    CHECK (kept.colours.at ("accent") == 0xffff8fb1u);
    CHECK (kept.colours.at ("text") == 0xfff3e9f0u);
    CHECK (kept.dark);

    palette::Input poor;
    poor.canvas = 0xfff4f1ea;
    poor.accent = 0xfff4f1ff;   // almost the canvas: cannot stand out as it is
    poor.text = 0xffd0d0d0;     // light grey on a light canvas
    const auto moved = palette::derive (poor);
    CHECK_FALSE (moved.dark);
    CHECK (moved.passes());
    CHECK (moved.colours.at ("accent") != 0xfff4f1ffu);
    CHECK (moved.adjusted.size() >= 2);
}

TEST_CASE ("Every one of the 48 icons is listed once and names find them", "[icons]")
{
    std::set<std::string> ids;
    for (const auto& icon : icons::all())
        ids.insert (std::string (icon.id));
    CHECK (ids.size() == 48);

    CHECK (icons::forName ("Rap vox").id == "rap-vocal");
    CHECK (icons::forName ("Lead Vox").id == "lead-vocal");
    CHECK (icons::forName ("BGV 2").id == "backing-vocals");
    CHECK (icons::forName ("Hi-Hat_open").id == "open-hi-hat");
    CHECK (icons::forName ("HH closed").id == "closed-hi-hat");
    CHECK (icons::forName ("Open hat").id == "open-hi-hat");
    CHECK (icons::forName ("Floor tom").id == "floor-tom");
    CHECK (icons::forName ("Uke").id == "ukulele");
    CHECK (icons::forName ("Upright bass").id == "upright-bass");
    CHECK (icons::forName ("Bass").id == "bass-guitar");
    CHECK (icons::forName ("Bassoon").id.empty());
    CHECK (icons::forName ("Rhodes").id == "electric-piano");
    CHECK (icons::forName ("Acoustic Grand Piano").id == "grand-piano");
    CHECK (icons::forName ("Electric Piano 1").id == "electric-piano");
    CHECK (icons::forName ("Acoustic Guitar (nylon)").id == "acoustic-guitar");
    CHECK (icons::forName ("Electric Bass (finger)").id == "bass-guitar");
    CHECK (icons::forName ("Tenor sax").id == "saxophone");
    // Audit M9: rule order.
    CHECK (icons::forName ("Double Bass").id == "upright-bass");
    CHECK (icons::forName ("Vox Double").id == "vocal-double");
    CHECK (icons::forName ("Acoustic Bass Drum").id == "kick");
    CHECK (icons::forName ("Acoustic Bass").id == "upright-bass");
    CHECK (icons::forName ("EP").id == "electric-piano");
    CHECK (icons::forName ("Piano Keys").id == "piano");
    CHECK (icons::forName ("Track 3").id.empty());
    CHECK (icons::forName ("").id.empty());

    CHECK (icons::forRole (roles::Role::kick).id == "kick");
    CHECK (icons::forRole (roles::Role::fx).id.empty());
    CHECK (icons::forPart ("Ukulele", roles::Role::acousticGuitar).id == "ukulele");
    CHECK (icons::forPart ("Track 3", roles::Role::pad).id == "synth-pad");
    CHECK (icons::forSampleCategory (samples::Category::ride).id == "ride");
    CHECK (icons::forSampleCategory (samples::Category::other).id.empty());
    CHECK (icons::find ("harp").family == icons::Family::guitars);
}

TEST_CASE ("Icon ids have no daw- prefix and the old ids still resolve", "[icons]")
{
    for (const auto& icon : icons::all())
        CHECK_FALSE (icon.id.starts_with ("daw-"));
    CHECK (icons::find ("daw-violin").id == "violin");
    CHECK (icons::find ("daw-synth-pad").id == "synth-pad");
    CHECK_FALSE (icons::find ("daw-").valid());
}

TEST_CASE ("Adaptive clip header ink meets WCAG 4.5:1 across the full track palette (ADR-0129)", "[palette]")
{
    for (int i = 0; i < 10; ++i)
    {
        const auto bg = paletteColour (i);
        const auto ink = palette::textOn (bg);
        const auto ratio = palette::contrast (ink, bg);
        INFO ("palette[" << i << "] bg=" << palette::toHex (bg) << " ink=" << palette::toHex (ink) << " ratio=" << ratio);
        CHECK (ratio >= 4.5);
    }

    // Light yellow/cream backgrounds pick dark ink; deep indigo/black backgrounds pick light ink.
    CHECK (palette::textOn (0xfff5e6a8u) == 0xff000000u);
    CHECK (palette::textOn (0xff1a1d2bu) == 0xffffffffu);
}

TEST_CASE ("Mixed-polarity five-code palettes terminate cleanly and pass WCAG contrast (Gorgeous Coffee regression)", "[palette]")
{
    // Exact user-reported crash repro: dark canvas (#323530) with light panel (#f7cac9)
    // previously hit an integer-rounding fixed point in an unbounded `while` loop deriving `textDim`.
    const auto coffee = palette::parsePalette ("#323530 #f7cac9 #edb490 #ebb480 #6e8770");
    REQUIRE (coffee.has_value());
    const auto r = palette::derive (*coffee);
    CHECK (r.colours.size() == 39);
    CHECK (r.checks.size() == 17);
    CHECK_FALSE (r.dark); // panel (#f7cac9) is light
    CHECK (r.colours.at ("panel") == 0xfff7cac9u);
    CHECK (r.colours.at ("control") == 0xffedb490u);
    CHECK (r.passes());
    CHECK_FALSE (r.adjusted.empty());
    for (const auto& c : r.checks)
    {
        INFO ("Gorgeous Coffee: " << c.fg << " on " << c.bg << " = " << c.ratio);
        CHECK (c.passes());
    }

    // Stress matrix of extreme mixed-polarity 5-code palettes (dark/light swaps, mid-greys, identical colors)
    const char* trickyPalettes[] = {
        "#000000 #ffffff #f0f0f0 #ffffff #888888",
        "#ffffff #000000 #111111 #000000 #777777",
        "#323530 #f7cac9 #0a0a0a #f0f0f0 #6e8770",
        "#f7cac9 #323530 #f5f5f5 #111111 #6e8770",
        "#808080 #808080 #808080 #808080 #808080",
        "#222222 #eeeeee #333333 #dddddd #444444"
    };
    for (const char* spec : trickyPalettes)
    {
        const auto in = palette::parsePalette (spec);
        REQUIRE (in.has_value());
        const auto res = palette::derive (*in);
        INFO ("Palette: " << spec);
        CHECK (res.colours.size() == 39);
        CHECK (res.passes());
    }
}
