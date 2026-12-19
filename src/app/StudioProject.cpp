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
        std::vector<std::string> labels;
        labels.reserve (undoLabels.size() + redoLabels.size());
        for (const auto& lbl : undoLabels)
            labels.push_back (lbl);
        for (auto it = redoLabels.rbegin(); it != redoLabels.rend(); ++it)
            labels.push_back (*it);
        for (size_t i = 1; i < states.size(); ++i)
        {
            if (i - 1 < labels.size() && ! labels[i - 1].empty())
                h.names.add (juce::String::fromUTF8 (labels[i - 1].c_str()));
            else
                h.names.add (juce::String::fromUTF8 (model::history::describe (*states[i - 1], *states[i]).c_str()));
        }
        return h;
    }

    bool Studio::jumpToHistory (int index)
    {
        const auto current = static_cast<int> (undoStack.size());
        const auto last = current + static_cast<int> (redoStack.size());
        if (index < 0 || index > last || index == current)
            return false;
        abandonPerformance();
        auto beforeJump = song;
        beforeJump.clearListeners();
        bool crossedAudio = false;
        // Moves the copies between the stacks directly, so the engine hears at most one change
        // (and zero changes when every crossed step is routing-layout-only).
        for (int at = current; at > index; --at)
        {
            const auto kind = undoKinds.empty() ? HistoryKind::audio : undoKinds.back();
            const auto label = undoLabels.empty() ? std::string {} : undoLabels.back();
            if (kind != HistoryKind::routingLayout)
                crossedAudio = true;
            redoStack.push_back (std::move (song));
            redoKinds.push_back (kind);
            redoLabels.push_back (label);
            song = std::move (undoStack.back());
            undoStack.pop_back();
            if (! undoKinds.empty()) undoKinds.pop_back();
            if (! undoLabels.empty()) undoLabels.pop_back();
        }
        for (int at = current; at < index; ++at)
        {
            const auto kind = redoKinds.empty() ? HistoryKind::audio : redoKinds.back();
            const auto label = redoLabels.empty() ? std::string {} : redoLabels.back();
            if (kind != HistoryKind::routingLayout)
                crossedAudio = true;
            undoStack.push_back (std::move (song));
            undoKinds.push_back (kind);
            undoLabels.push_back (label);
            song = std::move (redoStack.back());
            redoStack.pop_back();
            if (! redoKinds.empty()) redoKinds.pop_back();
            if (! redoLabels.empty()) redoLabels.pop_back();
        }
        attachToSong();
        auto afterJump = song;
        afterJump.clearListeners();
        if (! crossedAudio && model::differsOnlyInRoutingLayout (beforeJump, afterJump))
        {
            // Keep the live camera while restoring the jumped-to layout.
            const auto liveCamera = beforeJump.routingView;
            song.routingView.hasSavedCamera = liveCamera.hasSavedCamera;
            song.routingView.zoom = liveCamera.zoom;
            song.routingView.centerX = liveCamera.centerX;
            song.routingView.centerY = liveCamera.centerY;
            song.routingView.matrixScrollX = liveCamera.matrixScrollX;
            song.routingView.matrixScrollY = liveCamera.matrixScrollY;
            dirty = true;
            ++editCount;
            listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
            return true;
        }
        changed();
        return true;
    }
}
