#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Articulations.h"
#include "MrInstruments.h"
#include "PadDrummer.h"
#include "RoutingLayout.h"
#include "SongInfo.h"
#include "Synth.h"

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
        plugin,                                // a hosted VST3/CLAP/AU/LV2 instrument
        soundfont,                             // a General MIDI sound from a SoundFont (GeneralMidi.h)
        sampler,                               // plays one audio file, pitched by the key (ADR-0065)
        plucked,                               // physical-modeled plucked strings (F14, ADR-0165)
        mrInstrument,                          // native Mr Instrument collection (65 leads / 6 shared engines, ADR-0207)
        drummer                                // Mr Drummer: 32 velocity-layered pads (PadDrummer.h, ADR-0226)
    };

    [[nodiscard]] const char* toString (InstrumentKind) noexcept;
    [[nodiscard]] std::optional<InstrumentKind> instrumentKindFromString (const std::string&) noexcept;
    /** The single built-in drum voices (kick, snare and so on), not drum kits. */
    [[nodiscard]] inline bool isDrum (InstrumentKind k) noexcept
    {
        return k != InstrumentKind::synth && k != InstrumentKind::plugin && k != InstrumentKind::soundfont
            && k != InstrumentKind::sampler && k != InstrumentKind::plucked && k != InstrumentKind::mrInstrument
            && k != InstrumentKind::drummer;
    }

    /** Guitar tablature techniques on a note (ADR-0205). Independent of `slide`/`porta`
        (ADR-0068), which keep their existing playback meaning. */
    struct TabTechnique
    {
        [[nodiscard]] bool operator== (const TabTechnique&) const = default;
        enum Flag : std::uint8_t
        {
            hammerOn = 1, pullOff = 2, vibrato = 4, ghost = 8, dead = 16, palmMute = 32, release = 64
        };
        std::uint8_t flags = 0;
        std::int8_t bend = 0;    ///< 0 none, 1 half (one semitone), 2 full (two semitones)
        std::int8_t slide = 0;   ///< 0 none, 1 slide up into the next note, -1 slide down into it
        [[nodiscard]] bool any() const noexcept { return flags != 0 || bend != 0 || slide != 0; }
        [[nodiscard]] bool has (Flag f) const noexcept { return (flags & f) != 0; }
    };

    /** One approved syllable underlay (ADR-0206): the syllables of the lyrics sheet attached to
        melody notes by their stable note ids, for one instrument in one pattern, optionally for
        one clip occurrence (so verse 2 never overwrites verse 1 in a repeated pattern). */
    struct LyricSyllable
    {
        [[nodiscard]] bool operator== (const LyricSyllable&) const = default;
        Id note = invalidId;
        std::string text;            ///< UTF-8, as displayed (punctuation kept)
        bool hyphen = false;         ///< the word continues on the next syllable (draw a hyphen)
        bool extend = false;         ///< held over this note from the previous syllable (extension line)
    };
    struct LyricAlignment
    {
        [[nodiscard]] bool operator== (const LyricAlignment&) const = default;
        Id instrument = invalidId;
        Id pattern = invalidId;
        Id clip = invalidId;               ///< invalidId = every occurrence of the pattern
        std::uint64_t sheetHash = 0;       ///< the sheet text it was approved against
        std::vector<LyricSyllable> syllables;
    };

    struct Note
    {
        [[nodiscard]] bool operator== (const Note&) const = default;
        Id id = invalidId;
        double startBeat = 0.0;     ///< relative to the pattern start
        double lengthBeats = 0.25;
        int key = 60;               ///< MIDI note number
        float velocity = 0.8f;      ///< 0..1
        std::uint8_t articulations = 0;   ///< sheet-music marks, notation::Articulation bits (ADR-0038)
        std::int8_t spelling = 0;         ///< written as a sharp (1) or flat (-1) when off the key; 0 = as the key prefers
        bool muted = false;               ///< kept but silent (the piano roll's mute tool, ADR-0064)
        // Per-note properties (ADR-0068). Defaults are what every note had before, and the
        // song file only stores a property that differs from its default.
        float pan = 0.5f;                 ///< 0 left .. 0.5 centre .. 1 right (built-in synth and sampler)
        float release = 0.5f;             ///< note-off (release) velocity 0..1; sent as 0 while left at 0.5
        float finePitch = 0.5f;           ///< 0 .. 0.5 (none) .. 1: one semitone down to one up (synth and sampler)
        float modX = 0.5f;                ///< 0..1, 0.5 neutral: the built-in synth's filter cutoff
        float modY = 0.5f;                ///< 0..1, 0.5 neutral: the built-in synth's filter resonance
        std::uint8_t group = 0;           ///< note colour 0..15; plugins hear group n on MIDI channel n+1 (offset by the instrument's channel)
        bool slide = false;               ///< glides the overlapping note of its group to this pitch and makes no sound itself
        bool porta = false;               ///< starts at the previous note's pitch and glides into its own
        /** Articulation maps (ADR-0106): the technique this note asks for ("" keeps the one before)
            and the add-on colours that should be on for it (none = keep the ones before). Only
            instruments with an articulation map act on these; the ids are canonical, "strings.legato". */
        std::string articulation {};
        std::optional<std::vector<std::string>> articulationAddOns {};
        /** Tablature (ADR-0205): the string the user pinned this note to (0 = lowest), or -1 to
            let the fingering choose. MIDI `key` stays authoritative; the fret is derived. */
        std::int8_t tabString = -1;
        TabTechnique tab {};
    };

    /** The number of note colours (groups); each is a MIDI channel for plugins (ADR-0068). */
    inline constexpr int noteGroups = 16;

    /** True when any per-note property (ADR-0068) differs from its default. */
    [[nodiscard]] inline bool hasNoteExpression (const Note& n) noexcept
    {
        return n.pan != 0.5f || n.release != 0.5f || n.finePitch != 0.5f || n.modX != 0.5f || n.modY != 0.5f  // NOLINT: exact defaults
               || n.group != 0 || n.slide || n.porta;
    }

    /** One MIDI controller value in a pattern (a CC or pitch bend), relative to the pattern
        start. A value holds until the next point, as MIDI controllers do. */
    struct ControlPoint
    {
        [[nodiscard]] bool operator== (const ControlPoint&) const = default;
        double beat = 0.0;
        float value = 0.0f;   ///< 0..1 (pitch bend: 0.5 is the centre)
    };

    /** Pattern::controls key for pitch bend. Keys 0..127 are MIDI CC numbers. */
    inline constexpr int pitchBendLane = 128;
    /** A lane of MIDI program changes (value = program / 127), played when the instrument
        follows program changes (ADR-0036). */
    inline constexpr int programLane = 129;
    inline constexpr int lastControlLane = programLane;

    /** One key/velocity zone in a multi-sampled playable instrument (F09, ADR-0161). */
    struct SamplerZone
    {
        [[nodiscard]] bool operator== (const SamplerZone&) const = default;
        std::string file;                  ///< UTF-8 path of the zone sample WAV
        int rootKey = 60;                  ///< MIDI key where the sample plays at original pitch (0..127)
        int lowKey = 0, highKey = 127;     ///< inclusive MIDI note range (0..127)
        int lowVelocity = 1, highVelocity = 127;   ///< inclusive MIDI velocity range (1..127)
        int roundRobinGroup = 0;           ///< 0 = always play; >0 = cycle among zones matching key/vel in same group
        bool releaseTrigger = false;       ///< true = triggered on note-off (or sustain pedal release)
        float gainDb = 0.0f;               ///< per-zone trim (-24..+12 dB)
        float tuneCents = 0.0f;            ///< per-zone fine tuning (-100..+100 cents)
    };

    /** A sampler instrument's sound (ADR-0065; extended with multi-zone mapping F09, ADR-0161):
        one audio file (legacy single-sample) or a vector of key/velocity/round-robin/release zones. */
    struct SamplerSettings
    {
        [[nodiscard]] bool operator== (const SamplerSettings&) const = default;
        std::string file;           ///< UTF-8 path of the sample (legacy single-sample mode)
        int rootKey = 60;           ///< the key that plays the file at its own pitch (C5 in FL's naming, MIDI 60)
        float pitch = 0.0f;         ///< extra transposition in semitones, -48..48 (fractions are cents)
        float attack = 0.0f, decay = 0.0f, sustain = 1.0f, release = 0.02f;   ///< volume envelope; sustain 0..1
        bool oneShot = true;        ///< plays the whole sample whatever the note length (FL's default); off: the note's end releases it
        bool reverse = false;
        int cutGroup = 0;           ///< 1..16: a note cuts every sound of the same group (open and closed hats); 0 = none
        std::vector<SamplerZone> zones;   ///< empty = single-sample mode; non-empty = multi-zone playable instrument

        static constexpr int maxCutGroup = 16;
    };

    /** Copy-on-write immutable string blob for large opaque payloads such as pluginState (ADR-0128,
        audit M7). Copying a Project onto the undo stack bumps one refcount instead of deep-copying
        megabytes of base64 VST3/CLAP state; mutating allocates a fresh shared buffer. */
    class SharedBlob
    {
    public:
        SharedBlob() = default;
        SharedBlob (const char* s) { assign (s != nullptr ? std::string (s) : std::string()); }
        SharedBlob (std::string s) { assign (std::move (s)); }
        SharedBlob& operator= (const char* s) { assign (s != nullptr ? std::string (s) : std::string()); return *this; }
        SharedBlob& operator= (std::string s) { assign (std::move (s)); return *this; }

        [[nodiscard]] bool empty() const noexcept { return data == nullptr || data->empty(); }
        [[nodiscard]] size_t size() const noexcept { return data != nullptr ? data->size() : 0; }
        [[nodiscard]] const char* c_str() const noexcept { return data != nullptr ? data->c_str() : ""; }
        [[nodiscard]] const std::string& str() const noexcept
        {
            static const std::string blank;
            return data != nullptr ? *data : blank;
        }
        [[nodiscard]] operator const std::string&() const noexcept { return str(); }
        void clear() noexcept { data.reset(); }
        [[nodiscard]] bool sharesStorageWith (const SharedBlob& other) const noexcept { return data != nullptr && data == other.data; }

        [[nodiscard]] bool operator== (const SharedBlob& o) const noexcept { return data == o.data || str() == o.str(); }
        [[nodiscard]] bool operator== (const std::string& s) const noexcept { return str() == s; }
        [[nodiscard]] bool operator== (const char* s) const noexcept { return str() == (s != nullptr ? s : ""); }
        [[nodiscard]] bool operator!= (const std::string& s) const noexcept { return ! (*this == s); }
        [[nodiscard]] bool operator!= (const char* s) const noexcept { return ! (*this == s); }

    private:
        void assign (std::string s)
        {
            if (s.empty()) data.reset();
            else           data = std::make_shared<const std::string> (std::move (s));
        }

        std::shared_ptr<const std::string> data;
    };

    /** Mixer stereo pan law (ADR-0128, audit M1). Default `linear0dB` preserves 0 dB center balance
        for backward compatibility; `-3 dB`, `-4.5 dB` and `-6 dB` attenuate centre to keep perceived
        loudness steady across pan moves. */
    /** Which rules turn names and instruments into track roles (ADR-0215). A song without a saved
        role has it worked out again every time it opens, so each song keeps the rules it was made
        with. `original` is frozen: songs made before the choice existed must never change. */
    enum class RoleRules : int { original = 1, catalog = 2 };

    enum class PanLaw : int { linear0dB = 0, constantPower3dB = 1, compensated4_5dB = 2, equalGain6dB = 3 };
    [[nodiscard]] const char* panLawName (PanLaw) noexcept;
    [[nodiscard]] PanLaw panLawFromName (const std::string&) noexcept;

    struct StereoGain
    {
        float left = 0.0f, right = 0.0f;
    };
    [[nodiscard]] StereoGain panLawGains (PanLaw law, float volume, float pan) noexcept;

    /** Modeled Plucked Strings settings (F14, ADR-0165). */
    struct PluckedSettings
    {
        [[nodiscard]] bool operator== (const PluckedSettings&) const = default;
        float excitationPosition = 0.22f;   ///< 0.05 (bridge) .. 0.50 (neck)
        float damping = 0.28f;              ///< 0.0 .. 1.0
        float velocityResponse = 0.72f;     ///< 0.0 .. 1.0
        float tuningCents = 0.0f;           ///< -100 .. +100 cents
        float release = 0.16f;              ///< 0.015 .. 2.0 s
        float bodyResonance = 0.38f;        ///< 0.0 .. 1.0
    };

    /** A sound source in the instrument rack. Each routes to one mixer channel. */
    struct Instrument
    {
        [[nodiscard]] bool operator== (const Instrument&) const = default;
        Id id = invalidId;
        std::string name;
        InstrumentKind kind = InstrumentKind::synth;
        std::string pluginPath;     ///< UTF-8, only for InstrumentKind::plugin
        SharedBlob pluginState;     ///< the plugin's own saved state, base64 (COW, empty = its defaults)
        /** Tablature context (ADR-0205): the fretboard tuning id ("" = none chosen yet, shown
            as the instrument's default) and capo that saved string pins were made with. */
        std::string tabTuning;
        int tabCapo = 0;
        std::string preset = "keys";  ///< built-in synth sound: a synth::presets() id ("bass", "keys", "lead", "pad", "pluck" ...)
        /** Studio Synth (ADR-0081): the edited sound; empty = the preset as it ships. */
        std::optional<synth::Patch> synth;
        int bank = 0;               ///< soundfont: 0 = melodic sounds, 128 = drum kits
        int program = 0;            ///< soundfont: General MIDI program 0..127 (or the kit number)
        std::string soundFont;      ///< soundfont: UTF-8 path of the .sf2; empty = the bundled General MIDI set
        std::uint32_t colour = 0xff7c5cffu;
        float volume = 0.8f;        ///< linear 0..1.25
        float pan = 0.0f;           ///< -1..1
        bool muted = false;
        int mixerChannel = 1;       ///< 0 = master
        bool followProgramChanges = true;   ///< play the program lane of its patterns (ADR-0036)
        int midiChannel = 1;        ///< 1..16: the channel a plugin instrument receives its notes on
        SamplerSettings sampler;    ///< InstrumentKind::sampler only
        PluckedSettings plucked;    ///< InstrumentKind::plucked only (F14, ADR-0165)
        /** Native Mr Instrument collection state (ADR-0207); empty on legacy kinds. */
        std::optional<instruments::MrInstrumentState> mrInstrument;
        /** Mr Drummer's kit (ADR-0226); always set for InstrumentKind::drummer. */
        std::optional<drummer::Kit> drummer;
        bool solo = false;          ///< while any instrument is soloed, only soloed ones play (the rack's solo, ADR-0065)
        float swingMix = 1.0f;      ///< how much of the song's main swing its rack steps get, 0..1 (FL's channel swing, ADR-0075)
        /** How its sound library switches playing techniques (ADR-0106); none = notes play as they are. */
        std::optional<articulation::Map> articulationMap;
    };

    /** True for an instrument whose keys are different drums: a General MIDI kit or Mr Drummer. */
    [[nodiscard]] inline bool isKit (const Instrument& i) noexcept
    {
        return i.kind == InstrumentKind::drummer || (i.kind == InstrumentKind::soundfont && i.bank == 128);
    }

    /** The Studio Synth sound an instrument plays: its edited patch, or its preset as it ships. */
    [[nodiscard]] inline synth::Patch synthPatchOf (const Instrument& i) { return i.synth ? *i.synth : synth::presetPatch (i.preset); }

    /** The longest pattern: 256 bars of 4/4 (ADR-0061). Older versions load at most 256 steps. */
    inline constexpr int maxPatternSteps = 4096;

    /** A reusable block of steps and notes for any number of instruments. */
    struct Pattern
    {
        [[nodiscard]] bool operator== (const Pattern&) const = default;
        Id id = invalidId;
        std::string name;
        std::uint32_t colour = 0xff7c5cffu;
        int lengthSteps = 16;
        /** The pattern's own time signature (FL's pattern time signature, ADR-0075): it sets the
            bars and beat groups of the rack and the piano roll. 0 = the song's. Steps stay 1/16. */
        int timeSigNumerator = 0, timeSigDenominator = 0;
        std::map<Id, std::vector<std::uint8_t>> steps;  ///< instrument -> velocity per step (0 = off)
        std::map<Id, std::vector<Note>> notes;          ///< instrument -> notes
        /** instrument -> controller (CC 0..127, pitchBendLane or programLane) -> points, sorted by beat. See Controls.h. */
        std::map<Id, std::map<int, std::vector<ControlPoint>>> controls;
        /** Which instruments the rack shows for this pattern (ADR-0204). No value = a song from
            before memberships: every instrument shows. A value (even empty) is the explicit set;
            an instrument with steps, notes or controllers here always shows as well. */
        std::optional<std::vector<Id>> members;
        /** Optional role family id ("drums", "bass", "keys", "guitar", "vocals", "other"); empty
            = none. Independent of membership; only used for the advisory destination check. */
        std::string role;

        [[nodiscard]] double lengthBeats() const noexcept { return lengthSteps * beatsPerStep; }
    };

    /** What a clip plays: a pattern, an audio file, or an automation clip's curve (ADR-0085). */
    enum class ClipKind { pattern, audio, automation };

    /** How an audio clip's fade ramps (ADR-0031). */
    enum class FadeShape { linear, fast, slow, sCurve };

    /** True when `type` is a retired built-in native effect identifier (e.g. legacy Mr. Vocal Studio:
        "mrVocalStudio", "mr_vocal_studio", "native:mr_vocal_studio"). Never matches display names or
        external plug-in paths. */
    [[nodiscard]] bool isRetiredNativeEffectType (std::string_view type) noexcept;

    /** Mixer/UI display label for a retired built-in effect placeholder, or nullptr if not retired. */
    [[nodiscard]] const char* retiredNativeEffectDisplayName (std::string_view type) noexcept;

    /** One insert effect on a mixer channel or audio clip: a built-in effect (type = its id,
        e.g. "compressor") or a hosted plugin (type = "plugin", pluginPath set). Parameters are
        stored by id so songs stay readable when an effect gains parameters. */
    struct Effect
    {
        [[nodiscard]] bool operator== (const Effect&) const = default;
        Id id = invalidId;
        std::string type = "eq";
        std::string pluginPath;              ///< UTF-8, only for type "plugin"
        std::map<std::string, float> params; ///< missing ids use the effect's defaults
        bool bypassed = false;
        int sidechain = -1;                  ///< mixer channel that keys this effect, -1 = itself
        /** Set when a factory chain made this to be keyed by a channel of that role ("kick",
            ADR-0215). Without its key it stays off: keyed by itself it would do something else. */
        std::string keyRole;
        SharedBlob pluginState;              ///< the plugin's own saved state, base64 (COW)
        /** Where its editor window was last (ADR-0088), screen pixels; -1 = never opened. Saved with
            the song so editors reopen where they were. */
        int windowX = -1, windowY = -1;
        /** Editor GUI scale factor (0.5..2.0) for scalable built-in editors such as MrTone EQ
            (ADR-0123); 0 = use default scale. Preserved when duplicating an effect. */
        float windowScale = 0.0f;
        /** Optional user cabinet WAV impulse response paths for Mr Amp User IR A/B (ADR-0159). */
        std::string irPathA, irPathB;
        /** Preserved unknown JSON fields (key -> raw JSON text) for lossless legacy round-trips. */
        std::map<std::string, std::string> unknownFieldsJson;

        [[nodiscard]] bool isPlugin() const noexcept { return type == "plugin"; }
        [[nodiscard]] bool isRetiredNative() const noexcept { return ! isPlugin() && isRetiredNativeEffectType (type); }
    };

    struct Clip;
    /** Turns on tempo matching for an audio clip whose file is at `sourceBpm` (the clip's
        current file becomes the source; the app makes the stretched copy). Changing the
        tempo of a matched clip starts again from the source. */
    void enableTempoMatch (Clip&, double sourceBpm) noexcept;
    /** Turns tempo matching off: the clip plays its source file again, at the same place. */
    void disableTempoMatch (Clip&) noexcept;

    /** A fade's gain at `t` (0 = the silent end, 1 = full level), clamped to [0, 1]. */
    [[nodiscard]] float fadeCurve (FadeShape, double t) noexcept;
    /** Equal-power gain for an automatic crossfade at `t` (0 = silent, 1 = full). */
    [[nodiscard]] float crossfadeCurve (double t) noexcept;
    [[nodiscard]] const char* fadeShapeName (FadeShape) noexcept;
    [[nodiscard]] FadeShape fadeShapeFromName (const std::string&) noexcept;

    /** One editable vocal note region stored in Clip::pitchEdit (ADR-0150, Stages B & C). */
    struct PitchTuneNote
    {
        [[nodiscard]] bool operator== (const PitchTuneNote&) const = default;
        Id id = 0;                          ///< stable note id within the edit
        double startSec = 0.0;              ///< offset in seconds inside the source audio file
        double endSec = 0.0;
        float origMidiCenter = 60.0f;       ///< analyzed median MIDI pitch of the raw vocal
        float centerOffsetCents = 0.0f;     ///< pitch-center shift in cents (-1200..+1200)
        float driftCorrection = 0.0f;       ///< 0 = keep slow drift, 1 = flatten slow drift
        float vibratoScale = 1.0f;          ///< 0 = flatten vibrato, 1 = original, 2 = deepen 2x
        bool locked = false;                ///< protected from snapping / bulk edits
        /** User-drawn absolute pitch curve anchors: (timeSec, targetMidi). When non-empty,
            replaces parametric center/drift/vibrato for this note with a 20 ms cosine edge blend. */
        std::vector<std::pair<double, float>> curveAnchors;

        // Stage C fields (neutral defaults preserve Stage B projects identically):
        double targetStartSec = -1.0;       ///< C1: rendered onset in seconds (< 0 => startSec)
        double targetEndSec = -1.0;         ///< C1: rendered release in seconds (< 0 => endSec)
        float gainDb = 0.0f;                ///< C2: per-note level trim (-24..+12 dB)
        bool formantPreserve = true;        ///< C3: preserve vocal-tract formants
        float formantShiftSt = 0.0f;        ///< C3: manual formant shift (-6..+6 st)
        float addedVibratoCents = 0.0f;     ///< C3: optional synthetic vibrato depth (0..60 ct, off by default)
        float addedVibratoHz = 5.5f;        ///< C3: optional synthetic vibrato rate (3.5..8.5 Hz)
        float rmsDb = -18.0f;               ///< C4: analyzed mean RMS for Audio-to-MIDI velocity mapping
    };

    /** Non-destructive vocal pitch edit state attached to an audio Clip (ADR-0150, Stages B & C).
        The original `sourceFile` is never overwritten; edits render directly from `sourceFile`
        into `renderedFile` (assigned to `Clip::audioFile` while active). */
    struct PitchTuneEdit
    {
        [[nodiscard]] bool operator== (const PitchTuneEdit&) const = default;
        int version = 1;
        int algorithmVersion = 1;
        std::string sourceFile;             ///< immutable raw audio file path (UTF-8)
        std::int64_t sourceSize = 0;        ///< file size in bytes when analyzed (stale-cache guard)
        std::int64_t sourceMtimeMs = 0;     ///< file mtime in ms since epoch when analyzed
        double sourceSampleRate = 48000.0;
        double regionStartSec = 0.0;        ///< analyzed sub-range inside sourceFile (0..duration)
        double regionEndSec = 0.0;
        std::uint64_t editRevision = 0;     ///< monotonic revision to reject stale background renders
        std::string renderedFile;           ///< derived 32-bit float WAV rendered from sourceFile
        float sibilanceTrimDb = 0.0f;       ///< C2: global sibilant trim (-24..+6 dB)
        float breathTrimDb = 0.0f;          ///< C2: global breath trim (-24..+6 dB)
        std::vector<PitchTuneNote> notes;
        std::vector<std::pair<double, double>> protectedSpans;   ///< unvoiced consonant / breath spans
    };

    struct Clip
    {
        [[nodiscard]] bool operator== (const Clip&) const = default;
        Id id = invalidId;
        ClipKind kind = ClipKind::pattern;
        double startBeat = 0.0;
        double lengthBeats = 4.0;
        Id patternId = invalidId;   ///< pattern clips
        std::string audioFile;      ///< audio clips, UTF-8 path
        double audioOffsetSeconds = 0.0;
        float gain = 1.0f;          ///< audio clips, linear
        double patternOffsetBeats = 0.0;   ///< pattern clips: where in the pattern the clip starts
        double fadeInBeats = 0.0, fadeOutBeats = 0.0;   ///< audio clips
        FadeShape fadeInShape = FadeShape::linear, fadeOutShape = FadeShape::linear;
        bool loop = false;          ///< audio clips: the file repeats past its end (from 0)
        bool crossfade = true;      ///< audio clips: fade automatically where another audio clip overlaps it
        std::uint32_t colour = 0;   ///< ARGB; 0 = the pattern's or track's colour
        bool muted = false;         ///< kept but silent (the arrangement's mute tool, ADR-0064)
        Id takeGroup = invalidId;   ///< set on clips built from a take group's comp (rebuilt, not edited)
        Id sourceTake = invalidId;  ///< which take a comp piece comes from (not saved: rebuilt)
        Id group = invalidId;       ///< clip group (ADR-0072): selecting, moving or deleting one takes the whole group
        /** Automation clips (ADR-0085): the AutomationClip whose curve this clip plays. The curve
            starts patternOffsetBeats into the clip's source, as a pattern clip's notes do. */
        Id automationId = invalidId;
        /** Tempo matching (audio clips): the tempo of `tempoSourceFile`, 0 = off. When set, the
            clip plays that file stretched to the song tempo (`audioFile` is the stretched copy,
            made for `fittedBpm`). */
        double sourceBpm = 0.0, fittedBpm = 0.0;
        std::string tempoSourceFile;
        /** Non-destructive Mr Vocal PitchTune Note Editor state (ADR-0150). Absent on ordinary clips. */
        std::optional<PitchTuneEdit> pitchEdit;
        /** Audio clips (ADR-0087): what was done to the file, oldest first ("Normalize -1 dB",
            "Gain +6 dB", "Reverse"), shown as chips on the clip. Edits write new files, so this
            is the only record of them; Undo restores the list with the file. */
        std::vector<std::string> processing;
        static constexpr size_t maxProcessing = 16;   ///< older steps drop off the front
        /** Non-destructive Per-Item (Clip) FX chain (P2-2, ADR-0176): processed in order on this
            audio clip with automatic pre-read PDC and tail rendering past endBeat(). Empty on
            ordinary clips. */
        std::vector<Effect> effects;
        double fxTailSeconds = 2.0;                   ///< reverb/delay ring-out after clip end (0..12 s)
        static constexpr int maxClipEffects = 6;

        [[nodiscard]] double endBeat() const noexcept { return startBeat + lengthBeats; }
        /** Adds a step to `processing`, dropping the oldest past maxProcessing. */
        void noteProcessing (std::string step)
        {
            processing.push_back (std::move (step));
            if (processing.size() > maxProcessing)
                processing.erase (processing.begin(), processing.begin() + static_cast<long> (processing.size() - maxProcessing));
        }
        /** Keeps fades inside the clip and from overlapping each other. */
        void clampFades() noexcept;
    };

    /** Pre-rendered audio of what a frozen track's pattern clips play into one mixer
        channel (instrument level and pan included, the channel itself still live). */
    struct FrozenStem
    {
        [[nodiscard]] bool operator== (const FrozenStem&) const = default;
        int channel = 0;
        std::string file;           ///< UTF-8 path of the rendered WAV
        double startBeat = 0.0;     ///< song beat the file's first sample lines up with
    };

    /** One recorded pass: the clips it made, at their song positions. */
    struct Take
    {
        [[nodiscard]] bool operator== (const Take&) const = default;
        Id id = invalidId;
        std::string name;
        std::vector<Clip> clips;
    };

    /** Which take plays in [fromBeat, toBeat). */
    struct CompSegment
    {
        [[nodiscard]] bool operator== (const CompSegment&) const = default;
        double fromBeat = 0.0, toBeat = 0.0;
        Id takeId = invalidId;
    };

    /** Locked beat range on a TakeGroup shared by Comp Assistant (P3-D02) and Punch Assistant (P3-F02). */
    struct CompLock
    {
        [[nodiscard]] bool operator== (const CompLock&) const = default;
        double fromBeat = 0.0, toBeat = 0.0;
    };

    /** Named alternate comp snapshot stored non-destructively inside a TakeGroup (P3-D02 / P3-F02). */
    struct CompVersion
    {
        [[nodiscard]] bool operator== (const CompVersion&) const = default;
        Id id = invalidId;
        std::string name;
        std::vector<CompSegment> comp;
    };

    /** Takes recorded over one range of a track, and the comp built from them: the
        track plays the comp's pieces (clips with takeGroup set), the takes stay for
        swapping. */
    struct TakeGroup
    {
        [[nodiscard]] bool operator== (const TakeGroup&) const = default;
        Id id = invalidId;
        double fromBeat = 0.0, toBeat = 0.0;
        std::vector<Take> takes;
        std::vector<CompSegment> comp;           ///< sorted, not overlapping, inside the range
        std::vector<CompLock> lockedRanges;      ///< shared locks respected by Comp & Punch Assistants
        std::vector<Id> excludedTakes;           ///< takes excluded from Comp Assistant recommendations
        std::vector<CompVersion> alternateComps; ///< reversible alternate comp versions (A/B & backup)

        [[nodiscard]] const Take* findTake (Id) const noexcept;
    };

    /** When a track plays its audio input through its mixer channel (with the channel's
        effects): never, while the track is armed, or always. */
    enum class InputMonitor { off, armed, always };

    /** The device inputs a track records and monitors (ADR-0047): `channels` inputs starting
        at input `first` (0-based). 0 channels = no input, 1 = mono, 2 = a stereo pair. */
    struct TrackInput
    {
        static constexpr int maxInputs = 64;
        int first = 0;
        int channels = 2;

        [[nodiscard]] bool none() const noexcept { return channels <= 0; }
        [[nodiscard]] bool operator== (const TrackInput&) const noexcept = default;
        /** "In 1+2", "In 3" or "No input" (1-based, as devices label them). */
        [[nodiscard]] std::string name() const;
        /** Reads "1+2", "In 3", "3", "none" (1-based). Returns false if the text is not an input. */
        [[nodiscard]] static bool parse (const std::string& text, TrackInput& out);
    };

    /** What a track is for (ADR-0032). Audio and MIDI tracks hold clips (the kind follows the
        clips: an empty audio track that gets a pattern clip becomes a MIDI track and the other
        way round). A bus track is the arrangement's face of a bus channel (automation only).
        A folder groups the tracks that name it as their `folder`: its mute and solo reach them
        all, and collapsing it hides them. */
    enum class TrackKind { audio, midi, bus, folder };
    [[nodiscard]] const char* trackKindName (TrackKind) noexcept;
    [[nodiscard]] TrackKind trackKindFromName (const std::string&, TrackKind fallback) noexcept;

    /** A lane in the arrangement. Holds pattern clips and/or audio clips. Audio clips
        play through this track's mixer channel; pattern clips play their instruments. */
    struct Track
    {
        [[nodiscard]] bool operator== (const Track&) const = default;
        Id id = invalidId;
        std::string name;
        TrackKind kind = TrackKind::audio;
        Id folder = invalidId;      ///< the folder track this one sits in (invalidId = root level)
        bool collapsed = false;     ///< folders: children hidden in the arrangement
        std::uint32_t colour = 0xff7c5cffu;
        bool muted = false;
        bool solo = false;          ///< while any track is soloed, only soloed tracks play
        bool armed = false;         ///< record input onto this track
        /** A record track (ADR-0089): recordings go here before any other track, so takes stay
            on it whichever track is selected. Made armed, hearing its input while armed. */
        bool recordTrack = false;
        Id group = invalidId;       ///< the track group it belongs to (ADR-0090), see TrackGroups.h
        bool lanesHidden = false;   ///< its automation lanes are folded away (ADR-0091)
        InputMonitor monitor = InputMonitor::off;   ///< hear the audio input through this track's channel
        TrackInput input;           ///< which device inputs it records and monitors
        int mixerChannel = 1;
        std::vector<Clip> clips;
        std::vector<TakeGroup> takeGroups;   ///< loop or repeated recordings, see Takes.h

        /** Freeze: the pattern clips play from frozenStems instead of their instruments,
            which saves the instruments' CPU. Audio clips always play as they are. */
        bool frozen = false;
        std::uint64_t frozenSignature = 0;   ///< Project::freezeSignature() when the stems were rendered
        std::vector<FrozenStem> frozenStems;
        /** Lock to content (ADR-0072, FL's "Lock to content"): a click on empty space of this track
            places the locked pattern or audio file, whatever the selected pattern is. Set on with
            nothing locked yet, the first clip that lands on the track becomes the content. */
        bool contentLock = false;
        Id lockedPattern = invalidId;
        std::string lockedAudio;    ///< UTF-8 path, when the track is locked to an audio file
        /** Clip launcher slots (ADR-0086): slot index (0..launch::slotCount-1) -> a pattern or
            audio clip (start 0) that a launch repeats into the arrangement. See Launch.h. */
        std::map<int, Clip> launchSlots;
        /** Row height in the arrangement in pixels (ADR-0087); 0 = the normal height. Saved only
            when set. Use trackRowHeight() to read it. */
        int height = 0;

        [[nodiscard]] bool hasPatternClips() const noexcept;
        [[nodiscard]] bool holdsClips() const noexcept { return kind == TrackKind::audio || kind == TrackKind::midi; }
    };

    /** Arrangement row heights (ADR-0087): the presets of the track menu, and the range a drag
        of a track's bottom edge or Alt+wheel stays in. */
    inline constexpr int trackHeightSmall = 40, trackHeightNormal = 64, trackHeightLarge = 96, trackHeightHuge = 144;
    inline constexpr int trackHeightMin = 32, trackHeightMax = 256;
    /** The row height a track is drawn at: its own, kept in range, or the normal height. */
    [[nodiscard]] inline int trackRowHeight (const Track& t) noexcept
    {
        return t.height <= 0 ? trackHeightNormal : (t.height < trackHeightMin ? trackHeightMin : t.height > trackHeightMax ? trackHeightMax : t.height);
    }

    /** Channels in a song's mixer: the master and 125 channels (FL Studio's classic count, ADR-0069). */
    inline constexpr int mixerChannelLimit = 126;

    /** The channel's own 3-band EQ (ADR-0069), after the effect slots: a low shelf, a bell and a
        high shelf. Off while every gain is 0 dB, so it costs nothing until used. */
    struct ChannelEq
    {
        float lowFreq = 100.0f, lowGain = 0.0f;                    ///< Hz, dB
        float midFreq = 1000.0f, midGain = 0.0f, midWidth = 1.0f;  ///< Hz, dB, Q (0.3 wide .. 6 narrow)
        float highFreq = 8000.0f, highGain = 0.0f;                 ///< Hz, dB

        static constexpr float minFreq = 20.0f, maxFreq = 20000.0f;
        static constexpr float maxGainDb = 18.0f;
        static constexpr float minWidth = 0.3f, maxWidth = 6.0f;

        [[nodiscard]] bool active() const noexcept { return lowGain != 0.0f || midGain != 0.0f || highGain != 0.0f; }
        [[nodiscard]] bool isDefault() const noexcept { return *this == ChannelEq {}; }
        /** Every field inside its range (frequencies, gains, width). */
        void clamp() noexcept;
        bool operator== (const ChannelEq&) const = default;
    };

    /** Where a channel strip sits in the mixer (FL's Dock to). Left and right stay put; the
        middle scrolls. Nothing else about the channel changes. */
    enum class MixerDock { middle, left, right };
    [[nodiscard]] const char* mixerDockName (MixerDock) noexcept;
    [[nodiscard]] MixerDock mixerDockFromName (const std::string&) noexcept;

    /** A copy of a channel's signal sent to another channel (an aux or bus). */
    struct Send
    {
        [[nodiscard]] bool operator== (const Send&) const = default;
        int target = 0;                      ///< mixer channel, never 0 (master)
        float level = 0.5f;                  ///< linear 0..maxLevel
        static constexpr float maxLevel = 2.0f;      ///< +6 dB, as on a mixer's aux knob
        static constexpr float maxLevelDb = 6.0f;
        bool preFader = false;               ///< tap before the fader and pan
        bool muted = false;                  ///< silent, but kept (ADR-0043)
        bool inverted = false;               ///< polarity flipped
    };

    /** The factory chain a channel was given (ADR-0215), so the app can tell the user's own edits
        from the chain and offer to change it. All empty = no factory chain. */
    struct FactoryChainRef
    {
        [[nodiscard]] bool operator== (const FactoryChainRef&) const = default;
        std::string chainId;
        std::string variantId;      ///< empty = the default chain
        int revision = 0;           ///< the factory data the chain came from
        [[nodiscard]] bool empty() const noexcept { return chainId.empty(); }
    };

    struct MixerChannel
    {
        [[nodiscard]] bool operator== (const MixerChannel&) const = default;
        std::string name;
        float volume = 0.8f;        ///< linear fader gain 0..1.25 (unity at 1.0)
        float pan = 0.0f;
        bool muted = false;
        bool solo = false;
        std::vector<Effect> effects;   ///< processed in order
        std::vector<Send> sends;
        int output = 0;                ///< 0 = master, or another channel (a bus)
        bool mono = false;          ///< sums left and right after the effects, before pan (ADR-0041)
        /** Where the channel goes instead of `output` (ADR-0043): 0 = follow `output`, -1 = nowhere
            (silent), 1.. = straight to the audio device's output pair of that number, past the master. */
        int directOut = 0;
        float graphX = -1.0f, graphY = -1.0f;   ///< legacy node position in the routing graph (-1 = automatic)
        RoutingChannelLayout routingLayout {};   ///< v5.1 routing workspace layout (signed coords, pin, lock, visual group)

        // FL-style channel controls (ADR-0069), in signal order after the effect slots:
        bool effectsOn = true;      ///< the effects switch: off skips every slot at once (each keeps its own bypass)
        ChannelEq eq {};            ///< the channel's own 3-band EQ
        bool invertPolarity = false;
        /** Stereo separation: 0 leaves it, toward +1 narrows to mono, toward -1 widens (the side
            signal doubled at -1). A mono source has no side signal, so it stays as it is. */
        float separation = 0.0f;
        bool swapSides = false;     ///< left and right swapped
        /** Track delay in milliseconds, after the effects, on top of automatic delay compensation
            (which this delay is not part of, so it really shifts the channel). 0 to maxDelayMs. */
        float delayMs = 0.0f;
        MixerDock dock = MixerDock::middle;
        /** What the channel plays (ADR-0077), a roles::RoleInfo id such as "leadVocal". Empty =
            guessed from its name and what plays through it (Roles.h). */
        std::string role;
        float stageDepth = -1.0f;   ///< Stage (ADR-0079): 0 front .. 1 back; -1 = never placed
        /** Set on a group or return the app made from factory data (ADR-0215): how it is found
            again. Never matched by name, so a user's own channel is never taken over. */
        std::string factoryId;
        FactoryChainRef factoryChain;
        /** The name the app gave this channel, from an instrument or track (ADR-0215). While `name`
            still equals it, nobody typed the name, so it says nothing about the channel's role. */
        std::string autoName;

        static constexpr int maxEffects = 10;   ///< insert slots per channel (ADR-0063)
        static constexpr int maxSends = mixerChannelLimit - 2;   ///< any channel to any other (ADR-0069)
        static constexpr float maxDelayMs = 1000.0f;

        /** True when the FL-style controls are all at rest (nothing to save, nothing to run). */
        [[nodiscard]] bool channelControlsAtRest() const noexcept
        {
            return effectsOn && eq.isDefault() && ! invertPolarity && separation == 0.0f && ! swapSides && delayMs == 0.0f;
        }
    };

    /** How the curve gets from one automation point to the next (ADR-0222). The point's `curve`
        bends the first four; for stairs, smooth stairs, pulse and wave it sets how many there are
        (automationRepeats). Hold ignores it. Every shape starts at this point's value and ends at
        the next one's; pulse and wave swing between the two. */
    enum class AutomationShape { curve, sCurve, smooth, halfSine, hold, stairs, smoothStairs, pulse, wave };
    inline constexpr int numAutomationShapes = 9;
    [[nodiscard]] const char* automationShapeName (AutomationShape) noexcept;            ///< for songs and tools: "sCurve"
    [[nodiscard]] AutomationShape automationShapeFromName (const std::string&) noexcept; ///< curve when unknown
    /** How many steps, pulses or waves a segment holds: 4 at rest, 1 to 32. 0 for the other shapes. */
    [[nodiscard]] int automationRepeats (AutomationShape, float curve) noexcept;
    /** Progress 0..1 along a segment, shaped. */
    [[nodiscard]] float shapeCurve (float t, float curve, AutomationShape) noexcept;

    /** A breakpoint on an automation lane. `value` is in the target's own units:
        linear fader gain for volume (0..1.25), -1..1 for pan, the parameter's range for
        an effect parameter. */
    struct AutomationPoint
    {
        [[nodiscard]] bool operator== (const AutomationPoint&) const = default;
        double beat = 0.0;
        float value = 0.0f;
        /** Bend of the segment that leaves this point, -1 to 1 (0 = straight). Positive
            stays near this point's value longer, then moves; negative moves early. */
        float curve = 0.0f;
        AutomationShape shape = AutomationShape::curve;   ///< shape of the segment that leaves this point
    };

    enum class AutomationTarget { volume, pan, effectParam, sendLevel };

    /** How a lane behaves while the song plays (ADR-0040). Read plays the curve. Touch
        writes while you hold a control, then returns to the curve. Latch writes from the
        first touch until the transport stops. Write writes the control's value for the
        whole pass. */
    /** Off ignores the lane; Trim offsets the whole curve by the lane's `trim` (ADR-0091). */
    enum class AutomationMode { read, touch, latch, write, off, trim };
    [[nodiscard]] const char* automationModeName (AutomationMode) noexcept;
    [[nodiscard]] AutomationMode automationModeFromName (const std::string&) noexcept;

    /** Drops recorded points that a straight line between their neighbours already gives
        to within `tolerance` (value units). Keeps the first and the last. */
    [[nodiscard]] std::vector<AutomationPoint> thinAutomation (const std::vector<AutomationPoint>&, float tolerance);

    /** A curve's value at `beat`: linear (or bent) between points, the first value before them,
        the last after them, 0 without points. Points must be sorted by beat. */
    [[nodiscard]] float automationValueAt (const std::vector<AutomationPoint>&, double beat) noexcept;

    /** Points that play the same as `points` do between two beats, starting and ending exactly
        there. Segments cut in two are written out in small steps. Empty without points. */
    [[nodiscard]] std::vector<AutomationPoint> automationSlice (const std::vector<AutomationPoint>& points, double fromBeat, double toBeat);

    /** Shape of a bent segment: progress 0..1 with a bend of -1..1. */
    [[nodiscard]] float bendCurve (float t, float curve) noexcept;

    /** A curve that drives one mixer control over song time (linear between points,
        held flat before the first point and after the last). */
    struct AutomationLane
    {
        [[nodiscard]] bool operator== (const AutomationLane&) const = default;
        Id id = invalidId;
        AutomationTarget target = AutomationTarget::volume;
        int channel = 1;                    ///< mixer channel (0 = master)
        Id effectId = invalidId;            ///< effectParam only
        std::string param;                  ///< effectParam only: the parameter id ("plugin:<id>" for a plugin's)
        std::string label;                  ///< plugin parameters: the parameter's name, for display
        int sendTarget = -1;                ///< sendLevel only: target bus mixer channel (> 0)
        bool enabled = true;
        AutomationMode mode = AutomationMode::read;
        /** Trim (ADR-0091), kept apart from the points so the detail is never erased: dB for
            volume, -1..1 added for pan, 0..1 added for plugin parameters; 0 = none. */
        float trim = 0.0f;
        int rows = 1;                       ///< lane height in track rows, 1 to 3
        int height = 0;                     ///< row height in pixels once dragged (ADR-0224); 0 = by rows. See laneRowHeight()
        std::vector<AutomationPoint> points;   ///< kept sorted by beat
        /** The stretch of the song the lane covers (ADR-0222). Length 0 = from the start to the
            end of the song, growing with it (laneSpan). A lane that was resized keeps the points
            outside its stretch, unheard; before and after it the value at its edge holds. */
        double startBeat = 0.0, lengthBeats = 0.0;

        [[nodiscard]] bool followsSong() const noexcept { return lengthBeats <= 0.0; }
        /** Makes a resized lane long enough to cover the range (no change when it follows the song). */
        void cover (double fromBeat, double toBeat) noexcept;

        /** Value at a song position. Requires at least one point. */
        [[nodiscard]] float valueAt (double beat) const noexcept;
        /** Inserts in beat order; a point at the same beat is replaced. Returns its index. */
        int setPoint (AutomationPoint);
        void sortPoints();
        /** Replaces every point in [fromBeat, toBeat] with `pass` (sorted, inside the range).
            The curve before the range keeps its old shape (a point with the old value 1/64 beat
            before it); with `holdAfter`, so does the curve after it (the same, just after). */
        void replaceRange (double fromBeat, double toBeat, const std::vector<AutomationPoint>& pass, bool holdAfter = true);

        static constexpr size_t maxPoints = 4096;
        static constexpr float maxTrimDb = 24.0f;
    };

    /** The height a lane's row is drawn at (ADR-0224): the one it was dragged to, else 1 to 3 track rows. */
    inline constexpr int laneHeightMin = 48, laneHeightMax = trackHeightMax;
    [[nodiscard]] inline int laneRowHeight (const AutomationLane& l) noexcept
    {
        return l.height > 0 ? std::clamp (l.height, laneHeightMin, laneHeightMax) : trackHeightNormal * std::clamp (l.rows, 1, 3);
    }

    /** A built-in effect parameter's range (ADR-0099), which the model does not know: the
        caller looks it up in the effect's parameter list. Logarithmic ranges (frequencies, times)
        trim by a share of their octaves, so a trim moves the whole curve by the same musical step. */
    struct ParamRange
    {
        float min = 0.0f, max = 1.0f;
        bool logarithmic = false;
    };

    /** True when a lane's trim applies to its target: volume, pan, plugin parameters, and
        built-in effect parameters when their range is given. */
    [[nodiscard]] bool canTrim (const AutomationLane&, const ParamRange* builtInRange = nullptr) noexcept;
    /** A curve value with the lane's trim applied (clamped to the target's range). Built-in
        effect parameters keep their trim as a share of the range, -1 to 1. */
    [[nodiscard]] float trimmed (const AutomationLane&, float value, const ParamRange* builtInRange = nullptr) noexcept;
    /** The trim that makes the curve's `curveValue` play as `wanted` (volume in dB). */
    [[nodiscard]] float trimFor (const AutomationLane&, float curveValue, float wanted, const ParamRange* builtInRange = nullptr) noexcept;

    class Project;

    /** Which track each automation lane sits under in the arrangement (ADR-0091): the first
        audio or MIDI track, in song order, that plays through the lane's channel (its lanes fold
        away with Track::lanesHidden or a collapsed folder). -1 for the rest (master, buses, channels no track plays), shown below
        the tracks. Index = lane, value = index into `tracks`. */
    [[nodiscard]] std::vector<int> laneOwners (const Project&);

    /** Where an automation lane starts and ends in the song (ADR-0222). A lane that follows the
        song ends with the last clip, or with its own last point when that is later, on a bar. */
    struct LaneSpan { double from = 0.0, to = 0.0; };
    [[nodiscard]] LaneSpan laneSpan (const Project&, const AutomationLane&);
    /** Resizes a lane. Its points stay where they are in the song. */
    void setLaneSpan (AutomationLane&, double fromBeat, double toBeat);
    /** Moves a lane with its points so that it starts at `toBeat` (not before the song). */
    void moveLane (const Project&, AutomationLane&, double toBeat);

    /** An automation clip's curve (ADR-0085, FL's automation clip): a curve for one mixer
        control, placed on tracks as clips (ClipKind::automation), like a pattern. Every clip of
        it plays the same curve; Make unique gives a clip its own copy. Beats are the curve's own,
        from 0 to lengthBeats. Before its first point the curve holds the first value, after its
        last point the last value. */
    struct AutomationClip
    {
        [[nodiscard]] bool operator== (const AutomationClip&) const = default;
        Id id = invalidId;
        std::string name;
        std::uint32_t colour = 0;          ///< ARGB; 0 = the track's colour
        AutomationTarget target = AutomationTarget::volume;
        int channel = 1;                   ///< mixer channel (0 = master, -1 = its channel was removed)
        Id effectId = invalidId;           ///< effectParam only
        std::string param;                 ///< effectParam only (as AutomationLane::param)
        std::string label;                 ///< plugin parameters: the parameter's name
        int sendTarget = -1;               ///< sendLevel only: target bus mixer channel (> 0)
        double lengthBeats = 16.0;         ///< the length a new clip of it gets
        std::vector<AutomationPoint> points;   ///< sorted by beat, inside [0, lengthBeats]

        /** The curve's value at one of its own beats (the first or last value outside the points).
            0 without points. */
        [[nodiscard]] float valueAt (double beat) const noexcept;
        /** A lane for the same control holding these points (for drawing and value ranges). */
        [[nodiscard]] AutomationLane asLane() const;
        /** True when `lane` drives the same control. */
        [[nodiscard]] bool drives (const AutomationLane& lane) const noexcept;

        static constexpr size_t maxPoints = AutomationLane::maxPoints;
    };

    /** When a looper pad starts or stops after you press it. `loop` waits for the start of
        the longest playing loop (a bar when none plays). See ADR-0037. */
    enum class LaunchQuantize { bar, beat, off, loop };

    /** One looper pad: an audio loop that plays in time with the song, independent of
        the arrangement. An empty pad has no audio file. */
    struct LooperPad
    {
        [[nodiscard]] bool operator== (const LooperPad&) const = default;
        std::string name;
        std::string audioFile;      ///< empty = nothing recorded or loaded yet
        double lengthBeats = 0.0;   ///< the loop's length; the file is stretched to fit (varispeed)
        float gain = 1.0f;          ///< linear, 0..2
        int mixerChannel = 0;       ///< 0 = master
        int group = 0;              ///< 0 = none, 1..4 = groups A..D: one member plays at a time
        bool oneShot = false;       ///< plays its loop once, then stops
        std::vector<std::string> undoLayers;   ///< earlier files, newest last (each overdub pushes one)
        std::vector<std::string> redoLayers;   ///< files undone, newest last

        static constexpr int numGroups = 4;
        static constexpr size_t maxLayers = 32;

        [[nodiscard]] bool empty() const noexcept { return audioFile.empty() || lengthBeats <= 0.0; }
    };

    /** The live looper: a grid of pads you record into or load files onto, then launch,
        stop and layer while the transport runs. See ADR-0023. */
    struct Looper
    {
        [[nodiscard]] bool operator== (const Looper&) const = default;
        static constexpr int numPads = 16;
        static constexpr int maxRecordBars = 16;

        std::array<LooperPad, numPads> pads {};
        int recordBars = 2;              ///< length of a new recording, 1..maxRecordBars; 0 = until you press again
        LaunchQuantize quantize = LaunchQuantize::bar;
        int bankSize = 16;               ///< pads shown: 8 or 16 (hidden pads keep their audio)
        bool hearInput = false;          ///< the audio input plays to the master while the looper runs
        bool capturePerformance = true;  ///< on transport stop, what the pads played lands on tracks
        bool firstLoopSetsTempo = false; ///< the first loop is recorded free and sets the song tempo

        [[nodiscard]] bool isDefault() const noexcept
        {
            for (const auto& pad : pads)
                if (! pad.empty() || ! pad.name.empty())
                    return false;
            return recordBars == 2 && quantize == LaunchQuantize::bar && bankSize == 16 && ! hearInput
                && capturePerformance && ! firstLoopSetsTempo;
        }
        /** True when no pad holds audio (the next recording is the first loop). */
        [[nodiscard]] bool allEmpty() const noexcept
        {
            for (const auto& pad : pads)
                if (! pad.empty())
                    return false;
            return true;
        }
    };

    /** A named place in the song (verse, chorus, a note to self). Markers are kept sorted
        by beat; jump to them with Ctrl+1..9 or [ and ]. See ADR-0028. */
    struct Marker
    {
        [[nodiscard]] bool operator== (const Marker&) const = default;
        Id id = invalidId;
        double beat = 0.0;
        std::string name;
    };

    /** A chord on the song's chord lane (ADR-0070), written relative to the song key so it
        keeps its meaning (its Roman numeral) when the key changes. harmony::intervals() turns
        it into notes; harmony::chordName() and harmony::numeral() spell it. Plain data: the
        enums for `borrow`, `quality` and `shape` are in Harmony.h. */
    struct ChordSymbol
    {
        [[nodiscard]] bool operator== (const ChordSymbol&) const = default;
        Id id = invalidId;
        double beat = 0.0;          ///< song time, kept sorted and never overlapping
        double lengthBeats = 4.0;
        int degree = 0;             ///< scale degree 0..6 of the key (or of the borrowed scale)
        int shift = 0;              ///< -1 lowers the root a semitone, +1 raises it (chords outside every scale)
        int borrow = 0;             ///< harmony::Borrow: 0 = the key's own scale
        int quality = 0;            ///< harmony::Quality: 0 = stacked thirds of the scale
        int notes = 3;              ///< 3 triad, 4 seventh, 5 ninth, 6 eleventh, 7 thirteenth
        std::uint16_t shape = 0;    ///< harmony::Shape bits: sus, add and altered notes
        int inversion = -1;         ///< -1 automatic (smooth voice leading), 0 root, 1..3
        int bass = -1;              ///< pitch class of another bass note (slash chord), -1 = none
        int secondaryOf = -1;       ///< 1..6: the chord is the dominant of that degree (V/x), -1 = none
        int voicing = 0;            ///< harmony::Spread: 0 close, 1 open, 2 drop 2 (ADR-0073)

        [[nodiscard]] bool sameChord (const ChordSymbol& o) const noexcept
        {
            return degree == o.degree && shift == o.shift && borrow == o.borrow && quality == o.quality && notes == o.notes
                && shape == o.shape && inversion == o.inversion && bass == o.bass && secondaryOf == o.secondaryOf
                && voicing == o.voicing;
        }
    };

    /** A key change on the chord lane (ADR-0074): from `beat` on, chords are read in `key`
        (written the way scale::songKeyText() writes it, e.g. "A", "F#m", "D Dorian") until the
        next change. Before the first change the song info key applies. */
    struct KeyChange
    {
        Id id = invalidId;
        double beat = 0.0;     ///< always after 0; kept sorted
        std::string key;

        [[nodiscard]] bool operator== (const KeyChange&) const = default;
    };

    /** A line of lyrics on the lyrics lane (ADR-0076): a phrase sung from `beat` for
        `lengthBeats`, kept sorted and never overlapping. See Lyrics.h. */
    struct LyricLine
    {
        Id id = invalidId;
        double beat = 0.0;
        double lengthBeats = 4.0;
        std::string text;   ///< UTF-8, one line, at most lyrics::maxLineBytes

        [[nodiscard]] bool operator== (const LyricLine&) const = default;
    };

    /** The song's lyrics sheet (ADR-0203): the whole lyric as the songwriter wrote it, multiline
        UTF-8 with headings and blank lines, separate from the timed lyrics lane. While `locked`
        the text is changed only after an explicit unlock (lyrics::setSheetText refuses). */
    struct LyricsSheet
    {
        std::string text;
        bool locked = false;

        [[nodiscard]] bool operator== (const LyricsSheet&) const = default;
        [[nodiscard]] bool empty() const noexcept { return text.empty() && ! locked; }
    };

    /** A part written from the chord lane (ADR-0070): an instrument's notes in one pattern,
        rewritten when the chords change as long as nobody edited them by hand (`signature`
        is the fingerprint of the notes as last written). */
    struct ChordPart
    {
        [[nodiscard]] bool operator== (const ChordPart&) const = default;
        Id pattern = invalidId;
        Id instrument = invalidId;
        int style = 0;                  ///< harmony::PartStyle
        std::uint64_t signature = 0;
    };

    /** A video that plays with the song (ADR-0051). Its first frame shows `startSeconds` into
        the song. The probe values are kept so a song opens without reading the file again. */
    struct VideoAttachment
    {
        [[nodiscard]] bool operator== (const VideoAttachment&) const = default;
        std::string file;              ///< UTF-8 path
        double startSeconds = 0.0;
        bool laneShown = true;         ///< the video lane above the tracks
        bool playerShown = true;       ///< the floating video player
        double durationSeconds = 0.0;
        int width = 0, height = 0;
        double fps = 0.0;

        /** Video time (seconds into the file) at a song time; may lie outside the video. */
        [[nodiscard]] double videoTimeAt (double songSeconds) const noexcept { return songSeconds - startSeconds; }
        [[nodiscard]] bool covers (double songSeconds) const noexcept
        {
            const auto t = videoTimeAt (songSeconds);
            return t >= 0.0 && t < durationSeconds;
        }
    };

    /** A tempo change: from `beat` on, the song runs at `bpm` (until the next point).
        Before the first point the song's own `bpm` applies. See ADR-0033. */
    struct TempoPoint
    {
        [[nodiscard]] bool operator== (const TempoPoint&) const = default;
        double beat = 0.0;
        double bpm = 120.0;
    };

    /** Tempo-map arithmetic on a base tempo plus sorted points (used by Project and the player). */
    namespace tempo
    {
        [[nodiscard]] double at (double baseBpm, const std::vector<TempoPoint>&, double beat) noexcept;
        [[nodiscard]] double secondsAt (double baseBpm, const std::vector<TempoPoint>&, double beat) noexcept;
        [[nodiscard]] double beatAt (double baseBpm, const std::vector<TempoPoint>&, double seconds) noexcept;
        /** The first tempo point after `beat`, or +infinity. */
        [[nodiscard]] double nextChangeAfter (const std::vector<TempoPoint>&, double beat) noexcept;
    }

    /** An arrangement that is not being shown (ADR-0072): its own tracks with their clips, its
        markers and loop range. The rack, patterns, mixer, automation lanes, tempo map and video
        are the song's and shared by every arrangement, as in FL Studio. */
    struct Arrangement
    {
        [[nodiscard]] bool operator== (const Arrangement&) const = default;
        std::string name;
        std::vector<Track> tracks;
        std::vector<Marker> markers;
        bool loopEnabled = true;
        double loopStartBeat = 0.0, loopEndBeat = 16.0;
    };

    /** Tracks grouped with Ctrl+G (ADR-0090). Members name it as their Track::group. Each part
        is optional: `bus` is the mixer channel they sum to (-1 none), `folder` the folder track
        they fold under (invalidId none); `linkControls` moves volume (offsets kept), mute, solo
        and arm together; `linkEdits` selects, moves, cuts and deletes their overlapping clips
        together so multi-mic takes stay in phase. */
    struct TrackGroup
    {
        [[nodiscard]] bool operator== (const TrackGroup&) const = default;
        Id id = invalidId;
        std::string name;
        int bus = -1;
        Id folder = invalidId;
        bool linkControls = true;
        bool linkEdits = true;
        /** While a linked fader is at -inf: each member channel's level relative to it, so
            bringing it back restores the balance (audit M8). Not saved in the song file. */
        std::map<int, float> parkedLevels;
    };

    /** A non-destructive VCA master (ADR-0128, audit M2): scales the post-fader gain (and post-fader
        sends) of its assigned mixer channels proportionally in the audio engine without mutating member
        faders or volume automation curves. Multiple VCAs stack multiplicatively. */
    struct Vca
    {
        [[nodiscard]] bool operator== (const Vca&) const = default;
        Id id = invalidId;
        std::string name;
        float gain = 1.0f;           ///< linear 0..maxGain (unity at 1.0)
        bool muted = false;
        std::vector<int> channels;   ///< mixer channels 1..N-1 controlled by this VCA

        static constexpr float maxGain = 1.25f;
    };

    /** Captured state of one send on a channel inside a MixSnapshot (BL-3, ADR-0183). */
    struct MixSnapshotSend
    {
        [[nodiscard]] bool operator== (const MixSnapshotSend&) const = default;
        int target = 0;         ///< destination mixer channel (> 0)
        float level = 0.5f;     ///< linear 0..Send::maxLevel
        bool preFader = false;
        bool muted = false;
        bool inverted = false;
    };

    /** Captured mixer state of one channel inside a MixSnapshot (BL-3, ADR-0183). */
    struct MixSnapshotChannel
    {
        [[nodiscard]] bool operator== (const MixSnapshotChannel&) const = default;
        int channel = 0;                       ///< mixer channel index (0 = master)
        float volume = 0.8f;                   ///< linear fader gain 0..1.25
        float pan = 0.0f;                      ///< -1..1
        bool muted = false;
        bool solo = false;
        bool mono = false;
        bool effectsOn = true;
        ChannelEq eq {};
        bool invertPolarity = false;
        float separation = 0.0f;               ///< stereo width/separation (-1..+1)
        bool swapSides = false;
        float delayMs = 0.0f;
        std::vector<MixSnapshotSend> sends;    ///< send levels/flags present at capture time
        std::vector<bool> effectBypassed;      ///< per-effect-slot bypass flags at capture time
    };

    /** A named snapshot of mixer channel settings for instant A/B recall (BL-3, ADR-0183). */
    struct MixSnapshot
    {
        [[nodiscard]] bool operator== (const MixSnapshot&) const = default;
        Id id = invalidId;
        std::string name;
        std::vector<MixSnapshotChannel> channels;
    };

    /** How the mixer channels connect, after cycles are removed. */
    struct MixGraph
    {
        std::vector<int> order;                     ///< channels 1..N-1, each after everything that feeds it
        std::vector<std::pair<int, int>> edges;     ///< accepted (from, to): outputs, sends, sidechain keys
        std::vector<bool> audible;                  ///< per channel, after mute and solo-in-place

        [[nodiscard]] bool hasEdge (int from, int to) const noexcept;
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
        /** Main swing, 0..1 (FL's main swing, ADR-0075): every second 1/16 rack step plays late,
            by up to half a step at 1, scaled by each channel's swingMix. Notes are not moved. */
        double swing = 0.0;
        PanLaw panLaw = PanLaw::linear0dB;   ///< stereo pan law across mixer and rack (ADR-0128)
        bool loopEnabled = true;
        double loopStartBeat = 0.0;
        double loopEndBeat = 16.0;
        RoleRules roleRules = RoleRules::original;   ///< how roles are worked out in this song (ADR-0215)
        SongInfo info;   ///< title, credits, key and recording date (ADR-0058)

        std::vector<Instrument> instruments;
        std::vector<Pattern> patterns;
        std::vector<Track> tracks;
        std::vector<MixerChannel> mixer;   ///< [0] is master
        RoutingViewState routingView {};   ///< v5.1 routing workspace visual state (camera, rack, destinations, visual groups)
        std::vector<AutomationLane> automation;
        std::vector<AutomationClip> automationClips;   ///< curves placed by automation clips (ADR-0085)
        std::vector<TrackGroup> trackGroups;           ///< Ctrl+G groups (ADR-0090)
        std::vector<Vca> vcas;                         ///< non-destructive VCA masters (ADR-0128)
        std::vector<MixSnapshot> mixSnapshots;         ///< named mix snapshots for A/B recall (BL-3, ADR-0183)
        /** Articulation fallbacks learnt from the maps this song has used (ADR-0106 ART-07):
            canonical id -> the one to try instead when a newer map lacks it. */
        std::map<std::string, std::string> articulationFallbacks;
        Looper looper;
        std::vector<Marker> markers;   ///< sorted by beat
        std::vector<TempoPoint> tempoPoints;   ///< sorted by beat, all after beat 0
        std::optional<VideoAttachment> video;  ///< at most one video per song (ADR-0051)
        std::vector<ChordSymbol> chords;       ///< the chord lane, sorted by beat (ADR-0070)
        std::vector<ChordPart> chordParts;     ///< parts written from the chord lane
        bool chordLaneShown = false;           ///< the chord lane above the tracks (saved with the song)
        /** Several arrangements per song (ADR-0072): the one shown lives in `tracks`, `markers`
            and the loop fields and is named `arrangementName`; `otherArrangements[i]` holds the
            rest, and `arrangementIndex` is where the shown one sits in the list (0..size). See
            Arrangements.h for switching, cloning and removing. */
        std::string arrangementName = "Arrangement";
        std::vector<Arrangement> otherArrangements;
        int arrangementIndex = 0;
        static constexpr size_t maxArrangements = 32;
        std::vector<KeyChange> keyChanges;     ///< sorted by beat, all after beat 0 (ADR-0074)
        int transpose = 0;                     ///< playback transpose of pitched instruments, -12..12 semitones (ADR-0074)
        std::vector<LyricLine> lyrics;         ///< the lyrics lane, sorted by beat (ADR-0076)
        bool lyricsLaneShown = false;          ///< the lyrics lane above the tracks (saved with the song)
        LyricsSheet lyricsSheet;               ///< the lyrics sheet (ADR-0203), separate from the lane
        std::vector<LyricAlignment> lyricAlignments;   ///< approved syllable underlays (ADR-0206)
        /** Guide steps ticked by hand (ADR-0077): guide id -> step ids. Steps with a check
            tick themselves from the song and are not stored. */
        std::map<std::string, std::vector<std::string>> guideTicks;
        /** Clip launcher settings (ADR-0086): when a launch or stop takes effect, and whether
            what was played stays in the arrangement once the transport stops. */
        LaunchQuantize launchSync = LaunchQuantize::bar;
        bool keepPerformance = true;

        static constexpr size_t maxAutomationLanes = 64;
        static constexpr size_t maxAutomationClips = 512;
        static constexpr size_t maxMarkers = 256;
        static constexpr size_t maxTempoPoints = 256;
        static constexpr size_t maxChords = 4096;
        static constexpr size_t maxKeyChanges = 64;
        static constexpr size_t maxLyricLines = 2048;
        static constexpr size_t maxVcas = 32;
        static constexpr size_t maxMixSnapshots = 64;
        static constexpr int maxTranspose = 12;

        // Tempo map (ADR-0033): the song's bpm until the first point, then each point's.
        /** Tempo in effect at a beat. */
        [[nodiscard]] double tempoAt (double beat) const noexcept;
        /** Seconds from the song start to a beat (negative beats run at the song's bpm). */
        [[nodiscard]] double secondsAt (double beat) const noexcept;
        /** The beat reached after `seconds` from the song start. */
        [[nodiscard]] double beatAt (double seconds) const noexcept;
        [[nodiscard]] double secondsBetween (double fromBeat, double toBeat) const noexcept { return secondsAt (toBeat) - secondsAt (fromBeat); }
        /** How many beats `seconds` of audio covers when it starts at `startBeat`. */
        [[nodiscard]] double beatsForSeconds (double startBeat, double seconds) const noexcept { return beatAt (secondsAt (startBeat) + seconds) - startBeat; }
        /** Adds a tempo point, or changes the one already at that beat. False when the beat is
            not after 0 or the map is full. bpm is clamped to 20..999. With keepAudioTime (every
            edit a person or the co-producer makes), audio clips keep their seconds as setTempo()
            describes; loading a file leaves it off, since the saved lengths already fit the map. */
        bool setTempoPoint (double beat, double bpm, bool keepAudioTime = false);
        /** Sets the song's starting tempo (clamped to 20..999). Audio clips that are not tempo
            matched play their file by seconds (ADR-0033), so each keeps its start beat and gets
            the length in beats (and fades) that covers the same seconds at the new tempo:
            nothing is cut off at a faster tempo and no silence is added at a slower one. */
        void setTempo (double bpm);
        void removeTempoPoint (size_t index, bool keepAudioTime = false);
        /** Runs a tempo-map edit so that audio clips keep their length (and fades) in seconds. */
        void keepAudioSeconds (const std::function<void()>& edit);
        void sortTempoPoints();

        // Markers
        /** Adds a marker (kept sorted). invalidId when the song already has maxMarkers. */
        Id addMarker (double beat, std::string name);
        [[nodiscard]] Marker* findMarker (Id);
        void removeMarker (Id);
        /** Moves a marker and keeps the list sorted. */
        void moveMarker (Id, double beat);
        void sortMarkers();
        /** The first marker strictly after / before the beat (with a small tolerance), or nullptr. */
        [[nodiscard]] const Marker* nextMarker (double beat) const;
        [[nodiscard]] const Marker* previousMarker (double beat) const;

        static constexpr int maxMixerChannels = mixerChannelLimit;  ///< master + 125 (32 in ADR-0059, 125 since ADR-0069)

        [[nodiscard]] Id newId() noexcept { return nextId++; }
        void setNextId (Id id) noexcept { nextId = id; }
        [[nodiscard]] Id peekNextId() const noexcept { return nextId; }

        // Lookup
        [[nodiscard]] Instrument* findInstrument (Id);
        [[nodiscard]] const Instrument* findInstrument (Id) const;
        [[nodiscard]] Pattern* findPattern (Id);
        [[nodiscard]] const Pattern* findPattern (Id) const;
        [[nodiscard]] Track* findTrack (Id);
        [[nodiscard]] const Track* findTrack (Id) const;
        [[nodiscard]] Clip* findClip (Id clipId, Track** owner = nullptr);
        [[nodiscard]] Effect* findEffect (Id effectId, int* channel = nullptr);
        [[nodiscard]] int trackIndex (Id trackId) const noexcept;   ///< -1 when missing
        [[nodiscard]] AutomationClip* findAutomationClip (Id id);
        [[nodiscard]] const AutomationClip* findAutomationClip (Id id) const;
        [[nodiscard]] AutomationLane* findLane (Id laneId);
        [[nodiscard]] const AutomationLane* findLane (Id laneId) const;
        /** The lane that drives this control, if any. */
        [[nodiscard]] const AutomationLane* findLaneFor (AutomationTarget, int channel, Id effectId = invalidId,
                                                         const std::string& param = {}, int sendTarget = -1) const;
        /** Adds an empty lane (or returns the existing one for that control). invalidId when
            the target does not exist or the song has too many lanes. */
        Id addAutomationLane (AutomationTarget, int channel, Id effectId = invalidId, std::string param = {}, int sendTarget = -1);
        void removeAutomationLane (Id laneId);
        /** Drops lanes whose channel or effect no longer exists. */
        void pruneAutomation();

        // Track freeze
        /** Fingerprint of everything that shapes what a track's pattern clips sound like:
            tempo, the clips, their patterns, and the instruments they play (kind, preset,
            plugin file, level, pan, mute, channel). A plugin's own settings are not part of
            it (plugins may save identical settings as different bytes): refreeze after
            changing them. */
        [[nodiscard]] std::uint64_t freezeSignature (const Track&) const;
        /** True when the track is frozen and nothing changed since: play the stems.
            Otherwise the track plays live, so it never sounds wrong. */
        [[nodiscard]] bool playsFrozen (const Track&) const;

        // Track playback
        [[nodiscard]] bool anyTrackSoloed() const noexcept;
        /** False when the track or a folder it sits in is muted, or another track is soloed
            and neither this one nor any of its folders is. */
        [[nodiscard]] bool isTrackAudible (const Track&) const noexcept;

        // Track folders (ADR-0032)
        /** The folder a track sits in, or nullptr at root level. */
        [[nodiscard]] const Track* parentFolder (const Track&) const noexcept;
        /** 0 at root level, 1 inside one folder, and so on. */
        [[nodiscard]] int trackDepth (const Track&) const noexcept;
        /** True when `folderId` is this track's folder, or a folder around that one. */
        [[nodiscard]] bool isInside (const Track&, Id folderId) const noexcept;
        /** False when a folder around the track is collapsed. */
        [[nodiscard]] bool isTrackShown (const Track&) const noexcept;
        /** Index just past a track and everything inside it (the track's own block). */
        [[nodiscard]] int blockEnd (int trackIndex) const noexcept;
        /** Puts a track into a folder (invalidId = root level) and moves its block to the end
            of that folder's block. False when the folder is not a folder, or is the track
            itself or inside it. */
        bool setTrackFolder (Id trackId, Id folderId);
        /** Removes a track. A folder's tracks move up one level and keep their clips. */
        bool removeTrack (Id trackId);
        /** Moves a track and everything inside it so it starts at `newIndex` (counted with the
            block taken out). False when nothing moves. */
        bool moveTrackBlock (Id trackId, int newIndex);
        /** Keeps the kind in step with the clips: an audio track whose only clips are pattern
            clips becomes MIDI, a MIDI track whose only clips are audio clips becomes audio. */
        void updateTrackKind (Track&) noexcept;

        // Mixer routing
        /** True when sending or routing channel `from` into `to` would not create a loop. */
        [[nodiscard]] bool canRoute (int from, int to) const;
        /** Processing order, accepted connections and audibility (mute, solo-in-place). */
        [[nodiscard]] MixGraph mixGraph() const;
        /** Adds an effect at the end of a channel's chain. invalidId if the chain is full or `type` is retired. */
        Id addEffect (int channel, std::string type, std::string pluginPath = {});
        /** Non-destructive Per-Item (Clip) FX (P2-2, ADR-0176): adds or removes an insert on an
            audio clip. Returns invalidId if clip is missing, not audio, retired, or chain is full. */
        Id addClipEffect (Id clipId, std::string type, std::string pluginPath = {});
        bool removeClipEffect (Id clipId, Id effectId);
        /** Human-readable descriptions of any retired legacy built-in effect slots in this project. */
        [[nodiscard]] std::vector<std::string> retiredNativeEffectSlots() const;

        // Non-destructive VCA masters (ADR-0128)
        Id addVca (std::string name, std::vector<int> channels = {});
        [[nodiscard]] Vca* findVca (Id);
        [[nodiscard]] const Vca* findVca (Id) const;
        bool removeVca (Id);
        /** Combined linear VCA gain for `channel` (1.0 when uncontrolled, 0.0 when any VCA mutes it). */
        [[nodiscard]] float vcaGainForChannel (int channel) const noexcept;
        /** True when at least one controlling VCA is muted on `channel`. */
        [[nodiscard]] bool vcaMutesChannel (int channel) const noexcept;

        // Mix Snapshots (BL-3, ADR-0183)
        [[nodiscard]] MixSnapshot* findMixSnapshot (Id);
        [[nodiscard]] const MixSnapshot* findMixSnapshot (Id) const;

        // Editing helpers (each calls changed())
        Id addInstrument (std::string name, InstrumentKind kind, std::string pluginPath = {});
        void removeInstrument (Id);
        Id addPattern (std::string name);
        Id addTrack (std::string name, TrackKind kind = TrackKind::audio);
        /** Moves a track to `newIndex` (clamped). False when the track does not exist or does not move. */
        bool moveTrack (Id trackId, int newIndex);
        Id addPatternClip (Id trackId, Id patternId, double startBeat);
        Id addAudioClip (Id trackId, std::string file, double startBeat, double lengthBeats);
        void removeClip (Id clipId);
        /** Cuts a clip in two at `beat`; the right part keeps playing the same material.
            Returns the new right-hand clip, or invalidId when `beat` is not inside the clip. */
        Id splitClip (Id clipId, double beat);
        /** Splits every clip on a track that crosses `beat`. Returns how many were split. */
        int splitTrackAt (Id trackId, double beat);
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
        /** Takes over an edited copy of this song, keeping this song's own listeners. Tells nobody. */
        void adopt (Project&& edited)
        {
            edited.listeners = std::move (listeners);
            edited.nextListener = nextListener;
            *this = std::move (edited);
        }
        [[nodiscard]] std::uint64_t revision() const noexcept { return currentRevision; }

        /** A ready-to-play starter song so a new user hears something immediately. */
        static Project createDemo();

    private:
        Id nextId = 1;
        std::uint64_t currentRevision = 0;
        std::map<int, std::function<void()>> listeners;
        int nextListener = 1;
    };

    /** Captures every mixer channel's state (fader, pan, mute, solo, mono, polarity, EQ, stereo
        width, delay, sends, and per-slot effect bypass) into a named MixSnapshot (BL-3, ADR-0183).
        Returns invalidId if the project already has Project::maxMixSnapshots. */
    [[nodiscard]] Id captureMixSnapshot (Project&, const std::string& name);
    /** Recalls a saved MixSnapshot onto matching mixer channels, sends, and effect slots safely,
        leaving any channels or effects added since capture untouched (BL-3, ADR-0183). */
    [[nodiscard]] bool applyMixSnapshot (Project&, Id snapshotId);

    /** A fixed palette for tracks, patterns and instruments (dark-theme friendly). */
    [[nodiscard]] std::uint32_t paletteColour (int index) noexcept;
    /** The colours of note groups 1..15 (group 0 draws in its instrument's colour), shared by
        every look like the track palette (ADR-0068). */
    [[nodiscard]] std::uint32_t noteGroupColour (int group) noexcept;
}
