#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/** The sample library (ADR-0095): sorts the user's drum samples and loops into categories, first by
    folder and file names, then by how they sound, and tags kick and snare styles. Pure C++: the app
    reads the audio and keeps the library on disk; nothing leaves the computer. */
namespace ms::model::samples
{
    enum class Category
    {
        kick, snare, clap, closedHat, openHat, tom, cymbal, ride, cowbell, percussion, loop, other
    };

    /** Every category in browser order, `other` last. */
    [[nodiscard]] const std::vector<Category>& allCategories();
    /** Stable id for files ("kick", "closedHat" ...). */
    [[nodiscard]] const char* toString (Category) noexcept;
    [[nodiscard]] std::optional<Category> categoryFromString (const std::string&) noexcept;
    /** Plural heading: "Kicks", "Closed hats", "Unsorted". */
    [[nodiscard]] const char* displayName (Category) noexcept;

    /** Where a category came from. A user's correction always wins and survives rescans. */
    enum class Source { name, sound, user };
    [[nodiscard]] const char* toString (Source) noexcept;
    [[nodiscard]] Source sourceFromString (const std::string&) noexcept;

    /** Lower-case words of a name: "OpenHat_808-03" gives open, hat, 808, 03. */
    [[nodiscard]] std::vector<std::string> words (const std::string& name);

    /** The category a file name says, if any. `path` may hold folders; the file name is read first,
        then its folders from the nearest one up (at most three). */
    [[nodiscard]] std::optional<Category> categoryFromName (const std::string& path);

    /** What the analysis measured. Times in seconds, levels as ratios of total energy.
        Every field is invariant to overall sample gain so loud and quiet copies match closely. */
    struct Features
    {
        double lengthSec = 0.0;      ///< the whole file
        double attackSec = 0.0;      ///< start until half the loudest point
        double decaySec = 0.0;       ///< loudest point until 30 dB down (or the end)
        double lowRatio = 0.0;       ///< energy below about 150 Hz
        double lowMidRatio = 0.0;    ///< energy between about 150 Hz and 600 Hz
        double midRatio = 0.0;       ///< energy between about 600 Hz and 2.5 kHz
        double highMidRatio = 0.0;   ///< energy between about 2.5 kHz and 5 kHz
        double highRatio = 0.0;      ///< energy above about 5 kHz
        double clickRatio = 0.0;     ///< share of the first 10 ms above about 3 kHz
        double brightHz = 0.0;       ///< zero crossings as a rough brightness (half the crossing rate)
        double pitchHz = 0.0;        ///< steady pitch after the hit, 0 = none found
        double crestDb = 0.0;        ///< peak-to-RMS ratio in dB over the active sounding window
        int earlyBursts = 0;         ///< separate hits in the first 60 ms (claps)
        int onsets = 0;              ///< hits over the whole analysed part (loops)
        [[nodiscard]] bool operator== (const Features&) const noexcept;
    };

    /** Measures mono audio. `totalSec` is the file's whole length when only its start was read
        (0 = the buffer is the whole file). */
    [[nodiscard]] Features analyse (const float* mono, int numSamples, double sampleRate, double totalSec = 0.0);

    /** A best guess from the sound alone. */
    [[nodiscard]] Category categoryFromSound (const Features&);

    /** Style tags for a kick: "808", "909", "tight", "vintage", "clicky" (any that fit). */
    [[nodiscard]] std::vector<std::string> kickStyles (const Features&, const std::string& path);
    /** Style tags for a snare: "tight", "fat", "rim", "brush", "clap" (any that fit). */
    [[nodiscard]] std::vector<std::string> snareStyles (const Features&, const std::string& path);
    /** Display name of a style tag: "808 sub", "Clap layer". */
    [[nodiscard]] std::string styleName (const std::string& tag);

    /** MIDI key nearest a frequency, or -1 below 20 Hz. */
    [[nodiscard]] int keyFromHz (double hz) noexcept;

    /** One file in the library. */
    struct Entry
    {
        std::string path;            ///< UTF-8
        std::int64_t size = 0, modified = 0;   ///< to see when a file changed
        Category category = Category::other;
        Source source = Source::sound;
        std::vector<std::string> styles;
        int rootKey = -1;            ///< tuned kicks, toms and 808s; -1 = not tuned
        double lengthSec = 0.0;
        bool analysed = false;       ///< false when the file could not be read
        std::optional<Features> features;   ///< cached acoustic descriptor (ADR-0158)
        [[nodiscard]] bool operator== (const Entry&) const = default;
    };

    /** Fills category, styles and root key from the name and the features. A user source is kept. */
    void classify (Entry&, const Features&);

    /** Sets a user's category. The styles are kept for kicks and snares and cleared otherwise. */
    void correct (Entry&, Category);

    /** Gain- and filename-invariant acoustic similarity in [0, 1] (1 = identical descriptor). */
    [[nodiscard]] double similarityScore (const Features& target, const Features& candidate) noexcept;

    /** Options for similarity ranking (ADR-0158). */
    struct SimilarOptions
    {
        std::optional<Category> categoryFilter;   ///< empty = all categories
        int maxResults = 50;
        double minScore = 0.0;                    ///< minimum score in [0, 1]
    };

    /** One ranked match from findSimilar(). */
    struct SimilarMatch
    {
        std::string path;
        Category category = Category::other;
        double score = 0.0;                       ///< 0..1 (1 = closest match)
        double lengthSec = 0.0;
        std::vector<std::string> styles;
        int rootKey = -1;
        [[nodiscard]] bool operator== (const SimilarMatch&) const = default;
    };

    /** Ranks library entries by acoustic similarity to `target`, skipping `excludePath` and entries
        without valid cached features. Ties break deterministically by path. */
    [[nodiscard]] std::vector<SimilarMatch> findSimilar (const Features& target,
                                                         const std::vector<Entry>& entries,
                                                         const std::string& excludePath = {},
                                                         const SimilarOptions& options = {});
}
