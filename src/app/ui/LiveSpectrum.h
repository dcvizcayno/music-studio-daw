#pragma once

#include "../SetupSettings.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/Spectrum.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace ms::ui
{
    /** Whether live sound is passing a built-in effect, for editors that read its InsertTap (ADR-0208).
        Message thread only. poll() once per timer tick keeps the engine recording. */
    class InsertFeed
    {
    public:
        /** True when there is sound to read that the last poll had not seen. */
        bool poll (const dsp::Effect* fx, double nowMs)
        {
            if (fx == nullptr)
            {
                last = -1;
                live = false;
                return false;
            }
            auto from = std::max<std::int64_t> (0, last);
            fx->insertTap().read (from, 0, nullptr, nullptr, nullptr, nullptr);
            const bool moved = last >= 0 && from != last;
            last = from;
            if (moved)
                lastMovedMs = nowMs;
            // Audio blocks can be longer than a timer tick, so one tick without news is not silence.
            live = moved || (live && nowMs - lastMovedMs < 300.0);
            return moved;
        }

        [[nodiscard]] bool isLive() const noexcept { return live; }

    private:
        std::int64_t last = -1;
        double lastMovedMs = 0.0;
        bool live = false;
    };

    /** A live spectrum an editor draws behind its curve (ADR-0208): the sound into or out of one
        built-in effect. Rises fast and falls slowly, and sinks to nothing when the sound stops. */
    class LiveSpectrum
    {
    public:
        enum class Side { input, output };

        static constexpr int points = 240;
        static constexpr float floorDb = -90.0f, topDb = 0.0f;
        static constexpr double lowHz = 20.0, highHz = 20000.0;

        explicit LiveSpectrum (Side s = Side::output) : side (s) { shown.fill (floorDb); }

        /** Reads the newest sound. Call from the editor's timer; true when the picture changed. */
        bool update (const dsp::Effect* fx, double sampleRate)
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            fresh = feed.poll (fx, now) || fresh;
            const bool calm = ms::app::setup::reducedMotionEnabled();
            if (calm && now - lastStepMs < 250.0)
                return false;
            if (feed.isLive() && ! fresh)
                return false;   // the next block is still on its way: hold rather than flicker
            const auto seconds = static_cast<float> (std::clamp ((now - lastStepMs) * 0.001, 0.0, 0.25));
            lastStepMs = now;
            fresh = false;

            std::array<float, points> target;
            target.fill (floorDb);
            if (feed.isLive())
                measure (*fx, sampleRate, target);

            bool changed = false;
            const auto rise = calm ? 1.0f : 1.0f - std::exp (-seconds / 0.025f);
            const auto fall = calm ? 1000.0f : 48.0f * seconds;   // dB
            for (size_t i = 0; i < shown.size(); ++i)
            {
                const auto was = shown[i];
                shown[i] = target[i] > was ? was + (target[i] - was) * rise : std::max (target[i], was - fall);
                changed = changed || std::abs (shown[i] - was) > 0.05f;
            }
            return changed;
        }

        /** Whether there is anything above the floor to draw. */
        [[nodiscard]] bool isVisible() const noexcept
        {
            return std::any_of (shown.begin(), shown.end(), [] (float db) { return db > floorDb + 0.5f; });
        }

        [[nodiscard]] const std::array<float, points>& levels() const noexcept { return shown; }

        [[nodiscard]] float levelAt (double hz) const noexcept
        {
            const auto t = std::log (std::clamp (hz, lowHz, highHz) / lowHz) / std::log (highHz / lowHz);
            return shown[static_cast<size_t> (std::lround (t * (points - 1)))];
        }

        [[nodiscard]] static float yForDb (float db, juce::Rectangle<float> plot) noexcept
        {
            return juce::jmap (std::clamp (db, floorDb, topDb), floorDb, topDb, plot.getBottom(), plot.getY());
        }

        /** Draws it inside `plot`, floor at the bottom edge and 0 dBFS at the top. `xForHz` is the
            editor's own frequency axis, so the spectrum always lines up with its curve. `gainDb`, when
            given, shows the sound as it is after a filter with that response. */
        void paint (juce::Graphics& g, juce::Rectangle<float> plot, const std::function<float (double)>& xForHz,
                    juce::Colour colour, float lineWidth, bool filled = true,
                    const std::function<double (double)>& gainDb = {}) const
        {
            if (! isVisible())
                return;
            juce::Path line;
            float firstX = 0.0f, lastX = 0.0f;
            for (int i = 0; i < points; ++i)
            {
                const auto hz = dsp::spectrum::pointFrequency (i, points, lowHz, highHz);
                lastX = xForHz (hz);
                const auto y = yForDb (shown[static_cast<size_t> (i)] + (gainDb ? static_cast<float> (gainDb (hz)) : 0.0f), plot);
                if (i == 0)
                {
                    firstX = lastX;
                    line.startNewSubPath (lastX, y);
                }
                else
                    line.lineTo (lastX, y);
            }
            const juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (plot.getSmallestIntegerContainer());
            if (filled)
            {
                auto area = line;
                area.lineTo (lastX, plot.getBottom());
                area.lineTo (firstX, plot.getBottom());
                area.closeSubPath();
                g.setGradientFill ({ colour.withMultipliedAlpha (0.34f), 0.0f, plot.getY(),
                                     colour.withMultipliedAlpha (0.10f), 0.0f, plot.getBottom(), false });
                g.fillPath (area);
            }
            g.setColour (colour.withMultipliedAlpha (filled ? 0.55f : 0.85f));
            g.strokePath (line, juce::PathStrokeType (lineWidth, juce::PathStrokeType::curved));
        }

    private:
        void measure (const dsp::Effect& fx, double sampleRate, std::array<float, points>& target)
        {
            constexpr int n = dsp::spectrum::fftSize;
            left.resize (static_cast<size_t> (n));
            right.resize (static_cast<size_t> (n));
            if (side == Side::input)
                fx.insertTap().readLatest (n, left.data(), right.data(), nullptr, nullptr);
            else
                fx.insertTap().readLatest (n, nullptr, nullptr, left.data(), right.data());

            const auto loud = [] (float v) { return std::abs (v) > 1.0e-6f; };
            if (std::none_of (left.begin(), left.end(), loud) && std::none_of (right.begin(), right.end(), loud))
                return;

            // Power of the two sides, not of their sum: wide sound must not cancel out of the picture.
            auto db = dsp::spectrum::binLevels (left);
            const auto dbRight = dsp::spectrum::binLevels (right);
            for (size_t i = 0; i < db.size() && i < dbRight.size(); ++i)
                db[i] = 10.0f * std::log10 (0.5f * (std::pow (10.0f, db[i] * 0.1f) + std::pow (10.0f, dbRight[i] * 0.1f)) + 1.0e-12f);
            const auto rate = std::isfinite (sampleRate) && sampleRate > 100.0 ? sampleRate : 48000.0;
            const auto log = dsp::spectrum::logLevels (db, rate, points, lowHz, highHz);
            for (size_t i = 0; i < target.size() && i < log.size(); ++i)
                target[i] = std::clamp (log[i], floorDb, topDb);
        }

        Side side;
        InsertFeed feed;
        bool fresh = false;
        double lastStepMs = 0.0;
        std::array<float, points> shown;
        std::vector<float> left, right;
    };

    /** Calls back when a component starts or stops being on screen, also when that is because a parent
        was shown, hidden or put in a window, which Component::visibilityChanged does not report. */
    class ShowingWatcher final : private juce::ComponentMovementWatcher
    {
    public:
        ShowingWatcher (juce::Component& c, std::function<void()> changed)
            : juce::ComponentMovementWatcher (&c), onChange (std::move (changed)) {}

    private:
        void componentMovedOrResized (bool, bool) override {}
        void componentPeerChanged() override {}
        void componentVisibilityChanged() override { onChange(); }
        using juce::ComponentMovementWatcher::componentMovedOrResized;
        using juce::ComponentMovementWatcher::componentVisibilityChanged;

        std::function<void()> onChange;
    };
}
