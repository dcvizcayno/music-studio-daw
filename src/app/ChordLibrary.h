#pragma once

#include <ms/model/Harmony.h>

#include <juce_core/juce_core.h>

#include <functional>

/** The user's own chord material (ADR-0073), kept on this computer only: progressions they
    saved from the Chords tab, and an index of chord moves found in their own songs, which
    ranks the Next suggestions. Nothing is sent anywhere. */
namespace ms::app::chordlib
{
    /** Saved progressions, "progressions.json" beside app.settings. A missing or unreadable
        file is an empty list. Each progression keeps up to `maxChords` chords. */
    inline constexpr std::size_t maxChords = 16;
    inline constexpr std::size_t maxProgressions = 200;
    [[nodiscard]] std::vector<model::harmony::Progression> loadProgressions (const juce::File&);
    [[nodiscard]] bool saveProgressions (const juce::File&, const std::vector<model::harmony::Progression>&);

    /** Chord moves counted over the songs in a folder (and its subfolders). */
    struct Index
    {
        model::harmony::PairCounts counts;
        int songs = 0;           ///< songs that had a chord lane
        int scanned = 0;         ///< song files looked at
    };

    /** Reads every .mssong under `folder` (at most `maxFiles`) and counts the moves on their
        chord lanes. `cacheFile` keeps each file's counts with its modification time, so only
        new or changed songs are read again; it is rewritten at the end. `shouldStop` is
        polled between files (from a worker thread). */
    inline constexpr int maxFiles = 2000;
    [[nodiscard]] Index buildIndex (const juce::File& folder, const juce::File& cacheFile,
                                    const std::function<bool()>& shouldStop = {});
}
