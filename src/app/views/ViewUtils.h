#pragma once

#include "../Studio.h"
#include "../Theme.h"
#include "../ui/Widgets.h"

#include <cmath>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ms::app
{
    /** The effects buses offered in routing menus: built-in effect id and name (ADR-0043). */
    [[nodiscard]] inline const std::vector<std::pair<std::string, std::string>>& effectsBusKinds()
    {
        static const std::vector<std::pair<std::string, std::string>> kinds {
            { "reverb", "Reverb" }, { "delay", "Delay" }, { "chorus", "Chorus" }, { "phaser", "Phaser" } };
        return kinds;
    }

    /** Width of the dock's view switcher, drawn over the left of each docked view's header:
        names and icons when the dock is wide, icons only (names in tooltips) when it is not,
        so each view keeps room for its own header controls (ADR-0079). */
    inline constexpr int dockTabsWidthFull = 865, dockTabsWidthCompact = 510, dockTabsCompactBelow = 1360;
    [[nodiscard]] inline int dockTabsWidthFor (int dockWidth) noexcept
    {
        return dockWidth >= dockTabsCompactBelow ? dockTabsWidthFull : dockTabsWidthCompact;
    }

    /** Grid snap shared by the arrangement and the piano roll. New values go at the end
        (the numbers are kept in settings); menus list them in musical order. */
    enum class Snap { off, sixteenth, eighth, beat, bar, thirtySecond, sixteenthTriplet, eighthTriplet, quarterTriplet, half };

    [[nodiscard]] inline double snapBeats (Snap s, double beatsPerBar) noexcept
    {
        switch (s)
        {
            case Snap::thirtySecond:     return 0.125;
            case Snap::sixteenthTriplet: return 1.0 / 6.0;
            case Snap::sixteenth:        return 0.25;
            case Snap::eighthTriplet:    return 1.0 / 3.0;
            case Snap::eighth:           return 0.5;
            case Snap::quarterTriplet:   return 2.0 / 3.0;
            case Snap::beat:             return 1.0;
            case Snap::half:             return 2.0;
            case Snap::bar:              return beatsPerBar;
            case Snap::off:              break;
        }
        return 0.0;
    }

    [[nodiscard]] inline double snapBeat (double beat, Snap s, double beatsPerBar) noexcept
    {
        const auto step = snapBeats (s, beatsPerBar);
        return step > 0.0 ? std::round (beat / step) * step : beat;
    }

    [[nodiscard]] inline double snapDown (double beat, Snap s, double beatsPerBar) noexcept
    {
        const auto step = snapBeats (s, beatsPerBar);
        return step > 0.0 ? std::floor (beat / step + 1.0e-9) * step : beat;
    }

    /** The snap choices in menu order, with their labels. */
    inline constexpr std::pair<Snap, const char*> snapChoices[] {
        { Snap::off, "Snap: off" },          { Snap::thirtySecond, "Snap: 1/32" }, { Snap::sixteenthTriplet, "Snap: 1/16 triplet" },
        { Snap::sixteenth, "Snap: 1/16" },   { Snap::eighthTriplet, "Snap: 1/8 triplet" }, { Snap::eighth, "Snap: 1/8" },
        { Snap::quarterTriplet, "Snap: 1/4 triplet" }, { Snap::beat, "Snap: beat" }, { Snap::half, "Snap: 1/2" },
        { Snap::bar, "Snap: bar" } };

    inline void fillSnapMenu (juce::ComboBox& box)
    {
        int id = 0;
        for (const auto& [snap, label] : snapChoices)
            box.addItem (label, ++id);
    }

    [[nodiscard]] inline Snap snapFromMenu (int id) noexcept
    {
        const auto index = juce::jlimit (0, static_cast<int> (std::size (snapChoices)) - 1, id - 1);
        return snapChoices[index].first;
    }
    [[nodiscard]] inline int menuFromSnap (Snap s) noexcept
    {
        for (size_t i = 0; i < std::size (snapChoices); ++i)
            if (snapChoices[i].first == s)
                return static_cast<int> (i) + 1;
        return 1;
    }

    /** "bar.beat.sixteenth", one-based, e.g. 3.2.1 */
    [[nodiscard]] inline juce::String formatPosition (double beat, double beatsPerBar)
    {
        beat = std::max (0.0, beat);
        const auto bar = static_cast<int> (std::floor (beat / beatsPerBar));
        const auto inBar = beat - bar * beatsPerBar;
        const auto beatInBar = static_cast<int> (std::floor (inBar));
        const auto sixteenth = static_cast<int> (std::floor ((inBar - beatInBar) * 4.0));
        return juce::String (bar + 1).paddedLeft ('0', 3) + "." + juce::String (beatInBar + 1) + "." + juce::String (sixteenth + 1);
    }

    [[nodiscard]] inline juce::String formatSeconds (double seconds)
    {
        seconds = std::max (0.0, seconds);
        const auto minutes = static_cast<int> (seconds / 60.0);
        const auto rest = seconds - minutes * 60.0;
        return juce::String (minutes) + ":" + juce::String (rest, 2).paddedLeft ('0', 5);
    }

    /** Drag-and-drop payloads between panels, e.g. "pattern:12", "builtin:kick:keys",
        "plugin:/path/x.vst3", "audio:/path/take.wav". */
    namespace drag
    {
        [[nodiscard]] inline juce::String kindOf (const juce::var& d) { return d.toString().upToFirstOccurrenceOf (":", false, false); }
        [[nodiscard]] inline juce::String payloadOf (const juce::var& d) { return d.toString().fromFirstOccurrenceOf (":", false, false); }
    }

    [[nodiscard]] inline bool isAudioFile (const juce::File& f)
    {
        return f.hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
    }

    [[nodiscard]] inline bool isPluginFile (const juce::File& f)
    {
        return f.hasFileExtension ("vst3;clap;component;lv2");
    }

    /** Registers (or clears) the main application window so child windows and dialogs always
        locate the single monitor where Music Studio is displayed or maximized (ADR-0125). */
    void setAppMainWindow (juce::Component* mainWindow) noexcept;
    [[nodiscard]] juce::Component* appMainWindow() noexcept;

    /** Usable screen area (`userArea`, excluding taskbar/dock) of the single monitor displaying
        Music Studio (falling back to `anchor`'s monitor, then primary display). Never returns the
        multi-monitor union `getTotalBounds()`. */
    [[nodiscard]] juce::Rectangle<int> activeMonitorArea (const juce::Component* anchor = nullptr);

    /** Centres `window` strictly within `activeMonitorArea(anchor)` (with an optional diagonal
        cascade step so multiple floating windows do not stack identically) and clamps to that
        single monitor's usable bounds. */
    void centreWindowOnActiveMonitor (juce::Component& window, const juce::Component* anchor = nullptr, int cascadeIndex = 0);

    /** Launches a JUCE DialogWindow centred strictly on the single monitor displaying Music Studio. */
    juce::DialogWindow* launchDialogOnActiveMonitor (juce::DialogWindow::LaunchOptions& options, const juce::Component* anchor = nullptr);

    /** Floating window that owns a plugin editor. Closing it destroys the editor. Above the
        editor sits the preset bar (ADR-0066): load and save presets, store a spare state and
        swap with it, to compare two settings. */
    class PluginWindow final : public juce::DocumentWindow
    {
    public:
        PluginWindow (const juce::String& title, std::unique_ptr<juce::Component> content)
            : DocumentWindow (title, ui::colour::panel, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content.release(), true);
            setResizable (false, false);
            centreWindowOnActiveMonitor (*this);
            setAlwaysOnTop (true);   // several effect and plugin windows stay visible together (ADR-0088)
            setVisible (true);
            toFront (true);
        }

        void closeButtonPressed() override { setVisible (false); clearContentComponent(); }
    };

    /** General MIDI sounds as submenus (16 families of 8, then the drum kits). Item ids are
        `firstId + program` for sounds and `firstId + 128 + program` for kits; the current
        sound is ticked. Decode a result with generalMidiChoice. */
    void addGeneralMidiItems (juce::PopupMenu&, int firstId, int currentBank = -1, int currentProgram = -1);
    /** {bank, program} for an id from addGeneralMidiItems, or nothing if it is not one. */
    [[nodiscard]] std::optional<std::pair<int, int>> generalMidiChoice (int menuResult, int firstId) noexcept;

    /** The colour of the n-th take of a group (0-based), the same in the arrangement and
        the take editor. */
    [[nodiscard]] inline juce::Colour takeColour (size_t index)
    {
        return ui::contentColour (model::paletteColour (static_cast<int> (index % 8) + 2));
    }

    /** One take's lane: its clips, and a bright outline where the comp plays it. Used by the
        Takes tab and by the lanes under a track (ADR-0218). `beatToX` gives x in `row`'s space. */
    void drawTakeLane (juce::Graphics&, Studio&, const model::TakeGroup&, size_t takeIndex, juce::Rectangle<int> row,
                       const std::function<float (double)>& beatToX);

    /** Display options for drawWaveform() (ADR-0129). */
    struct WaveformOptions
    {
        double crossfadeInBeats = 0.0;
        double crossfadeOutBeats = 0.0;
        bool applyEnvelope = true;    ///< apply clip gain, fades and auto-crossfades visually
        bool splitStereo = true;      ///< split L/R lanes when stereo and tall enough (>= 42 px)
        bool showLoopSeams = true;    ///< vertical dashed seams at audio loop boundaries
        bool showClipCaps = true;     ///< danger cap marks where gained peaks exceed 0 dBFS
    };

    /** Zoom-adaptive min/max + RMS waveform of the part of `asset` that `clip` plays, filling `area`. */
    void drawWaveform (juce::Graphics& g, const engine::AudioAsset& asset, const model::Clip& clip, double bpm,
                       juce::Rectangle<float> area, juce::Colour c, WaveformOptions options = {});

    /** Opens (or focuses) the editor window of a hosted plugin, with the preset bar when `studio`
        is given (`pluginPath` names the plugin file presets belong to). One window per plugin. */
    void showPluginEditor (engine::HostedPlugin* plugin, const juce::String& title, Studio* studio = nullptr,
                           const juce::String& pluginPath = {});
    /** Closes every plugin window (before the plugins are destroyed). */
    void closeAllPluginEditors();
    /** Closes windows whose plugin is no longer part of the song. */
    void closePluginEditorsExcept (const std::vector<engine::HostedPlugin*>& alive);
    /** Refreshes ONLY the DAW host frame/bar around open third-party plugin editors on theme change,
        never forcing a third-party editor repaint or invalid callback (UI-06). */
    void refreshPluginWindowHostFrames();
    /** True when any visible editor window belongs to the plugin at `normalizedPathKey`. */
    [[nodiscard]] bool hasOpenPluginEditorForPath (const juce::String& normalizedPathKey);

    /** A mixer channel's part colour (ADR-0087): the colour of the first instrument, then the
        first track, that plays through it, so the mixer and Routing match the tracks. The
        master and channels nothing plays through give `fallback`. */
    [[nodiscard]] juce::Colour partColour (const model::Project&, int channel, juce::Colour fallback);

    /** An effects bus holding one built-in effect (ADR-0088): any effect, not only the four
        send effects. Send effects (those with a "mix") run fully wet; the others as they are,
        so a compressor bus is parallel compression. Returns the bus or -1. */
    int makeEffectsBus (model::Project&, const std::string& effectType, const std::string& label);

    /** Fills a "New effects bus" menu (ADR-0088): the four send effects, every other built-in
        effect under "Other effects", and scanned plugin effects under "Plugin" when `plugins`
        lists any. `builtIn` gets (type, label); `plugin` gets (path, name). */
    void addEffectsBusItems (juce::PopupMenu&, const engine::PluginCatalog* plugins,
                             std::function<void (std::string type, std::string label)> builtIn,
                             std::function<void (juce::String path, juce::String name)> plugin,
                             const engine::PluginPolicy* policy = nullptr);

    /** Asks for a new name for a pattern and applies it as one undo step (ADR-0087). Used by
        the rack's pattern box, the pattern clip menu and the picker panel. */
    void askToRenamePattern (Studio& studio, model::Id patternId);
}
