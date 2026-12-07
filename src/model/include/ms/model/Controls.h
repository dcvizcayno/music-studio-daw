#pragma once

#include <ms/model/Project.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ms::model
{
    /** MIDI controller lanes in patterns (CC 0..127 and pitch bend): naming, values and
        editing helpers. Points are kept sorted by beat; a value holds until the next point. */

    inline constexpr size_t maxControlPoints = 4096;   ///< per lane

    struct ControllerInfo
    {
        int lane = 1;
        const char* name = "";
    };

    /** The lanes offered first in the editor, most used first. */
    [[nodiscard]] const std::vector<ControllerInfo>& commonControllers();

    /** "Mod wheel (CC 1)", "Pitch bend", "CC 20" ... */
    [[nodiscard]] std::string controllerName (int lane);

    /** What an instrument assumes before a lane's first point (pitch bend and pan: centre,
        volume: 100, expression: full, resonance and brightness: centre, everything else: 0). */
    [[nodiscard]] float controllerDefault (int lane) noexcept;

    /** True for on/off controllers (sustain and other switches, CC 64 to 69). */
    [[nodiscard]] bool isSwitchController (int lane) noexcept;

    /** The value in force at `beat`: the last point at or before it, else `fallback`. */
    [[nodiscard]] float controlValueAt (const std::vector<ControlPoint>&, double beat, float fallback) noexcept;

    /** Removes the points in [from, to), inserts `with` (which must lie inside it) and keeps
        the lane sorted and within maxControlPoints. */
    void replaceControlRange (std::vector<ControlPoint>&, double from, double to, const std::vector<ControlPoint>& with);

    /** A straight line as held steps every `stepBeats`, from (fromBeat, fromValue) up to but
        not including toBeat, which gets the end value. Works in either direction. */
    [[nodiscard]] std::vector<ControlPoint> controlLine (double fromBeat, float fromValue, double toBeat, float toValue,
                                                         double stepBeats);

    /** Drops points that repeat the value before them. Returns how many were dropped. */
    int simplifyControls (std::vector<ControlPoint>&);

    /** A lane value as a MIDI message on channel 1 (CC: 0xB0, pitch bend: 0xE0 with 14 bits,
        program: 0xC0 with value * 127). */
    void controlToMidi (int lane, float value, std::uint8_t& status, std::uint8_t& data1, std::uint8_t& data2) noexcept;

    /** The lane and value of a MIDI CC, pitch bend or program change; false for anything else. */
    [[nodiscard]] bool midiToControl (std::uint8_t status, std::uint8_t data1, std::uint8_t data2, int& lane, float& value) noexcept;

    /** The lane of one instrument in a pattern, created on demand. nullptr without the pattern. */
    std::vector<ControlPoint>* controlLane (Project&, Id patternId, Id instrumentId, int lane);
}
