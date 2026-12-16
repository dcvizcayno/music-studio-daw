#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <ms/model/ThemeCodec.h>

#include <map>
#include <vector>

/** Design tokens: the only place where colours, spacing, sizes and type live.
    Components never hardcode visual values; they ask for a token.

    Visual language (original; see docs/DESIGN.md):
    - Surfaces separated by 1 px hairlines instead of heavy borders.
    - One accent per look for focus, selection and the playhead; red only for record.
    - Content colours (tracks, patterns) come from the project palette and carry meaning.
    - 4 / 8 pt spacing grid. Corner radius comes from the active look.
    - Inter for UI text, JetBrains Mono for time and numbers, Instrument Serif for
      editorial headings in the web-style looks (all SIL OFL 1.1).
    - Looks change colour, radius and headings, never density: editing views stay full. */
namespace ms::ui
{
    /** Colour tokens. They hold the active look's values (see Look below) and are read at
        paint time, so switching looks repaints the whole app without a restart. Only
        applyLook() writes them. */
    namespace colour
    {
        // Surfaces, darkest to lightest (dark looks) or lightest surface last (light looks)
        inline juce::Colour canvas { 0xff0c0e12 };
        inline juce::Colour panel { 0xff12151a };
        inline juce::Colour raised { 0xff181c22 };
        inline juce::Colour control { 0xff20252d };
        inline juce::Colour controlHover { 0xff29303a };
        inline juce::Colour controlDown { 0xff313946 };

        // Lines
        inline juce::Colour hairline { 0xff232830 };
        inline juce::Colour line { 0xff2d333d };
        inline juce::Colour lineStrong { 0xff3b4350 };

        // Text
        inline juce::Colour text { 0xffe8eaf0 };
        inline juce::Colour textDim { 0xffa0a8b6 };
        inline juce::Colour textFaint { 0xff667080 };

        // Semantic
        inline juce::Colour accent { 0xff8b7cff };
        inline juce::Colour accentSoft { 0x338b7cff };
        inline juce::Colour onAccent { 0xff0c0e12 };  ///< text and icons drawn on an accent fill
        inline juce::Colour playhead { 0xffb7adff };
        inline juce::Colour record { 0xffff4d5e };
        inline juce::Colour success { 0xff3ddc97 };
        inline juce::Colour warning { 0xfff5b440 };
        inline juce::Colour danger { 0xffff5a5f };
        inline juce::Colour mute { 0xfff5b440 };
        inline juce::Colour solo { 0xff4fc3f7 };

        // Grids
        inline juce::Colour gridBar { 0xff2b313b };
        inline juce::Colour gridBeat { 0xff1d2128 };
        inline juce::Colour gridStep { 0xff161a20 };
        inline juce::Colour blackKeyRow { 0xff0d1014 };
        inline juce::Colour whiteKeyRow { 0xff171b22 };

        // Meters
        inline juce::Colour meterLow { 0xff3ddc97 };
        inline juce::Colour meterMid { 0xffe4d54a };
        inline juce::Colour meterHigh { 0xffff5a5f };
        inline juce::Colour meterTrack { 0xff0a0c0f };

        // Content
        /** Text and marks drawn on content colours (chord degree colours, ADR-0070). Every
            degree colour keeps 4.5:1 against it (tools/design/contrast.mjs checks). */
        inline juce::Colour onContent { 0xff101216 };
        /** Frequency band colours, sub to air (ADR-0077). Content colours like track colours: they
            mark the seven named bands and the guided workflow steps, never live state, which stays
            the accent's job. Every one keeps 3:1 against `panel` in its look (contrast.mjs). */
        inline juce::Colour band1 { 0xff7d6bff };   ///< sub, 20 to 60 Hz
        inline juce::Colour band2 { 0xffa98bff };   ///< low, 60 to 250 Hz
        inline juce::Colour band3 { 0xff4f9dff };   ///< low mid, 250 to 500 Hz
        inline juce::Colour band4 { 0xff36cbe6 };   ///< mid, 500 Hz to 2 kHz
        inline juce::Colour band5 { 0xff4fd9a0 };   ///< upper mid, 2 to 4 kHz
        inline juce::Colour band6 { 0xfff2c14e };   ///< presence, 4 to 6 kHz
        inline juce::Colour band7 { 0xffff8a9e };   ///< air, 6 to 20 kHz
        /** Piano key faces: a real keyboard reads the same in every look, so no look overrides these. */
        inline const juce::Colour pianoWhite { 0xffd9dce3 };
        inline const juce::Colour pianoBlack { 0xff15181d };
    }

    namespace space
    {
        inline constexpr int xxs = 2;
        inline constexpr int xs = 4;
        inline constexpr int sm = 8;
        inline constexpr int md = 12;
        inline constexpr int lg = 16;
        inline constexpr int xl = 24;
        inline constexpr int xxl = 32;
    }

