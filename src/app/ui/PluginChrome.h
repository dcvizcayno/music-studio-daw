#pragma once

#include "../Studio.h"
#include "TablerIcons.h"
#include "Widgets.h"

#include <ms/dsp/Effects.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ms::app
{
    /** Reusable All Plugins UI Framework v5 chrome (ADR-0195, ADR-0196).
        Owns the exact 960x508-proportion single-row unified Header (identity badge, bold title +
        short subtitle, < | [SearchList] Preset [v] | > | [Restore icon], solid-accent A|B bank
        selector, directional A->B / B->A copy, framed accent Active pill switch) and Unified Footer
        (Controls drawer button covering 1..N parameters, family icon + subtitle + channel tag,
        optional sidechain Key selector, family label, compact Zoom menu, and Tabler resizeCorner
        handle 50%-200%), plus shared v5 deck card, compact accent knob readout, and DSP curve helpers. */
    class PluginChrome final
    {
    public:
        static constexpr int standardWidth = 960;
        static constexpr int standardHeight = 508;
        static constexpr int headerHeight = 78;
        static constexpr int footerHeight = 44;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        PluginChrome (juce::Component& host,
                      Studio& studio,
                      model::Id effectId,
                      dsp::EffectType fxType,
                      int baseW = standardWidth,
                      int baseH = standardHeight);
        ~PluginChrome();

        /** Adds all header, footer, and inline ControlsDrawer child components to `host`. */
        void attachToHost();

        /** Positions all header, footer, and drawer components proportionally within `bounds`. */
        void layout (juce::Rectangle<int> bounds, float scale);

        /** Paints the v5 chassis, identity badge, title/subtitle, and unified footer text/labels. */
        void paint (juce::Graphics& g, juce::Rectangle<int> bounds, float scale, bool drawOuterChassis = true) const;

        /** Syncs Active switch, preset display label, A/B bank snapshot, sidechain selector, and drawer rows. */
        void refreshFromModel();
        /** Syncs automated parameter values into the ControlsDrawer while open. */
        void syncAutomatedValues();

        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        void initToDefaults();
        void reloadPresetsAndRefresh();
        void stepPreset (int delta);
        void setControlsDrawerOpen (bool open);
        void toggleControlsDrawer();

        /** Opt-in 960x588 compact header/footer geometry (58px header, 40px footer),
            strictly disabled by default so all standard 960x508 editors remain unchanged. */
        void setCompact588Layout (bool enable) noexcept { compact588Layout = enable; }
        [[nodiscard]] bool isCompact588Layout() const noexcept { return compact588Layout; }

        /** Strictly opt-in 960x654 compact header/footer mode for Mr Reverb v5.1 (default false). */
        void setCompact960x654Mode (bool enabled) noexcept { compact960x654Mode = enabled; }
        [[nodiscard]] bool isCompact960x654Mode() const noexcept { return compact960x654Mode; }
        /** Opt-in Mix Lock for preset recall / restore / Init (default false). */
        void setMixLockEnabled (bool locked) noexcept { mixLockEnabled = locked; }
        [[nodiscard]] bool isMixLockEnabled() const noexcept { return mixLockEnabled; }
        /** Recalls a named preset into the active bank (respecting Mix Lock if enabled). */
        void recallPreset (const juce::String& name, const std::map<std::string, float>& params, bool isUserPreset = false);
        /** Resets the active bank to default parameter values (respecting Mix Lock if enabled). */
        void initActiveBankToDefault();
        /** Refreshes the cached preset list (e.g. after saving or deleting a user preset). */
        void reloadPresets();
        [[nodiscard]] bool isCurrentPresetUser() const noexcept;
        [[nodiscard]] juce::String currentUserPresetName() const { return isCurrentPresetUser() ? loadedPresetName : juce::String(); }
        /** Seeds an inactive A/B bank snapshot without switching banks (used for Mr Reverb A/B defaults). */
        void seedBankSnapshot (int bankIndex, const juce::String& name, const std::map<std::string, float>& params);

        /** Returns the matching user preset file if the current parameters exactly match a saved user preset. */
        [[nodiscard]] juce::File activeUserPresetFile() const;
        [[nodiscard]] juce::String activeUserPresetName() const;

        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] float currentScale() const noexcept { return uiScale; }
        [[nodiscard]] bool isActiveOn() const noexcept;

        /** Usable inner area between header and footer (for custom plugin decks). */
        [[nodiscard]] juce::Rectangle<int> contentArea (juce::Rectangle<int> bounds, float scale) const noexcept;
        /** Maps a legacy logical faceplate body (below `legacyHeaderH`) cleanly into `contentArea`. */
        struct BodyFrame
        {
            float scale = 1.0f;
            float ox = 0.0f;
            float oy = 0.0f;
            juce::Rectangle<int> content;
        };
        [[nodiscard]] BodyFrame computeBodyFrame (juce::Rectangle<int> bounds, float scale,
                                                  int legacyBodyW, int legacyTotalH, int legacyHeaderH = 32) const noexcept;
        /** Standard v5 upper visualization deck (`x=12, y=79, w=936, h=222` on 960x508). */
        [[nodiscard]] juce::Rectangle<int> upperDeckArea (juce::Rectangle<int> bounds, float scale) const noexcept;
        /** Standard v5 lower single-row control deck (`x=12, y=311, w=936, h=132` on 960x508). */
        [[nodiscard]] juce::Rectangle<int> lowerDeckArea (juce::Rectangle<int> bounds, float scale) const noexcept;

        void showZoomMenu (juce::Point<int> screenPos);

        std::function<void (float)> onScaleRequested;
        std::function<void (float)> onSaveDefaultScale;
        std::function<void()> onResetDefaultScale;
        std::function<void()> onChromeStateChanged;
        std::function<void()> onPresetSelectorClicked;
        std::function<void()> onBypassToggled;
        std::function<void()> onZoomButtonClicked;

        /** Scoped 960x640 layout mode for Mr EQ v5.1 Dynamic (leaves all other PluginChrome views untouched). */
        void setMrEqLayout (bool enabled) noexcept { mrEqLayout = enabled; }
        void setSubtitleOverride (const juce::String& text) { subtitleOverride = text; }
        void setLoadedPresetOverride (const juce::String& name, const std::map<std::string, float>& baseline);
        [[nodiscard]] juce::File currentUserPresetFile() const;
        [[nodiscard]] juce::String currentChannelLabel() const { return channelLabel(); }
        [[nodiscard]] bool hasBankChanged() const;

        // Shared pure v5 metadata, painting & DSP visualization helpers (callable in headless tests)
        [[nodiscard]] static float clampScale (float s) noexcept { return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale); }
        [[nodiscard]] static ui::tabler::Icon familyIcon (dsp::EffectType t) noexcept;
        [[nodiscard]] static const char* familyLabel (dsp::EffectType t) noexcept;
        [[nodiscard]] static const char* shortSubtitle (dsp::EffectType t) noexcept;
        [[nodiscard]] static std::vector<size_t> primaryParamIndices (dsp::EffectType t);
        [[nodiscard]] static juce::String formatParamValue (const dsp::ParamSpec& spec, double value);

        static void paintChassis (juce::Graphics& g, juce::Rectangle<int> bounds, float scale);
        static void paintDeckCard (juce::Graphics& g, juce::Rectangle<float> rect, float scale);
        /** Paints the compact centered v5 inset readout pill (64-74px scaled, colour::canvas +
            colour::line border, bold monospace colour::accent value text). */
        static void paintKnobReadout (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text, float scale);

        /** Exact combined biquad magnitude response (dB) for Mr EQ's 5 filters (HPF, Low Shelf, Mid Bell, High Shelf, LPF). */
        [[nodiscard]] static double computeEqMagnitudeDb (double freqHz,
                                                          float lowCutHz,
                                                          float lowGainDb,
                                                          float midFreqHz,
                                                          float midGainDb,
                                                          float midQ,
                                                          float highGainDb,
                                                          float highCutHz,
                                                          double sampleRate = 48000.0) noexcept;

        /** Exact biquad magnitude response (dB) for Mr Low-pass filter (12 dB or 24 dB/oct). */
        [[nodiscard]] static double computeFilterMagnitudeDb (double freqHz,
                                                              float cutoffHz,
                                                              float resonance,
                                                              bool steep24dB,
                                                              double sampleRate = 48000.0) noexcept;

    private:
        struct IconButtonV5;
        struct PresetButtonV5;
        struct CopyBankButtonV5;
        struct ControlsToggleButtonV5;
        struct ControlsDrawer;
        struct ResizeGripV5;

        [[nodiscard]] model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelLabel() const;
        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        void reloadPresetList();
        void syncBankUi();
        void updatePresetLabel();

        juce::Component& host;
        Studio& studio;
        model::Id effectId;
        dsp::EffectType fxType;
        int baseWidth = standardWidth;
        int baseHeight = standardHeight;
        float uiScale = 1.0f;

        std::unique_ptr<IconButtonV5> prevPresetBtn;
        std::unique_ptr<PresetButtonV5> presetSelectorBtn;
        std::unique_ptr<IconButtonV5> nextPresetBtn;
        std::unique_ptr<IconButtonV5> restorePresetBtn;
        ui::Segmented abSelector { { { "A", {}, "Bank A" }, { "B", {}, "Bank B" } } };
        std::unique_ptr<CopyBankButtonV5> copyAbBtn;
        ui::PillSwitch activeSwitch { "Active", "Bypass", ui::colour::accent };

        std::unique_ptr<ControlsToggleButtonV5> controlsBtn;
        juce::ComboBox keyBox;
        juce::TextButton zoomBtn { "100%" };
        std::unique_ptr<ResizeGripV5> resizeGrip;
        std::unique_ptr<ControlsDrawer> controlsDrawer;

        int activeBank = 0;
        std::map<std::string, float> bankParams[2];
        bool bankInitialised[2] { false, false };
        struct PresetEntry { juce::String name; std::map<std::string, float> params; bool isUser = false; juce::File userFile; };
        std::vector<PresetEntry> presetList;
        int currentPresetIndex = -1;
        std::map<std::string, float> loadedPresetBaseline;
        juce::String loadedPresetName { "Default" };
        bool currentPresetIsUser = false;
        std::map<std::string, float> bankBaseline[2];
        juce::String bankPresetName[2] { "Default", "Default" };
        bool bankPresetIsUser[2] { false, false };
        bool mrEqLayout = false;
        juce::String subtitleOverride;
        bool compact588Layout = false;
        bool compact960x654Mode = false;
        bool mixLockEnabled = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginChrome)
    };
}
