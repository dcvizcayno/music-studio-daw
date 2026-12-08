#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <memory>
#include <vector>

namespace ms::app
{
    /** Crash recovery for one running session (ADR-0012).

        While the song has unsaved changes, the app writes it here every so often. Each
        running window owns one session: a song file, a small JSON note naming the file
        it came from, and an inter-process lock held for the session's lifetime. A clean
        exit, a save, or opening another song discards the session's files. Files left
        behind by a session whose lock is free belong to an app that crashed or was
        killed, and are offered back on the next start.

        Everything stays local, in the app's data folder. Nothing is uploaded. */
    class SessionRecovery
    {
    public:
        struct Entry
        {
            juce::String sessionId;
            juce::File song;           ///< the recovery copy
            juce::File original;       ///< the song file it came from, or empty if never saved
            juce::Time savedAt;
        };

        /** Starts a session in `folder` (created if missing) and takes its lock. */
        explicit SessionRecovery (juce::File folder);
        ~SessionRecovery();

        /** Writes the song for this session, replacing the previous copy atomically. */
        core::Result save (const model::Project&, const juce::File& original, const juce::var& extras = {});
        /** Deletes this session's files (clean exit, save, new song). */
        void discard();
        [[nodiscard]] bool hasSavedCopy() const;
        [[nodiscard]] juce::Time lastSaved() const noexcept { return savedAt; }
        [[nodiscard]] const juce::String& sessionId() const noexcept { return id; }

        /** Copies left by sessions that are no longer running, newest first. */
        [[nodiscard]] std::vector<Entry> orphans() const;
        [[nodiscard]] static core::Result restore (const Entry&, model::Project& out, juce::var* extras = nullptr);
        static void remove (const Entry&);

        /** <app data>/Music Studio/Recovery */
        [[nodiscard]] static juce::File defaultFolder();

    private:
        [[nodiscard]] juce::File songFile (const juce::String& sid) const;
        [[nodiscard]] juce::File noteFile (const juce::String& sid) const;
        [[nodiscard]] static juce::String lockName (const juce::String& sid);

        juce::File dir;
        juce::String id;
        std::unique_ptr<juce::InterProcessLock> lock;
        juce::Time savedAt;
    };
}
