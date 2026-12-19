#pragma once

#include "../Studio.h"
#include <ms/model/Arrangements.h>
#include <ms/model/Patterns.h>

namespace ms::app
{
    inline void confirmDeletePattern (juce::Component& parent, Studio& studio, model::Id id)
    {
        const auto& song = studio.project();
        const auto* p = song.findPattern (id);
        if (! p || song.patterns.size() <= 1 || studio.isRecording())
        {
            studio.setMessage ("Stop recording and keep at least one pattern.");
            return;
        }
        const int clips = model::arrangements::patternUses (song, id);
        auto options = juce::MessageBoxOptions()
            .withIconType (juce::MessageBoxIconType::WarningIcon)
            .withTitle ("Delete pattern?")
            .withMessage ("Delete " + juce::String::fromUTF8 (p->name.c_str())
                          + " and its notes, steps, controllers and lyric alignments? "
                          + juce::String (clips) + " clip(s) will also be removed. Instruments stay in the song.")
            .withAssociatedComponent (&parent).withButton ("Delete").withButton ("Cancel");
        juce::AlertWindow::showAsync (options, [safe = juce::Component::SafePointer<juce::Component> (&parent),
                                               &studio, id, clips] (int result)
        {
            if (result != 1 || safe == nullptr || studio.isRecording()) return;
            auto before = studio.project();
            const auto error = model::patterns::deletePattern (studio.project(), id, clips);
            if (! error.empty()) { studio.setMessage (juce::String (error)); return; }
            studio.checkpointFrom (std::move (before));
            studio.changed();
            studio.setMessage ("Pattern deleted. Undo to restore.");
        });
    }
}