    namespace size
    {
        inline constexpr int transportHeight = 56;
        inline constexpr int panelHeaderHeight = 32;
        inline constexpr int statusBarHeight = 24;
        inline constexpr int browserWidth = 232;
        inline constexpr int trackHeaderWidth = 196;
        inline constexpr int trackHeight = 64;
        inline constexpr int rulerHeight = 28;
        inline constexpr int controlHeight = 28;
        inline constexpr int smallControl = 20;
        inline constexpr int stripWidth = 84;
        inline constexpr int rackRowHeight = 36;
        inline float radius = 6.0f;       ///< set by the active look
        inline float radiusSmall = 4.0f;  ///< set by the active look
    }

    namespace type
    {
        inline constexpr float caption = 11.0f;
        inline constexpr float label = 12.0f;
        inline constexpr float body = 13.0f;
        inline constexpr float title = 15.0f;
        inline constexpr float display = 22.0f;
    }

    enum class Weight { regular, medium, semibold };

    /** UI font (Inter). */
    [[nodiscard]] juce::Font font (float height, Weight = Weight::regular);
    /** Numbers and time (JetBrains Mono). */
    [[nodiscard]] juce::Font monoFont (float height);

    /** A complete visual style. Looks change colour, corner radius and heading style;
        layout and spacing stay the same so every view keeps its full editing detail. */
    struct Look
    {
        juce::String id, name, mood;
        bool dark = true;
        bool editorialHeadings = false;   ///< serif, sentence-case panel titles instead of small caps
        bool glow = false;                ///< cards draw a soft outer glow in their outline colour (Afterglow)
        float radius = 6.0f, radiusSmall = 4.0f;
        std::map<juce::String, juce::Colour> colours;  ///< token name -> value; missing tokens keep the base look's
    };

    [[nodiscard]] const std::vector<Look>& looks();
    [[nodiscard]] const std::vector<Look>& factoryLooks();
    [[nodiscard]] const Look& currentLook();
    /** Writes the look's values into the tokens. Unknown ids fall back to the first look. */
    void applyLook (const juce::String& id);

    /** Applies a validated portable ThemeDocument directly into ms::ui::colour::* and size::radius*.
        Does not mutate the factory catalog; used by ThemeManager for confirmed looks & live preview. */
    void applyThemeDocument (const model::theme::ThemeDocument& doc);
    /** Replaces the non-factory portion of looks() with the current ThemeManager catalog (factory 14 stay first & read-only). */
    void syncCatalogLooks (const std::vector<Look>& userAndImportedLooks);
    /** Converts between ui::Look and portable model::theme::ThemeDocument. */
    [[nodiscard]] model::theme::ThemeDocument lookToThemeDocument (const Look& look);
    [[nodiscard]] Look themeDocumentToLook (const model::theme::ThemeDocument& doc);
    [[nodiscard]] std::vector<model::theme::ThemeDocument> factoryThemeDocuments();

    /** The id of the user's own look (ADR-0097), kept for legacy migration compatibility. */
    inline const juce::String customLookId { "custom" };
    /** Adds or replaces the user's own look with these colours (a full token set, see
        model::palette::derive). Re-applies it when it is the current look. */
    void setCustomLook (const juce::String& name, bool dark, const std::map<juce::String, juce::Colour>& colours);
    /** Removes the user's own look; when it was current the first look is applied. */
    void clearCustomLook();
    /** The looks that ship with the app (all 14 factory looks). */
    [[nodiscard]] size_t builtInLookCount();

    /** Display serif (Instrument Serif) for editorial headings in web-style looks. */
    [[nodiscard]] juce::Font displayFont (float height);
    /** Music notation glyphs (Bravura, SMuFL code points). */
    [[nodiscard]] juce::Font musicFont (float height);

    /** Shared drawing helpers so every surface is drawn the same way. */
    void drawPanelHeader (juce::Graphics&, juce::Rectangle<int> area, const juce::String& title);
    void drawSunkenField (juce::Graphics&, juce::Rectangle<float> area);
    /** A card: `raised` fill and a 1 px outline in `outline` (a token or a content colour). In a
        look with glow the outline also casts a soft halo of the same colour (ADR-0077). */
    void drawCard (juce::Graphics&, juce::Rectangle<float> area, juce::Colour outline, float radius);
    /** The band colour token for band 0..6 (sub to air); other values clamp. */
    [[nodiscard]] const juce::Colour& bandColour (int band) noexcept;
    [[nodiscard]] juce::Colour contentColour (std::uint32_t argb);
    /** High-contrast ink for text and icons drawn over a content colour (clip headers, badges, ADR-0129). */
    [[nodiscard]] juce::Colour textOnColour (juce::Colour background) noexcept;
}
