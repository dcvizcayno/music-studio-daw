#pragma once

#include "ViewUtils.h"
#include "../SetupSettings.h"

namespace ms::app
{
    /** Setup: the app-wide settings that belong to this computer rather than to a song
        (ADR-0057). Four pages:

        - Audio: driver (ASIO, WASAPI, DirectSound, Core Audio, ALSA, JACK), output and input
          device, sample rate, buffer length with its delay in milliseconds, the driver's own
          panel (ASIO), live status, underruns and load, and how audio clips are resampled.
        - MIDI: input devices (on and off per device, with an activity light each), whether
          inputs play instruments, the outputs found, and a monitor of incoming messages.
        - Files: the songs folder, extra Browser folders for samples and loops, extra plugin
          folders and a rescan.
        - Local AI: which model the co-producer uses and, for a local model in Ollama, how
          much of it sits in GPU memory.

        Every change applies at once and is saved per user in app.settings. */
    class SetupWindow final : public juce::DocumentWindow
    {
    public:
        enum class Page { audio, midi, files, thirdPartyPlugins, localAi, shortcuts, appearance };

        struct Hooks
        {
            std::function<void()> foldersChanged;           ///< rescan the Browser and plugins
            std::function<void()> openCoProducerSettings;   ///< the co-producer's own dialog
            std::function<void()> shortcutsChanged;         ///< refresh menus, tooltips and status bar (ADR-0182)
        };

        SetupWindow (Studio&, juce::PropertiesFile& settings, Hooks);
        ~SetupWindow() override;

        void showPage (Page);
        /** Opens Setup > Third-party plugins directly on a sub-tab (0 Plugins, 1 Scan, 2 Collections, 3 Quarantine). */
        void showThirdPartyTab (int subTabIndex);
        void closeButtonPressed() override;
        /** Reverts any active Live Preview and asks Save/Discard/Cancel if Appearance has an unsaved draft. */
        void requestCloseOrLeave (std::function<void (bool allowed)> then);
        /** Direct access to the embedded Appearance / Theme Manager view (screenshots & tests). */
        [[nodiscard]] class LooksView* appearanceView();

        /** For screenshots: the window's content at its current size. */
        [[nodiscard]] juce::Component& content();

        class Content;

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SetupWindow)
    };
}
