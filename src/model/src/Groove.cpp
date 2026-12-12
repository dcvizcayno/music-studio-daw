#include <ms/model/Groove.h>

#include <algorithm>
#include <cmath>

namespace ms::model::groove
{
    double stepDelayBeats (int step, double songSwing, double channelMix) noexcept
    {
        if (step < 0 || step % 2 == 0)
            return 0.0;
        const auto amount = std::clamp (songSwing, 0.0, 1.0) * std::clamp (channelMix, 0.0, 1.0);
        return amount * maxSwingSteps * beatsPerStep;
    }

    bool isValid (Meter m) noexcept
    {
        const auto d = m.denominator;
        return m.numerator >= 1 && m.numerator <= 32 && (d == 2 || d == 4 || d == 8 || d == 16);
    }

    bool hasOwnMeter (const Pattern& p) noexcept
    {
        return isValid ({ p.timeSigNumerator, p.timeSigDenominator });
    }

    Meter meterOf (const Project& song, const Pattern& p) noexcept
    {
        if (hasOwnMeter (p))
            return { p.timeSigNumerator, p.timeSigDenominator };
        const Meter songMeter { song.timeSigNumerator, song.timeSigDenominator };
        return isValid (songMeter) ? songMeter : Meter {};
    }

    int stepsPerBar (Meter m) noexcept
    {
        if (! isValid (m))
            return 16;
        return std::max (1, m.numerator * 16 / m.denominator);
    }

    int stepsPerGroup (Meter m) noexcept
    {
        if (! isValid (m))
            return 4;
        const auto stepsPerNote = 16 / m.denominator;   // one step per 1/16
        const bool compound = m.denominator >= 8 && m.numerator > 3 && m.numerator % 3 == 0;
        const auto group = compound ? stepsPerNote * 3 : stepsPerNote;
        return std::max (1, group);
    }

    double beatsPerBar (Meter m) noexcept
    {
        return isValid (m) ? m.numerator * 4.0 / m.denominator : 4.0;
    }

    bool setPatternMeter (Project& song, Id patternId, Meter m)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return false;
        const bool follow = m.numerator == 0 && m.denominator == 0;
        if (! follow && ! isValid (m))
            return false;
        if (p->timeSigNumerator == m.numerator && p->timeSigDenominator == m.denominator)
            return false;

        p->timeSigNumerator = m.numerator;
        p->timeSigDenominator = m.denominator;
        const auto bar = stepsPerBar (meterOf (song, *p));
        const auto bars = std::max (1, (p->lengthSteps + bar - 1) / bar);
        p->lengthSteps = std::clamp (bars * bar, 1, maxPatternSteps);
        song.changed();
        return true;
    }

    std::optional<double> TapTempo::tap (double seconds)
    {
        if (! taps.empty() && (seconds - taps.back() > resetAfterSeconds || seconds <= taps.back()))
            taps.clear();
        taps.push_back (seconds);
        while (taps.size() > maxTaps)
            taps.pop_front();
        return bpm();
    }

    std::optional<double> TapTempo::bpm() const
    {
        if (taps.size() < 2)
            return std::nullopt;
        const auto interval = (taps.back() - taps.front()) / static_cast<double> (taps.size() - 1);
        if (interval <= 0.0)
            return std::nullopt;
        const auto value = std::clamp (60.0 / interval, 20.0, 999.0);
        return std::round (value * 10.0) / 10.0;
    }
}
