#pragma once

#include <ms/core/CallbackStats.h>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>

namespace ms::app::setup
{
    /** The per-user settings file, "Music Studio/app.settings" in the app-data folder. One
        place for its options so every reader opens the same file. */
    [[nodiscard]] juce::PropertiesFile::Options appSettingsOptions();

    /** Per-user keyboard shortcut overrides file ("shortcuts.json") stored beside app.settings (ADR-0182). */
    [[nodiscard]] juce::File shortcutsOverridesFile();

    /** Per-user external Themes root folder ("Themes") stored beside app.settings (ADR-0195). */
    [[nodiscard]] juce::File themesRootFolder();

    /** Global reduced-motion flag (UI framework v5, ADR-0195). Lock-free atomic read safe on UI timers. */
    [[nodiscard]] bool reducedMotionEnabled() noexcept;
    void setReducedMotionEnabled (bool enabled) noexcept;

    /** Keys in app.settings written by the Setup window. */
    namespace key
    {
        inline constexpr const char* audioDevice = "audioDeviceState";   ///< AudioDeviceManager XML
        inline constexpr const char* midiInputPlays = "midiInputPlays";
        inline constexpr const char* midi2Input = "midi2Input";          ///< MIDI 2.0 input through UMP (ADR-0104), off by default
        inline constexpr const char* resampling = "resampling";          ///< 0 linear, 1 cubic, 2 sinc
        inline constexpr const char* songsFolder = "songsFolder";
        inline constexpr const char* sampleFolders = "sampleFolders";    ///< one path per line
        inline constexpr const char* pluginFolders = "pluginFolders";    ///< one path per line
        inline constexpr const char* scanPluginsOnStartup = "scanPluginsOnStartup";   ///< incremental scan on launch (ADR-0149)
        inline constexpr const char* audioLogOn = "audioLogOn";          ///< the audio logger (ADR-0084)
        inline constexpr const char* audioLogMinutes = "audioLogMinutes";
        inline constexpr const char* audioLogBeforeEffects = "audioLogBeforeEffects";
        inline constexpr const char* inputHistorySeconds = "inputHistorySeconds";   ///< P3-F01 preferred duration (capture always defaults OFF)
        inline constexpr const char* inputHistoryFirst = "inputHistoryFirst";
        inline constexpr const char* inputHistoryChannels = "inputHistoryChannels";
        inline constexpr const char* controlRoomJson = "controlRoomJson";             ///< P2-1 per-machine isolated Control Room / Monitor Bus (ADR-0175)
        inline constexpr const char* mrTranslateJson = "mrTranslateJson";             ///< Monitor-only Mr Translate per-machine preferences (ADR-0200)
        inline constexpr const char* mrToneDefaultScale = "mrToneDefaultScale";   ///< default GUI scale 0.5..2.0 for new Mr Tone EQ instances (ADR-0123)
        inline constexpr const char* mrTunerDefaultScale = "mrTunerDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Tuner instances (ADR-0135)
        inline constexpr const char* mrUtilityDefaultScale = "mrUtilityDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Utility instances (ADR-0136)
        inline constexpr const char* mrGlueDefaultScale = "mrGlueDefaultScale";       ///< default GUI scale 0.5..2.0 for new Mr Glue instances (ADR-0137)
        inline constexpr const char* mrMultiCompDefaultScale = "mrMultiCompDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr MultiComp instances (ADR-0138)
        inline constexpr const char* mrDoublerDefaultScale = "mrDoublerDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Doubler instances (ADR-0139)
        inline constexpr const char* mrAutoPitchDefaultScale = "mrAutoPitchDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr AutoPitch instances (ADR-0140)
        inline constexpr const char* mrDenoiseDefaultScale = "mrDenoiseDefaultScale";     ///< default GUI scale 0.5..2.0 for new Mr Denoise instances (ADR-0141)
        inline constexpr const char* mrFlangerDefaultScale = "mrFlangerDefaultScale";     ///< default GUI scale 0.5..2.0 for new Mr Flanger instances (ADR-0142)
        inline constexpr const char* mrTremoloDefaultScale = "mrTremoloDefaultScale";     ///< default GUI scale 0.5..2.0 for new Mr Tremolo instances (ADR-0143)
        inline constexpr const char* mrAmpDefaultScale = "mrAmpDefaultScale";             ///< default GUI scale 0.5..2.0 for new Mr Amp instances (ADR-0144)
        inline constexpr const char* mrToneShaperDefaultScale = "mrToneShaperDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Tone Shaper instances (ADR-0145)
        inline constexpr const char* mrPoorManTecDefaultScale = "mrPoorManTecDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr PoorMan Tec instances (ADR-0146)
        inline constexpr const char* mrSolidEqDefaultScale = "mrSolidEqDefaultScale";       ///< default GUI scale 0.5..2.0 for new Mr Solid-EQ instances (ADR-0147)
        inline constexpr const char* mrTapeDefaultScale = "mrTapeDefaultScale";             ///< default GUI scale 0.5..2.0 for new Mr Tape instances (ADR-0148)
        inline constexpr const char* mrVocalRiderDefaultScale = "mrVocalRiderDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Vocal Rider instances (ADR-0152)
        inline constexpr const char* mrMuCompDefaultScale = "mrMuCompDefaultScale";         ///< default GUI scale 0.5..2.0 for new Mr MUComp instances (ADR-0185)
        inline constexpr const char* mrDiodeCrushDefaultScale = "mrDiodeCrushDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Di-ODECrush instances (ADR-0186)
        inline constexpr const char* mrComperoDefaultScale = "mrComperoDefaultScale";       ///< default GUI scale 0.5..2.0 for new Mr Compero instances (ADR-0187)
        inline constexpr const char* mrOssDefaultScale = "mrOssDefaultScale";               ///< default GUI scale 0.5..2.0 for new Mr OSS instances (ADR-0188)
        inline constexpr const char* mrMachinistDefaultScale = "mrMachinistDefaultScale";     ///< default GUI scale 0.5..2.0 for new Mr Machinist instances (ADR-0190)
        inline constexpr const char* mrSootherDefaultScale = "mrSootherDefaultScale";         ///< default GUI scale 0.5..2.0 for new Mr. Soother instances (ADR-0193)
        inline constexpr const char* mrFabPiDefaultScale = "mrFabPiDefaultScale";             ///< default GUI scale 0.5..2.0 for new Mr. Fab-pi instances (ADR-0192)
    inline constexpr const char* mrBossDefaultScale = "mrBossDefaultScale";             ///< default GUI scale 0.5..2.0 for new Mr Boss instances (ADR-0191)
    inline constexpr const char* mrBritieDefaultScale = "mrBritieDefaultScale";         ///< default GUI scale 0.5..2.0 for new Mr Britie instances (ADR-0189)
        inline constexpr const char* mrLovendorDefaultScale = "mrLovendorDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Lovendor instances (ADR-0197)
        inline constexpr const char* mrAirDefaultScale = "mrAirDefaultScale";           ///< default GUI scale 0.5..2.0 for new Mr Air instances (ADR-0216)
        inline constexpr const char* mrClarAirDefaultScale = "mrClarAirDefaultScale";   ///< default GUI scale 0.5..2.0 for new Mr ClarAir instances (ADR-0217)
        inline constexpr const char* mrEqDefaultScale = "mrEqDefaultScale";             ///< default GUI scale 0.5..2.0 for new Mr EQ instances
        inline constexpr const char* mrCompressorDefaultScale = "mrCompressorDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Compressor v5.1 instances
        inline constexpr const char* mrReverbDefaultScale = "mrReverbDefaultScale";     ///< default GUI scale 0.5..2.0 for new Mr Reverb instances (v5.1)
        inline constexpr const char* studioEqDefaultScale = "studioEqDefaultScale";     ///< default GUI scale 0.5..2.0 for new Mr Studio EQ instances (v5.1)
        inline constexpr const char* mrSpectralDelayDefaultScale = "mrSpectralDelayDefaultScale"; ///< default GUI scale 0.5..2.0 for new Mr Spectral Delay instances (v5.1)
        inline constexpr const char* reducedMotion = "reducedMotion";                   ///< reduce decorative/reel/needle motion (ADR-0195)
        inline constexpr const char* publishLookEnabled = "publishLookEnabled";         ///< opt-in current-look.json publishing (off by default)
        inline constexpr const char* publishLookFolder = "publishLookFolder";           ///< user-approved exchange folder for current-look.json
    }

