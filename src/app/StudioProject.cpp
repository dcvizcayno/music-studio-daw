// FL plan step 7 on the Studio (ADR-0075): templates, zipped projects and the undo history list.
#include "Studio.h"
#include "ProjectFile.h"

#include <ms/model/History.h>

namespace ms::app
{
    void Studio::newSongFrom (model::Project start, const model::SongInfo& info)
    {
        currentFile = juce::File();
        start.clearListeners();
        start.info = model::sanitised (info);
        replaceProject (std::move (start));
    }

    juce::File Studio::templatesFolder() const
    {
        return userLibraryFolder().getChildFile ("Templates");
    }

    core::Result Studio::saveAsTemplate (const juce::String& name)
    {
        const auto clean = juce::File::createLegalFileName (name.trim());
        if (clean.isEmpty())
            return core::Result::failure ("Give the template a name.");
        const auto folder = templatesFolder();
        if (const auto made = folder.createDirectory(); made.failed())
            return core::Result::failure (made.getErrorMessage().toStdString());
        syncPluginStates();
        auto copy = song;
        copy.clearListeners();
        copy.info = {};   // a template is a starting point: the new song's form fills the info
        const auto target = folder.getChildFile (clean + songFileExtension);
        auto result = saveProject (copy, target);
        if (result.ok())
            setMessage ("Saved the template \"" + clean + "\". New song offers it under Start from.");
        return result;
    }

    core::Result Studio::saveZipped (const juce::File& zip, ZipReport& report)
    {
        syncPluginStates();
        auto result = saveZippedProject (song, songExtras(), zip.withFileExtension (zippedProjectExtension), &report);
        if (result.ok())
            setMessage ("Saved " + zip.withFileExtension (zippedProjectExtension).getFileName() + " with "
                        + juce::String (report.mediaFiles) + (report.mediaFiles == 1 ? " media file" : " media files")
                        + (report.missing.empty() ? juce::String() : ", " + juce::String (static_cast<int> (report.missing.size())) + " missing"));
        return result;
    }

    core::Result Studio::openZipped (const juce::File& zip)
    {
        juce::File songFile;
        if (auto r = unzipProject (zip, unzipFolderFor (zip), songFile); r.failed())
            return r;
        auto result = openFrom (songFile);
        if (result.ok())
            setMessage ("Unpacked and opened " + songFile.getFileName() + " in " + songFile.getParentDirectory().getFullPathName());
        return result;
    }

    Studio::History Studio::history() const
    {
        // States oldest first: the undo stack, the song as it is, then the redo stack (whose
        // back is the next redo, so it runs backwards).
        std::vector<const model::Project*> states;
        for (const auto& p : undoStack)
            states.push_back (&p);
        states.push_back (&song);
        for (auto it = redoStack.rbegin(); it != redoStack.rend(); ++it)
            states.push_back (&*it);

        History h;
        h.current = static_cast<int> (undoStack.size());
        h.names.add (undoStack.size() >= maxUndo ? "Oldest step kept" : "Start");
        for (size_t i = 1; i < states.size(); ++i)
            h.names.add (juce::String::fromUTF8 (model::history::describe (*states[i - 1], *states[i]).c_str()));
        return h;
    }

    bool Studio::jumpToHistory (int index)
    {
        const auto current = static_cast<int> (undoStack.size());
        const auto last = current + static_cast<int> (redoStack.size());
        if (index < 0 || index > last || index == current)
            return false;
        abandonPerformance();
        // Moves the copies between the stacks directly, so the engine hears one change.
        for (int at = current; at > index; --at)
        {
            redoStack.push_back (std::move (song));
            song = std::move (undoStack.back());
            undoStack.pop_back();
        }
        for (int at = current; at < index; ++at)
        {
            undoStack.push_back (std::move (song));
            song = std::move (redoStack.back());
            redoStack.pop_back();
        }
        attachToSong();
        changed();
        return true;
    }
}
