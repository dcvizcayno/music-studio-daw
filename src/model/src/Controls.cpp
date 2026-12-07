#include <ms/model/Controls.h>

#include <algorithm>
#include <cmath>

namespace ms::model
{
    const std::vector<ControllerInfo>& commonControllers()
    {
        static const std::vector<ControllerInfo> list {
            { 1, "Mod wheel" },
            { pitchBendLane, "Pitch bend" },
            { 11, "Expression" },
            { 64, "Sustain pedal" },
            { 7, "Volume" },
            { 10, "Pan" },
            { 74, "Brightness" },
            { 71, "Resonance" },
            { 2, "Breath" },
        };
        return list;
    }

    std::string controllerName (int lane)
    {
        if (lane == pitchBendLane)
            return "Pitch bend";
        if (lane == programLane)
            return "Program change";
        for (const auto& c : commonControllers())
            if (c.lane == lane)
                return std::string (c.name) + " (CC " + std::to_string (lane) + ")";
        return "CC " + std::to_string (lane);
    }

    float controllerDefault (int lane) noexcept
    {
        switch (lane)
        {
            case pitchBendLane: return 0.5f;
            case 7:             return 100.0f / 127.0f;
            case 10:            return 64.0f / 127.0f;
            case 11:            return 1.0f;
            case 71:            return 64.0f / 127.0f;   // resonance and brightness: centre = as designed
            case 74:            return 64.0f / 127.0f;
            default:            return 0.0f;
        }
    }

    bool isSwitchController (int lane) noexcept
    {
        return lane >= 64 && lane <= 69;
    }

    float controlValueAt (const std::vector<ControlPoint>& points, double beat, float fallback) noexcept
    {
        const auto it = std::upper_bound (points.begin(), points.end(), beat,
                                          [] (double b, const ControlPoint& p) { return b < p.beat; });
        return it == points.begin() ? fallback : std::prev (it)->value;
    }

    void replaceControlRange (std::vector<ControlPoint>& points, double from, double to, const std::vector<ControlPoint>& with)
    {
        if (to < from)
            std::swap (from, to);
        points.erase (std::remove_if (points.begin(), points.end(),
                                      [from, to] (const ControlPoint& p) { return p.beat >= from && p.beat < to; }),
                      points.end());
        for (auto p : with)
        {
            p.beat = std::max (0.0, p.beat);
            p.value = std::clamp (p.value, 0.0f, 1.0f);
            points.push_back (p);
        }
        std::stable_sort (points.begin(), points.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
        // One point per position: the newest wins.
        for (size_t i = 1; i < points.size();)
        {
            if (std::abs (points[i].beat - points[i - 1].beat) < 1.0e-9)
                points.erase (points.begin() + static_cast<std::ptrdiff_t> (i - 1));
            else
                ++i;
        }
        if (points.size() > maxControlPoints)
            points.resize (maxControlPoints);
    }

    std::vector<ControlPoint> controlLine (double fromBeat, float fromValue, double toBeat, float toValue, double stepBeats)
    {
        std::vector<ControlPoint> out;
        stepBeats = std::max (1.0 / 64.0, stepBeats);
        if (toBeat < fromBeat)
        {
            std::swap (fromBeat, toBeat);
            std::swap (fromValue, toValue);
        }
        const auto span = toBeat - fromBeat;
        if (span < 1.0e-9)
        {
            out.push_back ({ std::max (0.0, fromBeat), std::clamp (toValue, 0.0f, 1.0f) });
            return out;
        }
        for (auto b = fromBeat; b < toBeat - 1.0e-9 && out.size() < maxControlPoints - 1; b += stepBeats)
        {
            const auto t = static_cast<float> ((b - fromBeat) / span);
            out.push_back ({ std::max (0.0, b), std::clamp (fromValue + (toValue - fromValue) * t, 0.0f, 1.0f) });
        }
        out.push_back ({ std::max (0.0, toBeat), std::clamp (toValue, 0.0f, 1.0f) });
        return out;
    }

    int simplifyControls (std::vector<ControlPoint>& points)
    {
        const auto before = points.size();
        for (size_t i = 1; i < points.size();)
        {
            if (std::abs (points[i].value - points[i - 1].value) < 0.5f / 16383.0f)
                points.erase (points.begin() + static_cast<std::ptrdiff_t> (i));
            else
                ++i;
        }
        return static_cast<int> (before - points.size());
    }

    void controlToMidi (int lane, float value, std::uint8_t& status, std::uint8_t& data1, std::uint8_t& data2) noexcept
    {
        value = std::clamp (value, 0.0f, 1.0f);
        if (lane == programLane)
        {
            status = 0xc0;
            data1 = static_cast<std::uint8_t> (std::lround (value * 127.0f));
            data2 = 0;
            return;
        }
        if (lane == pitchBendLane)
        {
            const auto v = static_cast<int> (std::lround (value * 16383.0f));
            status = 0xe0;
            data1 = static_cast<std::uint8_t> (v & 0x7f);
            data2 = static_cast<std::uint8_t> ((v >> 7) & 0x7f);
            return;
        }
        status = 0xb0;
        data1 = static_cast<std::uint8_t> (std::clamp (lane, 0, 127));
        data2 = static_cast<std::uint8_t> (std::lround (value * 127.0f));
    }

    bool midiToControl (std::uint8_t status, std::uint8_t data1, std::uint8_t data2, int& lane, float& value) noexcept
    {
        const auto type = status & 0xf0;
        if (type == 0xe0)
        {
            lane = pitchBendLane;
            value = static_cast<float> ((data2 & 0x7f) << 7 | (data1 & 0x7f)) / 16383.0f;
            return true;
        }
        if (type == 0xc0)
        {
            lane = programLane;
            value = static_cast<float> (data1 & 0x7f) / 127.0f;
            return true;
        }
        // CC 120 to 127 are channel mode messages (all notes off and so on), not controllers.
        if (type == 0xb0 && (data1 & 0x7f) < 120)
        {
            lane = data1 & 0x7f;
            value = static_cast<float> (data2 & 0x7f) / 127.0f;
            return true;
        }
        return false;
    }

    std::vector<ControlPoint>* controlLane (Project& song, Id patternId, Id instrumentId, int lane)
    {
        auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr || lane < 0 || lane > lastControlLane)
            return nullptr;
        return &pattern->controls[instrumentId][lane];
    }
}
