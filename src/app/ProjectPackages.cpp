#include "ProjectPackages.h"

#include "ProjectFile.h"

#include <ms/model/Files.h>

#include <map>
#include <memory>
#include <set>

namespace ms::app
{
    namespace
    {
        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        /** WAV and FLAC barely shrink, so media is stored with light compression to keep big
            projects quick to zip; the song text compresses well. */
        constexpr int mediaCompression = 1;
        constexpr int songCompression = 9;

        bool isSafeEntryName (const juce::String& name)
        {
            if (name.isEmpty() || name.startsWithChar ('/') || name.startsWithChar ('\\') || name.containsChar (':'))
                return false;
            for (const auto& part : juce::StringArray::fromTokens (name.replaceCharacter ('\\', '/'), "/", {}))
                if (part == "..")
                    return false;
            return true;
        }
    }

    model::Project basicTemplate()
    {
        model::Project p;
        p.bpm = 120.0;
        p.loopEnabled = true;
        p.loopStartBeat = 0.0;
        p.loopEndBeat = 16.0;
        p.addInstrument ("Kick", model::InstrumentKind::kick);
        p.addInstrument ("Clap", model::InstrumentKind::clap);
        p.addInstrument ("Hat", model::InstrumentKind::hat);
        p.addInstrument ("Snare", model::InstrumentKind::snare);
        const auto bass = p.addInstrument ("Bass", model::InstrumentKind::synth);
        const auto keys = p.addInstrument ("Keys", model::InstrumentKind::synth);
        p.findInstrument (bass)->preset = "bass";
        p.findInstrument (keys)->preset = "keys";
        p.addPattern ("Pattern 1");
        p.addTrack ("Drums", model::TrackKind::midi);
        p.addTrack ("Bass", model::TrackKind::midi);
        p.addTrack ("Keys", model::TrackKind::midi);
        p.addTrack ("Audio 1", model::TrackKind::audio);
        p.clearListeners();
        return p;
    }

    core::Result saveZippedProject (const model::Project& song, const juce::var& extras, const juce::File& zip, ZipReport* report)
    {
        ZipReport local;
        auto& out = report != nullptr ? *report : local;
        out = {};

        auto copy = song;
        copy.clearListeners();

        // Each readable file gets one name under Samples/, shared by every place that uses it.
        std::map<std::string, juce::String> stored;
        std::set<juce::String> taken;
        std::vector<std::pair<juce::File, juce::String>> media;
        model::files::forEachPath (copy, [&] (std::string& path)
        {
            if (const auto known = stored.find (path); known != stored.end())
            {
                path = known->second.toStdString();
                return;
            }
            const juce::File file (u (path));
            if (! juce::File::isAbsolutePath (u (path)) || ! file.existsAsFile())
            {
                if (std::find (out.missing.begin(), out.missing.end(), path) == out.missing.end())
                    out.missing.push_back (path);
                return;
            }
            auto name = juce::File::createLegalFileName (file.getFileName());
            if (name.isEmpty())
                name = "media";
            const auto stem = juce::File (name).getFileNameWithoutExtension();
            const auto ext = juce::File (name).getFileExtension();
            for (int n = 2; taken.count (name.toLowerCase()) > 0; ++n)
                name = stem + "_" + juce::String (n) + ext;
            taken.insert (name.toLowerCase());
            const auto entry = juce::String (zippedMediaFolder) + "/" + name;
            stored[path] = entry;
            media.emplace_back (file, entry);
            path = entry.toStdString();
        });

        auto songName = juce::File::createLegalFileName (zip.getFileNameWithoutExtension());
        if (songName.isEmpty())
            songName = "Song";

        juce::ZipFile::Builder builder;
        const auto json = projectToJson (copy, extras);
        builder.addEntry (new juce::MemoryInputStream (json.toRawUTF8(), json.getNumBytesAsUTF8(), true), songCompression,
                          songName + songFileExtension, juce::Time::getCurrentTime());
        for (const auto& [file, entry] : media)
            builder.addFile (file, mediaCompression, entry);

        juce::TemporaryFile temp (zip);
        {
            juce::FileOutputStream stream (temp.getFile());
            if (! stream.openedOk())
                return core::Result::failure ("Cannot write " + zip.getFullPathName().toStdString());
            if (! builder.writeToStream (stream, nullptr))
                return core::Result::failure ("Could not write the zipped project (a media file may have become unreadable).");
            stream.flush();
            if (stream.getStatus().failed())
                return core::Result::failure (stream.getStatus().getErrorMessage().toStdString());
        }
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Cannot replace " + zip.getFullPathName().toStdString());
        out.mediaFiles = static_cast<int> (media.size());
        return core::Result::success();
    }

