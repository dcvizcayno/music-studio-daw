#include "ms/engine/PluginLoadMarker.h"

#if JUCE_WINDOWS
 #include <process.h>
#else
 #include <unistd.h>
#endif

namespace ms::engine
{
    namespace
    {
        int currentProcessId() noexcept
        {
#if JUCE_WINDOWS
            return _getpid();
#else
            return static_cast<int> (getpid());
#endif
        }
    }

    QuarantineReason PendingPluginLoad::quarantineReason() const noexcept
    {
        if (stage == "restoreState") return QuarantineReason::hostCrashOnStateRestore;
        if (stage == "prepare")      return QuarantineReason::hostCrashOnPrepare;
        if (stage == "editor")       return QuarantineReason::hostCrashOnEditor;
        return QuarantineReason::hostCrashOnLoad;
    }

    juce::File PluginLoadMarker::defaultMarkerFile()
    {
#if JUCE_MAC
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
#else
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#endif
        return base.getChildFile ("Music Studio").getChildFile ("plugin-load-active.json");
    }

    bool PluginLoadMarker::write (const juce::File& file, const PendingPluginLoad& info)
    {
        if (info.path.isEmpty())
            return false;
        if (! file.getParentDirectory().createDirectory())
            return false;
        auto* o = new juce::DynamicObject();
        o->setProperty ("version", 1);
        o->setProperty ("path", info.path);
        o->setProperty ("name", info.name.isNotEmpty() ? info.name : juce::File (info.path).getFileNameWithoutExtension());
        o->setProperty ("stage", info.stage.isNotEmpty() ? info.stage : juce::String ("load"));
        if (info.song.isNotEmpty())
            o->setProperty ("song", info.song);
        o->setProperty ("startedAtUtc", info.startedAtUtc.isNotEmpty() ? info.startedAtUtc : juce::Time::getCurrentTime().toISO8601 (true));
        o->setProperty ("pid", info.pid > 0 ? info.pid : currentProcessId());

        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (juce::JSON::toString (juce::var (o), true)))
            return false;
        return temp.overwriteTargetFileWithTemporary();
    }

    void PluginLoadMarker::clear (const juce::File& file)
    {
        if (file.existsAsFile())
            (void) file.deleteFile();
    }

    std::optional<PendingPluginLoad> PluginLoadMarker::read (const juce::File& file)
    {
        if (! file.existsAsFile() || file.getSize() > 64 * 1024)
            return std::nullopt;
        const auto v = juce::JSON::parse (file.loadFileAsString());
        if (! v.isObject())
            return std::nullopt;
        PendingPluginLoad out;
        out.path = v.getProperty ("path", {}).toString().substring (0, 4096);
        if (out.path.isEmpty())
            return std::nullopt;
        out.name = v.getProperty ("name", {}).toString().substring (0, 200);
        if (out.name.isEmpty())
            out.name = juce::File (out.path).getFileNameWithoutExtension();
        out.stage = v.getProperty ("stage", "load").toString().substring (0, 40);
        out.song = v.getProperty ("song", {}).toString().substring (0, 200);
        out.startedAtUtc = v.getProperty ("startedAtUtc", {}).toString().substring (0, 64);
        out.pid = static_cast<int> (v.getProperty ("pid", 0));
        return out;
    }

    PluginLoadMarker::ScopedGuard::ScopedGuard (juce::File markerFile, const PendingPluginLoad& info)
        : file (std::move (markerFile))
    {
        if (file != juce::File() && info.path.isNotEmpty())
            active = PluginLoadMarker::write (file, info);
    }

    PluginLoadMarker::ScopedGuard::~ScopedGuard()
    {
        if (active)
            PluginLoadMarker::clear (file);
    }
}
