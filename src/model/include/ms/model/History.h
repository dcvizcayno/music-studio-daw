#pragma once

#include "Project.h"

#include <string>

/** Names for undo steps (FL's undo history list, ADR-0075). Undo keeps whole copies of the
    song, so a step's name comes from comparing the copy before it with the one after it,
    without every edit having to name itself. */
namespace ms::model::history
{
    /** A short, plain name for what changed between two versions of a song, such as
        "Notes in Pattern 2", "Add track Vocals" or "Tempo 128 BPM". "Edit" when the change is
        not one it knows, "No change" when the songs are the same. */
    [[nodiscard]] std::string describe (const Project& before, const Project& after);
}