    juce::File unzipFolderFor (const juce::File& zip)
    {
        const auto parent = zip.getParentDirectory();
        const auto base = juce::File::createLegalFileName (zip.getFileNameWithoutExtension()).trim();
        auto folder = parent.getChildFile (base.isEmpty() ? juce::String ("Song") : base);
        for (int n = 2; folder.exists(); ++n)
            folder = parent.getChildFile ((base.isEmpty() ? juce::String ("Song") : base) + " (" + juce::String (n) + ")");
        return folder;
    }

    core::Result unzipProject (const juce::File& zipFile, const juce::File& folder, juce::File& songOut, const UnzipLimits& limits)
    {
        juce::ZipFile zip (zipFile);
        if (zip.getNumEntries() == 0)
            return core::Result::failure ("This is not a zipped project, or it is empty.");

        // A zip that unpacks far larger than it is (a "zip bomb") is refused before anything is
        // written (audit M10): limits on entries and total size, and room left on the disk.
        if (zip.getNumEntries() > limits.maxEntries)
            return core::Result::failure ("The zip holds more than " + std::to_string (limits.maxEntries) + " files; it is not a zipped project.");
        juce::int64 total = 0;
        for (int i = 0; i < zip.getNumEntries(); ++i)
            total += std::max<juce::int64> (0, zip.getEntry (i)->uncompressedSize);
        if (total > limits.maxBytes)
            return core::Result::failure ("The zip would unpack to more than "
                                          + std::to_string (limits.maxBytes / (1024LL * 1024)) + " MB; it is not a zipped project.");
        if (const auto free = folder.getParentDirectory().getBytesFreeOnVolume(); free > 0 && total + limits.headroomBytes > free)
            return core::Result::failure ("There is not enough free disk space to unpack this project ("
                                          + std::to_string ((total + limits.headroomBytes) / (1024 * 1024)) + " MB needed).");

        int songIndex = -1;
        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            const auto name = zip.getEntry (i)->filename;
            if (! isSafeEntryName (name))
                return core::Result::failure ("The zip holds a file that would be unpacked outside its folder: " + name.toStdString());
            if (songIndex < 0 && ! name.containsAnyOf ("/\\") && name.endsWithIgnoreCase (songFileExtension))
                songIndex = i;
        }
        if (songIndex < 0)
            return core::Result::failure ("The zip has no song (.mssong) at its top level.");

        if (folder.exists() && (! folder.isDirectory() || folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0))
            return core::Result::failure ("The folder to unpack into is not empty: " + folder.getFullPathName().toStdString());
        if (const auto made = folder.createDirectory(); made.failed())
            return core::Result::failure (made.getErrorMessage().toStdString());

        for (int i = 0; i < zip.getNumEntries(); ++i)
            if (const auto r = zip.uncompressEntry (i, folder, juce::ZipFile::OverwriteFiles::no, juce::ZipFile::FollowSymlinks::no); r.failed())
                return core::Result::failure (r.getErrorMessage().toStdString());

        const auto song = folder.getChildFile (zip.getEntry (songIndex)->filename);
        model::Project project;
        juce::var extras;
        if (const auto r = loadProject (song, project, &extras); r.failed())
            return r;

        // Relative media paths point into the folder now; full paths (files that were missing
        // when the zip was made) stay as they were.
        model::files::forEachPath (project, [&folder] (std::string& path)
        {
            const auto text = u (path);
            if (! juce::File::isAbsolutePath (text) && isSafeEntryName (text))
                path = folder.getChildFile (text.replaceCharacter ('\\', '/')).getFullPathName().toStdString();
        });
        if (const auto r = saveProject (project, song, extras); r.failed())
            return r;
        songOut = song;
        return core::Result::success();
    }

    juce::Array<juce::File> listTemplates (const juce::File& folder)
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + songFileExtension);
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
                   { return a.getFileName().compareNatural (b.getFileName()) < 0; });
        return files;
    }
}
