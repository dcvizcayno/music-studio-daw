#pragma once

#include <ms/engine/PluginPolicy.h>

#include <juce_core/juce_core.h>

#include <optional>

namespace ms::engine
{
    /** Durable crash-recovery marker written right before a live third-party plugin operation
        (load, state restore, prepare, editor open) and cleared immediately when it returns
        (ADR-0149). If a third-party binary hard-crashes the host process, this file stays on
        disk so the next launch can automatically quarantine the culprit and offer Safe Recovery. */
    struct PendingPluginLoad
    {
        juce::String path;
        juce::String name;
        juce::String stage;          ///< "load", "restoreState", "prepare", "editor"
        juce::String song;
        juce::String startedAtUtc;
        int pid = 0;

        [[nodiscard]] QuarantineReason quarantineReason() const noexcept;
    };

    class PluginLoadMarker
    {
    public:
        /** Default path: <app data>/Music Studio/plugin-load-active.json. */
        [[nodiscard]] static juce::File defaultMarkerFile();

        /** Atomically writes and flushes the active load marker. Message thread only. */
        static bool write (const juce::File& file, const PendingPluginLoad& info);

        /** Removes the marker after the plugin call completes cleanly. */
        static void clear (const juce::File& file);

        /** Reads an un-cleared marker left behind by an unexpected crash. */
        [[nodiscard]] static std::optional<PendingPluginLoad> read (const juce::File& file);

        /** RAII guard for message-thread plugin operations. */
        class ScopedGuard
        {
        public:
            ScopedGuard (juce::File markerFile, const PendingPluginLoad& info);
            ~ScopedGuard();

            ScopedGuard (const ScopedGuard&) = delete;
            ScopedGuard& operator= (const ScopedGuard&) = delete;

        private:
            juce::File file;
            bool active = false;
        };
    };
}
