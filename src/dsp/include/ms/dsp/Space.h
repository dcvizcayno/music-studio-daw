#pragma once

#include <ms/dsp/Effects.h>

#include <cstddef>
#include <memory>
#include <vector>

/** Space reverb and Echo delay (ADR-0102), our own designs for return buses: 100% wet by preset,
    filters on the return, and ducking that lowers the effect while the dry part plays. They sit
    beside the older Reverb and Delay, which stay unchanged. */
namespace ms::dsp::space
{
    /** Parameter indexes, in paramSpecs order (stable: songs store parameters by id). */
    inline constexpr int typeIndex = 0, preDelayIndex = 1, decayIndex = 2, dampingIndex = 3, modulationIndex = 4,
                         widthIndex = 5, lowCutIndex = 6, highCutIndex = 7, duckIndex = 8, mixIndex = 9;

    /** The kinds of space, in the order of the Type choice. */
    enum class Kind { room, chamber, plate, hall, spring, ambience };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}

namespace ms::dsp::echo
{
    inline constexpr int modeIndex = 0, characterIndex = 1, syncIndex = 2, beatsLeftIndex = 3, beatsRightIndex = 4,
                         offsetRightIndex = 5, msLeftIndex = 6, msRightIndex = 7, feedbackIndex = 8, saturationIndex = 9,
                         modulationIndex = 10, detuneIndex = 11, widthIndex = 12, lowCutIndex = 13, highCutIndex = 14,
                         duckIndex = 15, mixIndex = 16;

    enum class Mode { mono, stereo, pingPong, doubler };
    enum class Character { digital, analog, tape, loFi };

    /** Delay times in seconds for the left and right lines from the parameters and the tempo. */
    struct Times { double left, right; };
    [[nodiscard]] Times times (const float* values, size_t count, double bpm) noexcept;   ///< missing values use defaults

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
