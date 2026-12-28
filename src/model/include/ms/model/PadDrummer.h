#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/** Mr Drummer (ADR-0226): a pad drum instrument. 32 pads in two banks of 16, each pad with
    velocity layers, choke groups, envelopes and its own mixer channel, played by a pad
    controller, the mouse or the piano roll. Pure data and rules; no JUCE. */
namespace ms::model
{
    class Project;
}

namespace ms::model::drummer
{
    inline constexpr int padsPerBank = 16, bankCount = 2, padCount = padsPerBank * bankCount;
    inline constexpr int maxLayers = 16;      ///< per pad
    inline constexpr int maxChokeGroup = 16;
    inline constexpr int colourCount = 7;     ///< pad colours, the look's seven content colours
    inline constexpr int ownOutput = -1;      ///< Pad::output: the instrument's own mixer channel

    /** One sound on a pad, heard for a range of velocities. */
    struct Layer
    {
        [[nodiscard]] bool operator== (const Layer&) const = default;
        std::string file;         ///< UTF-8 path of the user's sample; empty = the built-in `sound`
        std::string sound;        ///< built-in sound id (see factorySound); used while `file` is empty
        float volume = 1.0f;      ///< linear 0..1.25
        float pan = 0.0f;         ///< -1..1
        float tune = 0.0f;        ///< semitones, -12..12
        bool reverse = false;
        int lowVelocity = 1, highVelocity = 127;

        [[nodiscard]] bool empty() const noexcept { return file.empty() && sound.empty(); }
    };

    /** A volume or pan envelope. Off = the sample plays as it is, to its end. */
    struct Envelope
    {
        [[nodiscard]] bool operator== (const Envelope&) const = default;
        bool on = false;
        float attack = 0.0f;      ///< seconds, 0..5
        float decay = 0.25f;      ///< seconds, 0..10
        float sustain = 0.5f;     ///< 0..1
        float release = 0.15f;    ///< seconds, 0..10, from the note's end
        float attackBend = 0.0f, decayBend = 0.0f, releaseBend = 0.0f;   ///< -1 (slow start) .. 0 (straight) .. 1 (fast start)
        float amount = 1.0f;      ///< pan only: -1 (to the left) .. 1 (to the right)
    };

    /** Which layers sound when several cover the velocity of a hit. */
    enum class LayerPlay { together, cycle, random, randomFresh };

    struct Pad
    {
        [[nodiscard]] bool operator== (const Pad&) const = default;
        std::string name;
        std::string part;                 ///< what the pad is ("kick", "closedHat" ...; see parts()): its icon, and where beats go
        int colour = 0;                   ///< 0..colourCount-1
        int note = 36;                    ///< MIDI note that plays it, 0..127
        float volume = 0.8f;              ///< linear 0..1.25
        float pan = 0.0f;                 ///< -1..1
        float pitch = 0.0f;               ///< semitones, -24..24
        bool muted = false, solo = false;
        bool scaleVolume = true;          ///< harder hits are louder; off = velocity only picks the layer
        int cut = 0;                      ///< hits on this pad silence pads cut by this group; 0 = none
        int cutBy = 0;                    ///< the group that silences this pad; 0 = none
        int output = ownOutput;           ///< mixer channel, or ownOutput
        LayerPlay layerPlay = LayerPlay::together;
        bool lockLayers = true;           ///< neighbouring velocity ranges move together
        Envelope volumeEnv, panEnv;
        std::vector<Layer> layers;
    };

    struct Kit
    {
        [[nodiscard]] bool operator== (const Kit&) const = default;
        std::string preset = "studio";    ///< the starter kit it began as, or "" for a kit of the user's
        std::string name = "Studio Kit";
        std::vector<Pad> pads;            ///< always padCount, pad 1 (bottom left of bank A) first
    };

    /** What a pad can be. `gmNote` is its General MIDI key. */
    struct Part
    {
        const char* id;
        const char* name;
        const char* icon;                 ///< an instrument icon id (InstrumentIcons.h)
        int colour;
        int gmNote;
    };
    [[nodiscard]] const std::vector<Part>& parts();
    [[nodiscard]] const Part* findPart (std::string_view id) noexcept;

    // Starter kits -------------------------------------------------------------------
    struct KitPreset
    {
        const char* id;
        const char* name;
        const char* description;
    };
    [[nodiscard]] const std::vector<KitPreset>& kitPresets();
    /** The starter kit ("studio" when the id is unknown). */
    [[nodiscard]] Kit makeKit (std::string_view presetId);
    /** Puts a starter kit's sounds, names and colours on `kit`, keeping its pad notes and pad outputs.
        Drums the user moved to other pads stay where the user put them. */
    void changeSounds (Kit& kit, const Kit& sounds);
    /** Loads a kit of the user's, with the drums on the pads it was saved with. The instrument keeps
        its pad notes, and notes already written move to the pad that now has their drum. Returns how
        many moved. The caller calls changed(). */
    int loadKit (Project&, std::uint64_t instrumentId, const Kit& loaded);
    /** An empty pad that keeps `pad`'s note. */
    [[nodiscard]] Pad emptyPad (int index, int note);

