#pragma once

#include <ms/model/Grooves.h>
#include <ms/model/SampleLibrary.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <map>
#include <mutex>

/** The saved sample library (ADR-0095): every drum sample and loop found in the user's sample
    folders, with its category, style tags and the user's corrections. Kept as JSON beside the app
    settings so the browser opens with it at once; a background scan picks up new and changed files.
    Stars and tags stay in the browser library (BrowserLibrary.h), keyed by the file's path. */
namespace ms::app::sampleLibrary
{
    /** Audio files the scan looks at. */
    [[nodiscard]] juce::String wildcard();

    class Library
    {
    public:
        [[nodiscard]] static Library load (const juce::File&);
        bool save (const juce::File&) const;

        [[nodiscard]] static Library fromJson (const juce::var&);
        [[nodiscard]] juce::var toJson() const;

        [[nodiscard]] const model::samples::Entry* find (const juce::String& path) const;
        void put (model::samples::Entry);
        /** The user's category for a file; false when the file is not in the library. */
        bool correct (const juce::String& path, model::samples::Category);
        [[nodiscard]] const std::map<std::string, model::samples::Entry>& entries() const noexcept { return byPath; }
        [[nodiscard]] int count (model::samples::Category) const;
        [[nodiscard]] bool empty() const noexcept { return byPath.empty(); }
        [[nodiscard]] juce::int64 scannedAt() const noexcept { return lastScan; }
        void setScannedAt (juce::int64 ms) noexcept { lastScan = ms; }

    private:
        std::map<std::string, model::samples::Entry> byPath;
        juce::int64 lastScan = 0;
    };

    /** The user's sample for a groove voice (ADR-0096), or empty to use the built-in sound. A
        starred sample of the right category wins, then the first by name. Cross-stick takes a snare
        tagged rim; high and low tom take the highest and lowest tuned toms; clave, shaker and conga
        take percussion with that word in the name. Files that no longer exist are skipped. */
    [[nodiscard]] juce::String sampleForVoice (const Library&, model::grooves::Voice,
                                               const std::function<bool (const juce::String& path)>& isStarred);

    /** Reads up to `maxSeconds` of a file (mixed to mono) and measures it. Empty when unreadable. */
    [[nodiscard]] std::optional<model::samples::Features> analyseFile (juce::AudioFormatManager&, const juce::File&,
                                                                      double maxSeconds = 6.0);

    /** One file as the scan sees it, classified: unchanged files keep their entry (and correction),
        new or changed ones are measured again. */
    [[nodiscard]] model::samples::Entry refresh (juce::AudioFormatManager&, const juce::File&, const model::samples::Entry* previous);

    /** Merges a scan into the library: files found replace their entries; a file that is gone is
        dropped unless its folder is missing too (an unplugged drive keeps its corrections). */
    [[nodiscard]] Library merge (const Library& previous, const std::vector<model::samples::Entry>& found,
                                 const juce::Array<juce::File>& roots);

    /** Scans folders on its own thread. Poll finished() from the message thread, then take(). */
    class Scanner final : private juce::Thread
    {
    public:
        Scanner (juce::Array<juce::File> roots, Library previous, int maxFiles = 20000);
        ~Scanner() override;

        void begin() { startThread (juce::Thread::Priority::low); }
        void cancel() { signalThreadShouldExit(); }
        [[nodiscard]] bool finished() const noexcept { return done.load(); }
        /** "Sorting samples: 120 of 900". */
        [[nodiscard]] juce::String status() const;
        /** The merged library (call once, after finished()). */
        [[nodiscard]] Library take();

    private:
        void run() override;

        juce::Array<juce::File> roots;
        Library previous, result;
        int maxFiles;
        std::atomic<int> total { 0 }, progress { 0 };
        std::atomic<bool> done { false };
        mutable std::mutex lock;
    };

    /** Outcome of a background similarity search (ADR-0158). */
    struct SimilarityResult
    {
        Library updatedLibrary;
        juce::File targetFile;
        std::optional<model::samples::Features> targetFeatures;
        std::vector<model::samples::SimilarMatch> matches;
        juce::String error;
        bool cancelled = false;
    };

    /** Background job that analyses `target` and ranks acoustically similar local audio files
        across `roots`, reusing cached descriptors for unchanged files and invalidating changed
        ones (ADR-0158). Runs at low priority off the audio thread and supports cooperative cancel. */
    class SimilarityJob final : private juce::Thread
    {
    public:
        SimilarityJob (juce::File target, juce::Array<juce::File> roots, Library previous,
                       int maxFiles = 20000, int maxResults = 200);
        ~SimilarityJob() override;

        void begin() { startThread (juce::Thread::Priority::low); }
        void cancel()
        {
            cancelRequested.store (true);
            signalThreadShouldExit();
        }
        [[nodiscard]] bool finished() const noexcept { return done.load(); }
        /** "Analysing similar sounds: 42 of 300". */
        [[nodiscard]] juce::String status() const;
        /** Call once, after finished(). */
        [[nodiscard]] SimilarityResult take();

    private:
        void run() override;
        [[nodiscard]] bool cancelledNow() const noexcept { return cancelRequested.load() || threadShouldExit(); }

        juce::File target;
        juce::Array<juce::File> roots;
        Library previous;
        int maxFiles, maxResults;
        SimilarityResult result;
        std::atomic<int> total { 0 }, progress { 0 };
        std::atomic<bool> cancelRequested { false };
        std::atomic<bool> done { false };
        mutable std::mutex lock;
    };
}
