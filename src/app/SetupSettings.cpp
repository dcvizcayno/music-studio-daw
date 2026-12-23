#include "SetupSettings.h"

#include <atomic>
#include <cstdlib>

namespace ms::app::setup
{
    juce::PropertiesFile::Options appSettingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "app";
        o.folderName = "Music Studio";
        o.filenameSuffix = ".settings";
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }

    juce::File shortcutsOverridesFile()
    {
        return appSettingsOptions().getDefaultFile().getSiblingFile ("shortcuts.json");
    }

    juce::File themesRootFolder()
    {
        return appSettingsOptions().getDefaultFile().getSiblingFile ("Themes");
    }

    namespace
    {
        std::atomic<bool>& reducedMotionFlag() noexcept
        {
            static std::atomic<bool> flag { false };
            return flag;
        }
    }

    bool reducedMotionEnabled() noexcept
    {
        return reducedMotionFlag().load (std::memory_order_relaxed);
    }

    void setReducedMotionEnabled (bool enabled) noexcept
    {
        reducedMotionFlag().store (enabled, std::memory_order_relaxed);
    }

    juce::File defaultSongsFolder (const juce::File& documents, const juce::File& earlierSongs)
    {
        if (earlierSongs.isDirectory() && ! earlierSongs.findChildFiles (juce::File::findFiles, false, "*.mssong").isEmpty())
            return earlierSongs;
        return documents.getChildFile ("Music Studio").getChildFile ("Songs");
    }

    juce::File defaultSongsFolder()
    {
        return defaultSongsFolder (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Music Studio/Songs"));
    }

    juce::StringArray splitFolders (const juce::String& text)
    {
        juce::StringArray out;
        for (auto line : juce::StringArray::fromLines (text))
        {
            line = line.trim();
            if (line.isEmpty() || ! juce::File::isAbsolutePath (line))
                continue;
            const juce::File f (line);
            out.addIfNotAlreadyThere (f.getFullPathName());
        }
        return out;
    }

    juce::String joinFolders (const juce::StringArray& list)
    {
        return list.joinIntoString ("\n");
    }

    Folders loadFolders (const juce::PropertiesFile& props)
    {
        Folders f;
        const auto songs = props.getValue (key::songsFolder);
        f.songs = songs.isNotEmpty() && juce::File::isAbsolutePath (songs) ? juce::File (songs) : defaultSongsFolder();
        f.samples = splitFolders (props.getValue (key::sampleFolders));
        f.plugins = splitFolders (props.getValue (key::pluginFolders));
        return f;
    }

    void saveFolders (juce::PropertiesFile& props, const Folders& f)
    {
        if (f.songs == defaultSongsFolder())
            props.removeValue (key::songsFolder);   // follows the default if it ever changes
        else
            props.setValue (key::songsFolder, f.songs.getFullPathName());
        props.setValue (key::sampleFolders, joinFolders (f.samples));
        props.setValue (key::pluginFolders, joinFolders (f.plugins));
        props.saveIfNeeded();
    }

    juce::String addFolder (juce::StringArray& list, const juce::File& folder, const juce::File& programFolder)
    {
        if (folder == juce::File() || ! folder.isDirectory())
            return "That folder does not exist.";
        if (programFolder != juce::File() && (folder == programFolder || folder.isAChildOf (programFolder)))
            return "Keep your files outside the Music Studio program folder, so an update never touches them.";
        for (const auto& existing : list)
        {
            const juce::File e (existing);
            if (e == folder)
                return "That folder is already in the list.";
            if (folder.isAChildOf (e))
                return "That folder is inside " + e.getFullPathName() + ", which is already searched.";
        }
        list.add (folder.getFullPathName());
        return {};
    }

    double samplesToMs (int samples, double sampleRate)
    {
        return sampleRate > 0.0 ? 1000.0 * samples / sampleRate : 0.0;
    }

    juce::String describeBuffer (int samples, double sampleRate)
    {
        return juce::String (samples) + " samples (" + juce::String (samplesToMs (samples, sampleRate), 1) + " ms)";
    }

    namespace
    {
        juce::String percent (double share) { return juce::String (juce::roundToInt (100.0 * share)) + "%"; }
        juce::String count (std::uint64_t n) { return juce::String (static_cast<juce::int64> (n)); }
    }

    juce::String describeLoad (const core::CallbackStats::Reading& r)
    {
        if (r.callbacks == 0)
            return "-";
        return "average " + percent (r.averageLoad) + "   |   99% under " + percent (r.p99Load)
             + "   |   longest " + percent (r.maxLoad);
    }

    juce::String describeMisses (const core::CallbackStats::Reading& r)
    {
        auto text = count (r.missed) + " missed by Music Studio   |   " + count (r.late) + " started late by the system";
        if (r.late > 0)
            text << " (worst " << juce::String (r.worstDelayMs, 1) << " ms)";
        return text;
    }

    double shortDriverDeadlineMs (const juce::String& driverType, int outputDelaySamples, int bufferSamples, double sampleRate)
    {
        if (driverType != "ASIO" || outputDelaySamples <= 0 || outputDelaySamples >= bufferSamples)
            return 0.0;
        return samplesToMs (outputDelaySamples, sampleRate);
    }

    juce::String performanceVerdict (const core::CallbackStats::Reading& r, std::uint32_t clippedBuffers, double deadlineShare)
    {
        juce::StringArray found;
        // Close to the driver's deadline counts too: the driver needs part of that time itself.
        const bool shortDeadline = deadlineShare < 1.0
                                   && (r.p99Load >= 0.8 * deadlineShare || r.maxLoad >= deadlineShare);
        if (shortDeadline)
            found.add ("Some buffers took about as long as this driver allows, or longer. It allows less time than the buffer lasts, "
                       "so try a shorter buffer. If that does not help, freeze heavy tracks or switch off effects.");
        else if (r.missed > 0)
            found.add ("Music Studio was too slow for some buffers. Use a longer buffer, freeze heavy tracks or switch off effects.");
        if (r.late > 0)
            found.add ("The audio driver or the system started some buffers late while Music Studio was on time. "
                       "Look at drivers, USB and other programs.");
        if (clippedBuffers > 0)
            found.add ("The mix went over 0 dBFS and was clipped, which sounds like crackle. Turn the master down or end it "
                       "with a limiter; the buffer length does not change this.");
        if (! found.isEmpty())
            return found.joinIntoString ("\n");
        return "Nothing wrong so far. Press Start again, play the part that breaks up, then look here. If you hear a break and "
               "this stays clean, it happened after the sound left Music Studio: the driver, the USB connection or the interface.";
    }

    bool looksWireless (const juce::String& deviceName)
    {
        for (const auto* word : { "bluetooth", "airpods", "hands-free", "handsfree", "wireless", "buds" })
            if (deviceName.containsIgnoreCase (word))
                return true;
        return false;
    }

    int validLogMinutes (int minutes) noexcept
    {
        constexpr int lengths[] { 1, 2, 5, 10 };
        int best = 2;
        for (const auto m : lengths)
            if (std::abs (minutes - m) < std::abs (minutes - best))
                best = m;
        return best;
    }
}