    /** Built-in sound ids: "gm:<kit>:<note>:<strike>" plays a drum of the General MIDI set,
        "voice:<kind>:<style>:<strike>" one of the app's own drum voices. Strike is 1..127. */
    struct FactorySound
    {
        bool gm = false;
        int kit = 0, note = 36;
        std::string kind, style;
        int strike = 127;
    };
    [[nodiscard]] bool parseFactorySound (std::string_view id, FactorySound& out);

    // Pad notes ----------------------------------------------------------------------
    struct NoteLayout
    {
        const char* id;
        const char* name;
        const char* description;
    };
    [[nodiscard]] const std::vector<NoteLayout>& noteLayouts();
    /** The 32 notes of a layout, or empty when the id is unknown. */
    [[nodiscard]] std::vector<int> layoutNotes (std::string_view layoutId);
    [[nodiscard]] std::vector<int> notesOf (const Kit&);

    /** The first pad played by `note`, or -1. */
    [[nodiscard]] int padForNote (const Kit&, int note) noexcept;
    /** The first pad that is `part`, or the closest stand-in (a pedal hat for a missing closed hat
        and so on), or -1. */
    [[nodiscard]] int padForPart (const Kit&, std::string_view part) noexcept;
    /** The note the rack's step lane plays: the kick, or pad 1. */
    [[nodiscard]] int stepNote (const Kit&) noexcept;

    /** The kit's notes after pads from `firstPad` on learned `learned`. A pad elsewhere that used one
        of those notes gets a note that came free, so no pad is left without its own. */
    [[nodiscard]] std::vector<int> learnNotes (const Kit&, int firstPad, const std::vector<int>& learned);

    /** Gives pads new notes. Notes already written for this instrument move along, so a beat keeps
        its sounds. Returns how many written notes moved. The caller calls changed(). */
    int setPadNotes (Project&, std::uint64_t instrumentId, const std::vector<int>& notes);

    /** Two pads trade drums (sounds, settings and mixer channels) and keep their notes. Notes already
        written follow their drum. Returns how many moved. The caller calls changed(). */
    int swapPads (Project&, std::uint64_t instrumentId, int a, int b);

    // Layers -------------------------------------------------------------------------
    /** Shares the velocities evenly between the layers, with no overlap. */
    void spreadEven (Pad&);
    /** Sets a layer's velocity range; with lockLayers its neighbours follow. */
    void setLayerRange (Pad&, int layer, int low, int high);
    /** The layers covering a velocity (indices). */
    [[nodiscard]] std::vector<int> layersAt (const Pad&, int velocity);
    /** Puts samples on a pad: over the built-in sounds, or after the user's own layers. */
    void addSamples (Pad&, const std::vector<std::string>& utf8Paths, bool replace);

    /** The envelope's shape between two levels: x 0..1 in, 0..1 out. */
    [[nodiscard]] float bendCurve (float x, float bend) noexcept;

    /** Clamps every number and makes exactly padCount pads. */
    void sanitise (Kit&);

    // Starter beats ------------------------------------------------------------------
    /** One bar (or two) as rows of steps: 'X' accent, 'x' hit, 'o' ghost, '.' rest. */
    struct BeatRow
    {
        const char* part;
        const char* steps;
    };
    struct Beat
    {
        const char* id;
        const char* name;
        const char* family;
        int bpm;                          ///< the tempo it is written for (information only)
        std::vector<BeatRow> rows;
    };
    [[nodiscard]] const std::vector<Beat>& beats();
    [[nodiscard]] const Beat* findBeat (std::string_view id) noexcept;

    struct Hit
    {
        double beat = 0.0, length = 0.25;
        std::string part;
        int velocity = 100;               ///< 1..127
    };
    [[nodiscard]] std::vector<Hit> hitsOf (const Beat&, int& steps);
    /** Writes hits into the pattern as this instrument's notes, replacing what it had there, and
        makes the pattern `steps` long (kept when it is a longer multiple: the beat repeats).
        Returns the notes written. The caller owns the undo step and calls changed(). */
    int writeHits (Project&, std::uint64_t patternId, std::uint64_t instrumentId, const std::vector<Hit>&, int steps);
    /** The part a General MIDI drum key plays, "" when none. */
    [[nodiscard]] std::string partForGmNote (int note);
}
