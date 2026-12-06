#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ms::model
{
    using Id = std::uint64_t;
    inline constexpr Id invalidId = 0;

    /** Musical time is in beats (quarter notes). One step in a pattern is a 16th note. */
    inline constexpr double beatsPerStep = 0.25;

    enum class InstrumentKind
    {
        kick, snare, hat, openHat, clap, tom,  // built-in drum voices
        synth,                                 // built-in polyphonic synth
        plugin                                 // a hosted VST3/CLAP/AU/LV2 instrument
    };

    [[nodiscard]] const char* toString (InstrumentKind) noexcept;
    [[nodiscard]] std::optional<InstrumentKind> instrumentKindFromString (const std::string&) noexcept;
    [[nodiscard]] inline bool isDrum (InstrumentKind k) noexcept { return k != InstrumentKind::synth && k != InstrumentKind::plugin; }

    struct Note
    {
        Id id = invalidId;
        double startBeat = 0.0;     ///< relative to the pattern start
        double lengthBeats = 0.25;
        int key = 60;               ///< MIDI note number
        float velocity = 0.8f;      ///< 0..1
    };

    /** A sound source in the instrument rack. Each routes to one mixer channel. */
    struct Instrument
    {
        Id id = invalidId;
        std::string name;
        InstrumentKind kind = InstrumentKind::synth;
        std::string pluginPath;     ///< UTF-8, only for InstrumentKind::plugin
        std::string preset = "keys";  ///< built-in synth sound: "bass", "keys", "lead", "pad"
        std::uint32_t colour = 0xff7c5cffu;
        float volume = 0.8f;        ///< linear 0..1.25
        float pan = 0.0f;           ///< -1..1
        bool muted = false;
        int mixerChannel = 1;       ///< 0 = master
    };

    /** A reusable block of steps and notes for any number of instruments. */
    struct Pattern
    {
        Id id = invalidId;
        std::string name;
        std::uint32_t colour = 0xff7c5cffu;
        int lengthSteps = 16;
        std::map<Id, std::vector<std::uint8_t>> steps;  ///< instrument -> velocity per step (0 = off)
        std::map<Id, std::vector<Note>> notes;          ///< instrument -> notes

        [[nodiscard]] double lengthBeats() const noexcept { return lengthSteps * beatsPerStep; }
    };

    enum class ClipKind { pattern, audio };

    struct Clip
    {
        Id id = invalidId;
        ClipKind kind = ClipKind::pattern;
        double startBeat = 0.0;
        double lengthBeats = 4.0;
        Id patternId = invalidId;   ///< pattern clips
        std::string audioFile;      ///< audio clips, UTF-8 path
        double audioOffsetSeconds = 0.0;
        float gain = 1.0f;
    };

    /** A lane in the arrangement. Holds pattern clips and/or audio clips. Audio clips
        play through this track's mixer channel; pattern clips play their instruments. */
    struct Track
    {
        Id id = invalidId;
        std::string name;
        std::uint32_t colour = 0xff7c5cffu;
        bool muted = false;
        bool armed = false;         ///< record input onto this track
        int mixerChannel = 1;
        std::vector<Clip> clips;
    };

    struct MixerChannel
    {
        std::string name;
        float volume = 0.8f;        ///< linear fader gain 0..1.25 (unity at 1.0)
        float pan = 0.0f;
        bool muted = false;
        bool solo = false;
        std::vector<std::string> inserts;  ///< effect plugin paths, UTF-8, processed in order
    };

    /** The whole song. Edited on the message thread only; the engine receives compiled
        snapshots. Every mutation goes through a method so listeners hear about it. */
    class Project
    {
    public:
        Project();

        // Song settings
        double bpm = 120.0;
        int timeSigNumerator = 4;
        int timeSigDenominator = 4;
        bool loopEnabled = true;
        double loopStartBeat = 0.0;
        double loopEndBeat = 16.0;

        std::vector<Instrument> instruments;
        std::vector<Pattern> patterns;
        std::vector<Track> tracks;
        std::vector<MixerChannel> mixer;   ///< [0] is master

        static constexpr int maxMixerChannels = 17;  ///< master + 16

        [[nodiscard]] Id newId() noexcept { return nextId++; }
        void setNextId (Id id) noexcept { nextId = id; }
        [[nodiscard]] Id peekNextId() const noexcept { return nextId; }

        // Lookup
        [[nodiscard]] Instrument* findInstrument (Id);
        [[nodiscard]] const Instrument* findInstrument (Id) const;
        [[nodiscard]] Pattern* findPattern (Id);
        [[nodiscard]] const Pattern* findPattern (Id) const;
        [[nodiscard]] Track* findTrack (Id);
        [[nodiscard]] Clip* findClip (Id clipId, Track** owner = nullptr);

        // Editing helpers (each calls changed())
        Id addInstrument (std::string name, InstrumentKind kind, std::string pluginPath = {});
        void removeInstrument (Id);
        Id addPattern (std::string name);
        Id addTrack (std::string name);
        Id addPatternClip (Id trackId, Id patternId, double startBeat);
        Id addAudioClip (Id trackId, std::string file, double startBeat, double lengthBeats);
        void removeClip (Id clipId);
        void toggleStep (Id patternId, Id instrumentId, int step);
        Id addNote (Id patternId, Id instrumentId, Note note);
        void removeNote (Id patternId, Id instrumentId, Id noteId);

        /** Last beat that has content (end of the last clip), at least one bar. */
        [[nodiscard]] double contentEndBeat() const noexcept;
        [[nodiscard]] double beatsPerBar() const noexcept { return timeSigNumerator * 4.0 / timeSigDenominator; }

        // Change notification. Listeners run synchronously on the editing thread.
        void changed();
        int addListener (std::function<void()> callback);
        void removeListener (int handle);
        void clearListeners() noexcept { listeners.clear(); }
        [[nodiscard]] std::uint64_t revision() const noexcept { return currentRevision; }

        /** A ready-to-play starter song so a new user hears something immediately. */
        static Project createDemo();

    private:
        Id nextId = 1;
        std::uint64_t currentRevision = 0;
        std::map<int, std::function<void()>> listeners;
        int nextListener = 1;
    };

    /** A fixed palette for tracks, patterns and instruments (dark-theme friendly). */
    [[nodiscard]] std::uint32_t paletteColour (int index) noexcept;
}