    /** The audio logger's lengths: 1, 2, 5 or 10 minutes. Anything else becomes the nearest. */
    [[nodiscard]] int validLogMinutes (int minutes) noexcept;

    /** Where songs, samples and extra plugins live (Setup > Files). */
    struct Folders
    {
        juce::File songs;
        juce::StringArray samples;   ///< extra Browser folders, beside Music/Music Studio
        juce::StringArray plugins;   ///< extra plugin folders, beside the standard ones
    };

    /** New songs go to Documents/Music Studio/Songs. A user who already keeps songs in the
        folder earlier versions used (Music/Music Studio/Songs) keeps that one. */
    [[nodiscard]] juce::File defaultSongsFolder (const juce::File& documents, const juce::File& earlierSongs);
    [[nodiscard]] juce::File defaultSongsFolder();

    [[nodiscard]] Folders loadFolders (const juce::PropertiesFile&);
    void saveFolders (juce::PropertiesFile&, const Folders&);

    /** One absolute path per line; blanks, relative paths and repeats are dropped. */
    [[nodiscard]] juce::StringArray splitFolders (const juce::String&);
    [[nodiscard]] juce::String joinFolders (const juce::StringArray&);

    /** Adds `folder` unless it is already listed, is inside a listed folder, or is the
        program's own folder. Returns why not, or empty when it was added. */
    [[nodiscard]] juce::String addFolder (juce::StringArray& list, const juce::File& folder, const juce::File& programFolder);

