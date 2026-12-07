#pragma once

#include "../Studio.h"
#include "../Theme.h"
#include "../ui/Widgets.h"

#include <cmath>
#include <optional>

namespace ms::app
{
    /** Width of the dock's view switcher, drawn over the left of each docked view's header. */
    inline constexpr int dockTabsWidth = 500;

    /** Grid snap shared by the arrangement and the piano roll. */
    enum class Snap { off, sixteenth, eighth, beat, bar };

    [[nodiscard]] inline double snapBeats (Snap s, double beatsPerBar) noexcept
    {
        switch (s)
        {
            case Snap::sixteenth: return 0.25;
            case Snap::eighth:    return 0.5;
            case Snap::beat:      return 1.0;
            case Snap::bar:       return beatsPerBar;
            case Snap::off:       break;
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
        return step > 0.0 ? std::floor (beat / step) * step : beat;
    }

    inline void fillSnapMenu (juce::ComboBox& box)
    {
        box.addItem ("Snap: off", 1);
        box.addItem ("Snap: 1/16", 2);
        box.addItem ("Snap: 1/8", 3);
        box.addItem ("Snap: beat", 4);
        box.addItem ("Snap: bar", 5);
    }

    [[nodiscard]] inline Snap snapFromMenu (int id) noexcept { return static_cast<Snap> (juce::jlimit (0, 4, id - 1)); }
    [[nodiscard]] inline int menuFromSnap (Snap s) noexcept { return static_cast<int> (s) + 1; }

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

    /** Floating window that owns a plugin editor. Closing it destroys the editor. */
    class PluginWindow final : public juce::DocumentWindow
    {
    public:
        PluginWindow (const juce::String& title, std::unique_ptr<juce::Component> editor)
            : DocumentWindow (title, ui::colour::panel, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (editor.release(), true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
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

    /** Opens (or focuses) the editor window of a hosted plugin. One window per plugin. */
    /** The colour of the n-th take of a group (0-based), the same in the arrangement and
        the take editor. */
    [[nodiscard]] inline juce::Colour takeColour (size_t index)
    {
        return ui::contentColour (model::paletteColour (static_cast<int> (index % 8) + 2));
    }

    /** Min/max waveform of the part of `asset` that `clip` plays, filling `area`. */
    void drawWaveform (juce::Graphics& g, const engine::AudioAsset& asset, const model::Clip& clip, double bpm,
                       juce::Rectangle<float> area, juce::Colour c);

    void showPluginEditor (engine::HostedPlugin* plugin, const juce::String& title);
    /** Closes every plugin window (before the plugins are destroyed). */
    void closeAllPluginEditors();
    /** Closes windows whose plugin is no longer part of the song. */
    void closePluginEditorsExcept (const std::vector<engine::HostedPlugin*>& alive);
}
