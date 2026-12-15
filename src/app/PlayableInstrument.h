#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/** F09 · Create a Playable Instrument (ADR-0161): multi-zone key/velocity/round-robin/release
    mapping, automatic sampling capture of permitted instruments with size estimate/progress/cancel,
    and portable .msinstrument ZIP packages independent of the source plugin. */
namespace ms::app::playableInstrument
{
    inline constexpr const char* packageExtension = ".msinstrument";

    struct AutoSampleConfig
    {
        int lowKey = 36;                           ///< C2
        int highKey = 72;                          ///< C5
        int keyStep = 6;                           ///< semitones between sampled root keys (1..24)
        std::vector<int> velocities { 55, 115 };   ///< sorted MIDI velocities (1..127)
        int roundRobins = 1;                       ///< alternate takes per key/velocity (1..4)
        bool captureRelease = false;               ///< capture optional note-off release sample
        double noteHoldSeconds = 0.8;              ///< duration note is held before note-off
        double releaseTailSeconds = 0.45;          ///< decay tail captured after note-off
        double sampleRate = 48000.0;
    };

    struct CaptureEstimate
    {
        int rootKeys = 0;
        int velocityLayers = 0;
        int roundRobins = 0;
        int totalFiles = 0;
        std::int64_t estimatedBytes = 0;
    };

    struct PackageLimits
    {
        int maxEntries = 1024;
        std::int64_t maxUncompressedBytes = 1024LL * 1024 * 1024;   ///< 1 GiB
        std::int64_t maxJsonBytes = 16LL * 1024 * 1024;             ///< 16 MiB
    };

    using ProgressCallback = std::function<void (int doneSteps, int totalSteps, const juce::String& status)>;

    /** Returns the list of sampled root keys and exact disk/file estimate for `config`. */
    [[nodiscard]] std::vector<int> sampledKeysFor (const AutoSampleConfig& config);
    [[nodiscard]] CaptureEstimate estimateCapture (const AutoSampleConfig& config);

    /** Returns non-empty error string if the instrument is not permitted to be auto-sampled
        (e.g. missing instrument or blocked/quarantined plugin). */
    [[nodiscard]] std::string checkCapturePermitted (const model::Project& song,
                                                     model::Id instrumentId,
                                                     const std::function<bool (const std::string& pluginPath)>& isPluginBlocked = {});

    /** Captures a permitted instrument from `song` offline using an isolated ProjectPlayer (never
        mutates `song` or existing instruments). Writes 24-bit WAV zone samples into `outputFolder`
        and fills `outSettings`. On cancellation, deletes partial outputs and returns failure with
        `cancelledOut = true`. */
    [[nodiscard]] core::Result captureInstrument (const model::Project& song,
                                                  model::Id instrumentId,
                                                  const AutoSampleConfig& config,
                                                  const juce::File& outputFolder,
                                                  model::SamplerSettings& outSettings,
                                                  bool* cancelledOut = nullptr,
                                                  const ProgressCallback& progress = {},
                                                  const std::atomic<bool>* cancel = nullptr,
                                                  const std::function<bool (const std::string&)>& isPluginBlocked = {});

    /** Saves a multi-zone playable instrument as a self-contained portable .msinstrument ZIP package
        (`instrument.json` + `Samples/*.wav`) completely independent of any source plugin. */
    [[nodiscard]] core::Result savePackage (const std::string& instrumentName,
                                            const model::SamplerSettings& settings,
                                            const juce::File& destinationFile);

    /** Validates and loads a portable .msinstrument ZIP package, extracting its WAV zone samples into
        `mediaExtractFolder`. Rejects path traversal and oversized archives. */
    [[nodiscard]] core::Result loadPackage (const juce::File& packageFile,
                                            const juce::File& mediaExtractFolder,
                                            std::string& outName,
                                            model::SamplerSettings& outSettings,
                                            const PackageLimits& limits = {});
}
