#pragma once

#include <juce_core/juce_core.h>

namespace ms::app
{
    /** Compile-time generated identity accessors (implemented in generated BuildId.cpp). */
    [[nodiscard]] const char* buildId() noexcept;
    [[nodiscard]] const char* productVersionString() noexcept;
    [[nodiscard]] int buildNumberValue() noexcept;
    [[nodiscard]] int buildAttemptValue() noexcept;
    [[nodiscard]] const char* buildKindString() noexcept;
    [[nodiscard]] const char* mergeCommitString() noexcept;

    /** Structured build identity for the running binary (ADR-0169 / FIX-01).
        Never derived from network requests, PR numbers, or previous installations. */
    struct BuildInfo
    {
        juce::String productVersion;   ///< Semantic product version from root CMakeLists.txt (e.g. "0.1.0")
        int buildNumber = 0;           ///< CI GITHUB_RUN_NUMBER (> 0 for CI/Release builds, 0 for local builds)
        int buildAttempt = 0;          ///< CI GITHUB_RUN_ATTEMPT (> 0 for CI/Release builds, 0 for local builds)
        juce::String revision;         ///< Short Git commit (e.g. "a283865"), or "unknown" without Git
        juce::String mergeRevision;    ///< Distinct merge-test commit when CI checks out a PR merge ref
        juce::String buildType;        ///< "CI", "Release", or "Local"
        juce::String platform;         ///< "Windows", "macOS", or "Linux"
        juce::String packageKind;      ///< "installed", "portable", "AppImage", "bundle", or "local"

        [[nodiscard]] bool isCiBuild() const noexcept { return buildNumber > 0; }
        [[nodiscard]] bool hasKnownRevision() const noexcept
        {
            const auto r = revision.trim().toLowerCase();
            return r.isNotEmpty() && r != "local" && r != "unknown";
        }
    };

    namespace buildinfo
    {
        /** Current host OS short label ("Windows", "macOS", "Linux"). */
        [[nodiscard]] juce::String currentPlatform();

        /** Collects the running binary's BuildInfo using generated BuildId.cpp symbols and `packageKind`. */
        [[nodiscard]] BuildInfo current (const juce::String& packageKind);

        /** Compact parenthetical label for the window title bar:
            - CI / Release: "Build 482" (never exposes user paths or song data)
            - Local with Git: "Local build · a283865"
            - Local without Git: "Local build" */
        [[nodiscard]] juce::String shortBuildLabel (const BuildInfo&);

        /** Single shared main-window title formatter used on startup, open, edit, dirty, save, rename and undo.
            Example: "Slipping Like Sand * | Mr Music Studio v0.1.0 (Build 482)" */
        [[nodiscard]] juce::String windowTitle (const juce::String& songTitle, bool isDirty, const BuildInfo&);

        /** Single-line build description used in session logs and `--version`.
            Preserves machine-readable tokens `build <revision>` and `<packageKind>` for packaging smoke tests
            while exposing `Build <number>` and `attempt <n>` when present. */
        [[nodiscard]] juce::String describeBuild (const BuildInfo&);

        /** Full `--version` output line (without trailing newline). */
        [[nodiscard]] juce::String cliVersionLine (const BuildInfo&);

        /** Dialog title for Help -> About Mr Music Studio. */
        [[nodiscard]] juce::String aboutTitle (const BuildInfo&);

        /** Structured diagnostic block for About and "Copy build info".
            Strictly contains build metadata only — zero user paths, song names, or credentials. */
        [[nodiscard]] juce::String copyableBuildInfo (const BuildInfo&, const juce::String& osDetails = {});
    }
}
