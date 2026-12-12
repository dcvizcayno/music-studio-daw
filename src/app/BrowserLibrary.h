#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

/** The browser's logic without any UI (ADR-0066): the search language, starred items and
    tags kept between runs, plugin presets on disk, and sample stepping. Separate from the
    views so tests can use it. */
namespace ms::app::browser
{
    // =============================================================================================
    // Search

    /** True when `text` matches `pattern` as a whole, ignoring case: `*` stands for any run of
        characters (also none), `?` for exactly one. */
    [[nodiscard]] bool wildcardMatch (const juce::String& pattern, const juce::String& text);

    /** A parsed browser search (FL's Ctrl+F search, with wildcards and AND, OR, NOT).

        - Words are terms; terms side by side must all match (AND). "AND" or "&" may be written.
        - "OR" or "|" separates alternatives; AND binds tighter, so `kick snare OR clap` means
          (kick and snare) or clap.
        - "NOT", "-" or "!" in front of a term excludes it: `kick -loop`, `kick NOT 808`.
        - A term without wildcards matches anywhere inside a field (`kic` finds "Big kick").
          A term with `*` or `?` must match a whole field or a whole word of it: `kick*` finds
          names that start with kick, `*.wav` file names that end in .wav.
        - "Double quotes" keep spaces in one term. The words AND, OR and NOT are keywords only in
          capitals, so a search for "rock and roll" still looks for those three words. */
    class Query
    {
    public:
        Query() = default;
        [[nodiscard]] static Query parse (const juce::String& text);

        [[nodiscard]] bool isEmpty() const noexcept { return groups.empty(); }
        /** True when the item described by `fields` (name, type, tags, folder...) matches. An empty
            query matches everything. */
        [[nodiscard]] bool matches (const juce::StringArray& fields) const;

    private:
        struct Term
        {
            juce::String text;
            bool negate = false;
            bool wildcard = false;
        };
        static bool termMatches (const Term&, const juce::StringArray& fields);
        std::vector<std::vector<Term>> groups;   // OR of AND groups
    };

    // =============================================================================================
    // Starred items and tags

    /** Comma-separated tags, trimmed, without empties or repeats (case-insensitive), in the
        order given. */
    [[nodiscard]] juce::StringArray parseTags (const juce::String& text);

    /** What the user starred and tagged in the browser, by item key ("audio:<path>",
        "plugin:<path>", "builtin:<spec>", "preset:<path>", "midi:<path>"). Saved as JSON beside
        the app settings, so it lasts between songs and runs. */
    class Library
    {
    public:
        static constexpr int fileVersion = 1;

        [[nodiscard]] bool isStarred (const juce::String& key) const { return starred.count (key) > 0; }
        void setStarred (const juce::String& key, bool on);
        void toggleStarred (const juce::String& key) { setStarred (key, ! isStarred (key)); }
        [[nodiscard]] const std::set<juce::String>& starredKeys() const noexcept { return starred; }

        [[nodiscard]] juce::StringArray tags (const juce::String& key) const;
        /** Replaces the item's tags (an empty list removes them). */
        void setTags (const juce::String& key, const juce::StringArray&);
        /** Every tag in use, sorted case-insensitively. */
        [[nodiscard]] juce::StringArray allTags() const;

        /** Changes since the last load or save. */
        [[nodiscard]] bool isDirty() const noexcept { return dirty; }

        [[nodiscard]] juce::var toVar() const;
        /** Reads what toVar wrote. Unknown or broken entries are skipped. */
        static Library fromVar (const juce::var&);

        /** Missing or unreadable files give an empty library. */
        static Library load (const juce::File&);
        /** Writes the file (creating its folder). Clears the dirty flag on success. */
        bool save (const juce::File&);

    private:
        std::set<juce::String> starred;
        std::map<juce::String, juce::StringArray> tagMap;
        bool dirty = false;
    };

    // =============================================================================================
    // Plugin presets

    /** A plugin's saved state as a file, "<library>/Presets/<plugin name>/<preset name>.mspreset".
        JSON: { "format": "Music Studio preset", "version": 1, "name", "plugin": { "name",
        "path", "format", "instrument" }, "state": base64 }. */
    struct Preset
    {
        static constexpr const char* extension = ".mspreset";
        static constexpr const char* formatName = "Music Studio preset";
        static constexpr int fileVersion = 1;

        juce::String name;            ///< the preset's own name
        juce::String pluginName;
        juce::String pluginPath;      ///< the plugin file it belongs to
        juce::String pluginFormat;    ///< "VST3", "CLAP", "AudioUnit", "LV2"
        bool instrument = false;
        juce::File file;              ///< where it is stored (set by find/read/save)
    };

    /** The folder presets go into: `<library>/Presets`. */
    [[nodiscard]] juce::File presetsFolder (const juce::File& libraryFolder);

    /** A name that is safe as a file or folder name on every system ("Bass: wide/1" becomes
        "Bass- wide-1"); never empty. */
    [[nodiscard]] juce::String safeFileName (const juce::String&);

    /** Writes `state` as a preset under `presetsFolder`/<plugin name>/<name>.mspreset, replacing a
        preset of the same name. Returns the file, or an invalid File with `error` set. */
    juce::File savePreset (const juce::File& presetsFolder, const Preset& meta, const std::vector<std::uint8_t>& state,
                           juce::String& error);

    /** Reads a preset file. Returns nothing (with `error` set) when it is not one or is broken. */
    [[nodiscard]] std::optional<Preset> readPreset (const juce::File&, std::vector<std::uint8_t>& state, juce::String& error);

    /** Every readable preset under `presetsFolder`, sorted by plugin name then preset name, at
        most `maxPresets`. With a `pluginPath`, only that plugin's presets. */
    [[nodiscard]] std::vector<Preset> findPresets (const juce::File& presetsFolder, const juce::String& pluginPath = {},
                                                   int maxPresets = 2000);

    // =============================================================================================
    // Sample stepping

    /** FL's Shift+Up/Down in the browser: the index of the next (direction 1) or previous (-1)
        entry in a list of `count`, from `current` (-1 = nothing chosen yet: the first or last).
        Stops at either end. -1 when the list is empty. */
    [[nodiscard]] int stepIndex (int current, int direction, int count) noexcept;
}
