#include "SessionRecovery.h"
#include "ProjectFile.h"

#include <algorithm>
#include <mutex>
#include <set>

namespace ms::app
{
    namespace
    {
        constexpr const char* songPrefix = "session-";

        // Sessions alive in this process. POSIX record locks never conflict inside one
        // process, so the lock alone cannot tell a sibling window from a dead session.
        std::mutex liveMutex;
        std::set<juce::String>& liveSessions()
        {
            static std::set<juce::String> s;
            return s;
        }

        bool isLiveHere (const juce::String& sid)
        {
            const std::lock_guard<std::mutex> g (liveMutex);
            return liveSessions().count (sid) > 0;
        }

        /** JUCE keeps an empty lock file per name on macOS and Linux (Windows uses a named
            mutex). Delete it once a session is over so they do not pile up. */
        void deleteLockFile ([[maybe_unused]] const juce::String& name)
        {
           #if JUCE_MAC
            juce::File ("~/Library/Caches/com.juce.locks").getChildFile (name).deleteFile();
            juce::File ("/tmp/com.juce.locks").getChildFile (name).deleteFile();
           #elif JUCE_LINUX || JUCE_BSD
            juce::File ("/var/tmp").getChildFile (name).deleteFile();
            juce::File ("/tmp").getChildFile (name).deleteFile();
           #endif
        }
    }

    SessionRecovery::SessionRecovery (juce::File folder)
        : dir (std::move (folder)),
          id (juce::Uuid().toDashedString())
    {
        dir.createDirectory();
        lock = std::make_unique<juce::InterProcessLock> (lockName (id));
        lock->enter (0);
        const std::lock_guard<std::mutex> g (liveMutex);
        liveSessions().insert (id);
    }

    SessionRecovery::~SessionRecovery()
    {
        {
            const std::lock_guard<std::mutex> g (liveMutex);
            liveSessions().erase (id);
        }
        lock.reset();  // releases the lock; files stay unless discard() ran
        if (! hasSavedCopy())
            deleteLockFile (lockName (id));
    }

    juce::File SessionRecovery::songFile (const juce::String& sid) const
    {
        return dir.getChildFile (songPrefix + sid + songFileExtension);
    }

    juce::File SessionRecovery::noteFile (const juce::String& sid) const
    {
        return dir.getChildFile (songPrefix + sid + ".json");
    }

    juce::String SessionRecovery::lockName (const juce::String& sid)
    {
        return "MusicStudio-session-" + sid;
    }

    juce::File SessionRecovery::defaultFolder()
    {
       #if JUCE_MAC
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
       #else
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #endif
        return base.getChildFile ("Music Studio").getChildFile ("Recovery");
    }

    core::Result SessionRecovery::save (const model::Project& p, const juce::File& original, const juce::var& extras)
    {
        if (! dir.isDirectory() && ! dir.createDirectory())
            return core::Result::failure ("Could not create " + dir.getFullPathName().toStdString());

        if (auto r = saveProject (p, songFile (id), extras); r.failed())
            return r;

        const auto now = juce::Time::getCurrentTime();
        auto* note = new juce::DynamicObject();
        note->setProperty ("original", original == juce::File() ? juce::String() : original.getFullPathName());
        note->setProperty ("savedAt", now.toMilliseconds());
        juce::TemporaryFile temp (noteFile (id));
        if (! temp.getFile().replaceWithText (juce::JSON::toString (juce::var (note)), false, false, "\n")
            || ! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not write " + noteFile (id).getFullPathName().toStdString());

        savedAt = now;
        return core::Result::success();
    }

    bool SessionRecovery::hasSavedCopy() const { return songFile (id).existsAsFile(); }

    void SessionRecovery::discard()
    {
        songFile (id).deleteFile();
        noteFile (id).deleteFile();
        savedAt = {};
    }

    std::vector<SessionRecovery::Entry> SessionRecovery::orphans() const
    {
        std::vector<Entry> found;
        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, juce::String (songPrefix) + "*" + songFileExtension))
        {
            const auto sid = f.getFileNameWithoutExtension().fromFirstOccurrenceOf (songPrefix, false, false);
            if (sid.isEmpty() || sid == id || isLiveHere (sid))
                continue;

            // Another running app holds this session's lock: leave it alone.
            juce::InterProcessLock probe (lockName (sid));
            if (! probe.enter (0))
                continue;
            probe.exit();

            Entry e;
            e.sessionId = sid;
            e.song = f;
            e.savedAt = f.getLastModificationTime();
            const auto note = juce::JSON::parse (noteFile (sid).loadFileAsString());
            if (const auto original = note["original"].toString(); original.isNotEmpty()
                && juce::File::isAbsolutePath (original))
                e.original = juce::File (original);
            if (note.hasProperty ("savedAt"))
                e.savedAt = juce::Time (static_cast<juce::int64> (note["savedAt"]));
            found.push_back (std::move (e));
        }
        std::sort (found.begin(), found.end(), [] (const Entry& a, const Entry& b) { return a.savedAt > b.savedAt; });
        return found;
    }

    core::Result SessionRecovery::restore (const Entry& e, model::Project& out, juce::var* extras)
    {
        return loadProject (e.song, out, extras);
    }

    void SessionRecovery::remove (const Entry& e)
    {
        e.song.deleteFile();
        e.song.withFileExtension (".json").deleteFile();
        deleteLockFile (lockName (e.sessionId));
    }
}
