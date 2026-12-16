#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace ms::ui::tabler
{
    /** Shared semantic Tabler outline icons (24x24 grid, ~1.8 rounded stroke, ADR-0195).
        Geometry is parsed once and cached off the audio thread; zero network/CDN dependencies.
        Source: Tabler Icons outline collection (MIT license; recorded in THIRD_PARTY_NOTICES.md). */
    enum class Icon
    {
        gauge,
        filter,
        waveform,
        tape,
        sliders,
        headphones,
        lock,
        lockOpen,
        cpu,
        chevronLeft,
        chevronRight,
        search,
        restore,
        copyArrowRight,
        copyArrowLeft,
        power,
        zoomIn,
        resizeCorner,
        play,
        pause,
        sparkles,
        palette,
        folderOpen,
        refresh,
        trash,
        undo,
        redo,
        star,
        download,
        upload,
        share,
        duplicate,
        edit,
        check,
        alertTriangle,
        eye,
        closeX,
        plus,
        externalLink,
        shieldCheck
    };

    /** Returns the cached 24x24 vector path for `icon` (centerline stroke geometry). */
    [[nodiscard]] const juce::Path& path (Icon icon);

    /** Draws `icon` centred inside `box` using rounded strokes scaled proportionally to `box`. */
    void draw (juce::Graphics& g, Icon icon, juce::Rectangle<float> box, juce::Colour colour, float strokeWidth = 1.8f);

    /** Returns the reviewed Tabler Icons source revision for manifest/notices verification. */
    [[nodiscard]] const char* sourceRevision() noexcept;
}
