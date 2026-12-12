#pragma once

#include "Project.h"

#include <functional>
#include <string>
#include <vector>

/** Every media file a song points at (ADR-0075), for zipped projects: audio clips and their
    tempo sources, takes, frozen stems, locked audio, sampler samples, SoundFonts, looper pads
    with their layers, and the video. Plugins are installed programs, not song files, and are
    never included. Covers the arrangements that are not shown as well. */
namespace ms::model::files
{
    /** Calls `visit` with each non-empty path field, which it may rewrite in place. */
    void forEachPath (Project&, const std::function<void (std::string&)>& visit);
    /** Each path once, in the order forEachPath meets them. */
    [[nodiscard]] std::vector<std::string> paths (const Project&);
}
