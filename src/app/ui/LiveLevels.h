#pragma once

#include "LiveSpectrum.h"

namespace ms::ui
{
    /** The level into and out of one built-in effect, and how loud its input was over the last seconds
        (ADR-0209). Meters read the peaks; time graphs (repeats, reverb tail) draw the trail, so the song
        is seen travelling through them. Message thread only. */
    class LiveLevels
    {
    public:
        static constexpr double binSeconds = 0.005;
        static constexpr int bins = 6000;   ///< 30 s, longer than the slowest repeats' ruler
        static constexpr float floorDb = -60.0f;

        LiveLevels() : trail (static_cast<size_t> (bins)) {}

        /** Call from the editor's timer. True when a meter, or the last `trailSeconds` of the trail, moved. */
        bool update (const dsp::Effect* fx, double sampleRate, double trailSeconds = 0.0)
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            fresh = feed.poll (fx, now) || fresh;
            seen = seen || feed.isLive();
            if (! seen)
            {
                lastStepMs = now;
                return false;
            }
            if (ms::app::setup::reducedMotionEnabled() && now - lastStepMs < 250.0)
                return false;
            if (feed.isLive() && ! fresh)
                return false;   // the next block is still on its way
            const auto seconds = std::max (0.0, (now - lastStepMs) * 0.001);
            lastStepMs = now;

            const auto before = peaks;
            const bool soundBefore = heardWithin (trailSeconds);
            const auto fall = static_cast<float> (std::pow (10.0, -fallDbPerSecond * seconds / 20.0));
            for (auto& p : peaks)
                p = p * fall < silence ? 0.0f : p * fall;

            if (fresh)
                readNew (*fx, sampleRate);
            else
            {
                // Bypassed or no engine: nothing arrives, but time still passes for what was heard.
                silentSeconds += seconds;
                for (int left = bins; silentSeconds >= binSeconds && left > 0; --left, silentSeconds -= binSeconds)
                    pushBin ({ 0.0f, 0.0f });
                silentSeconds = std::fmod (silentSeconds, binSeconds);
            }
            fresh = false;
            return peaks != before || soundBefore || heardWithin (trailSeconds);
        }

        /** True once sound could be read. Meters stay from then on, so the layout never jumps back. */
        [[nodiscard]] bool hasBeenLive() const noexcept { return seen; }
        [[nodiscard]] bool isLive() const noexcept { return feed.isLive(); }

        // Linear peaks that rise at once and fall 36 dB a second. Side 0 is left, 1 is right.
        [[nodiscard]] float inputPeak (int side) const noexcept { return peaks[side == 0 ? 0 : 1]; }
        [[nodiscard]] float outputPeak (int side) const noexcept { return peaks[side == 0 ? 2 : 3]; }

        /** The input's peak that many seconds ago; silent beyond what is kept. */
        [[nodiscard]] float inputAgo (double secondsAgo, int side) const noexcept
        {
            const auto back = static_cast<std::int64_t> (std::max (0.0, secondsAgo) / binSeconds);
            if (back >= bins)
                return 0.0f;
            const auto at = (static_cast<std::int64_t> (head) - 1 - back + bins) % bins;
            return trail[static_cast<size_t> (at)][side == 0 ? 0 : 1];
        }

        /** Whether any input was loud enough to see in the last `seconds`. */
        [[nodiscard]] bool heardWithin (double seconds) const noexcept
        {
            return static_cast<double> (quietBins) * binSeconds < seconds;
        }

        /** 0 at -60 dBFS, 1 at 0 dBFS. */
        [[nodiscard]] static float fraction (float linear) noexcept
        {
            return linear <= silence ? 0.0f : std::clamp (1.0f - 20.0f * std::log10 (linear) / floorDb, 0.0f, 1.0f);
        }

        /** Draws the trail across `width` pixels from (x, baseY). `heightAt` turns seconds ago into signed
            pixels from the base line; the width stands for `spanSeconds`, beginning `startSeconds` ago. */
        void paintTrail (juce::Graphics& g, float x, float width, float baseY, double spanSeconds,
                         const std::function<float (double)>& heightAt, juce::Colour colour, float lineWidth,
                         double startSeconds = 0.0) const
        {
            if (width < 2.0f || spanSeconds <= 0.0 || ! heardWithin (startSeconds + spanSeconds))
                return;
            const int steps = std::max (2, juce::roundToInt (width / 1.5f));
            const int probes = std::clamp (static_cast<int> (std::ceil (spanSeconds / steps / binSeconds)), 1, 24);
            juce::Path line;
            for (int i = 0; i <= steps; ++i)
            {
                // The tallest of what this step covers, so short hits do not flicker on long rulers.
                float h = 0.0f;
                for (int p = 0; p < probes; ++p)
                {
                    const auto now = heightAt (startSeconds + spanSeconds * (i + static_cast<double> (p) / probes) / steps);
                    if (std::abs (now) > std::abs (h))
                        h = now;
                }
                const juce::Point<float> at (x + width * static_cast<float> (i) / static_cast<float> (steps), baseY + h);
                if (i == 0) line.startNewSubPath (at); else line.lineTo (at);
            }
            auto area = line;
            area.lineTo (x + width, baseY);
            area.lineTo (x, baseY);
            area.closeSubPath();
            g.setColour (colour.withMultipliedAlpha (0.26f));
            g.fillPath (area);
            g.setColour (colour.withMultipliedAlpha (0.60f));
            g.strokePath (line, juce::PathStrokeType (lineWidth));
        }

    private:
        static constexpr double fallDbPerSecond = 36.0;
        static constexpr float silence = 0.001f;   // -60 dBFS

        void pushBin (std::array<float, 2> bin)
        {
            trail[static_cast<size_t> (head)] = bin;
            head = (head + 1) % bins;
            quietBins = std::max (bin[0], bin[1]) > silence ? 0 : std::min (quietBins + 1, bins);
        }

        void readNew (const dsp::Effect& fx, double sampleRate)
        {
            for (auto& lane : lanes)
                lane.resize (static_cast<size_t> (dsp::InsertTap::maxRead));
            const int n = fx.insertTap().read (from, dsp::InsertTap::maxRead, lanes[0].data(), lanes[1].data(), lanes[2].data(), lanes[3].data());
            const auto rate = std::isfinite (sampleRate) && sampleRate > 100.0 ? sampleRate : 48000.0;
            for (int i = 0; i < n; ++i)
            {
                for (size_t lane = 0; lane < lanes.size(); ++lane)
                {
                    const auto v = std::abs (lanes[lane][static_cast<size_t> (i)]);
                    if (! std::isfinite (v))
                        continue;
                    peaks[lane] = std::max (peaks[lane], v);
                    if (lane < 2)
                        openBin[lane] = std::max (openBin[lane], v);
                }
                openSeconds += 1.0 / rate;
                if (openSeconds >= binSeconds)
                {
                    openSeconds -= binSeconds;
                    pushBin (openBin);
                    openBin = {};
                }
            }
        }

        InsertFeed feed;
        bool fresh = false, seen = false;
        double lastStepMs = 0.0, openSeconds = 0.0, silentSeconds = 0.0;
        std::int64_t from = 0;
        std::array<float, 4> peaks {};           // in L/R, out L/R
        std::array<float, 2> openBin {};
        std::vector<std::array<float, 2>> trail;
        int head = 0, quietBins = bins;
        std::array<std::vector<float>, 4> lanes;
    };
}