    /** "512 samples (10.7 ms)" at the given rate. */
    [[nodiscard]] juce::String describeBuffer (int samples, double sampleRate);
    /** Whole milliseconds with one decimal for a sample count. */
    [[nodiscard]] double samplesToMs (int samples, double sampleRate);

    // The performance check in Setup > Audio (ADR-0214)
    /** "average 27%   99% under 32%   longest 38%", as shares of the time a buffer lasts. */
    [[nodiscard]] juce::String describeLoad (const core::CallbackStats::Reading&);
    /** "0 missed by Music Studio   |   2 started late by the system (worst 21.4 ms)". */
    [[nodiscard]] juce::String describeMisses (const core::CallbackStats::Reading&);
    /** The time the app really has for a buffer, in ms, when an ASIO driver reports an output delay
        shorter than the buffer; otherwise 0. Such a driver asks for the sound that long before it plays,
        so a longer buffer adds work without adding time. Other driver types report the delay differently. */
    [[nodiscard]] double shortDriverDeadlineMs (const juce::String& driverType, int outputDelaySamples,
                                                int bufferSamples, double sampleRate);
    /** What the numbers mean and what to try next, without counts so it only changes with the finding.
        `deadlineShare` is the driver's deadline as a share of the buffer, 1 when it leaves the whole buffer. */
    [[nodiscard]] juce::String performanceVerdict (const core::CallbackStats::Reading&, std::uint32_t clippedBuffers,
                                                   double deadlineShare = 1.0);

    /** True for device names that are wireless (Bluetooth headsets and earbuds), which add
        a large, varying delay. */
    [[nodiscard]] bool looksWireless (const juce::String& deviceName);
}
