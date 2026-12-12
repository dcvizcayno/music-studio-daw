#pragma once

#include <array>
#include <vector>

namespace ms::dsp
{
    /** A mixer channel's own controls after its effect slots (ADR-0069): a 3-band EQ, polarity,
        stereo separation, swapped sides and a delay line used for track delay and plugin delay
        compensation. Pure C++, real-time safe after prepare() or allocate(). */

    struct ChannelEqSettings
    {
        float lowFreq = 100.0f, lowGain = 0.0f;
        float midFreq = 1000.0f, midGain = 0.0f, midWidth = 1.0f;
        float highFreq = 8000.0f, highGain = 0.0f;

        [[nodiscard]] bool active() const noexcept { return lowGain != 0.0f || midGain != 0.0f || highGain != 0.0f; }
        bool operator== (const ChannelEqSettings&) const = default;
    };

    /** Low shelf, bell and high shelf in series (RBJ cookbook biquads). */
    class ChannelEq
    {
    public:
        ChannelEq();
        ~ChannelEq();
        ChannelEq (ChannelEq&&) noexcept;
        ChannelEq& operator= (ChannelEq&&) noexcept;

        void prepare (double sampleRate) noexcept;
        void reset() noexcept;
        /** Takes new settings; coefficients are recomputed only when they changed. */
        void set (const ChannelEqSettings&) noexcept;
        /** In-place stereo. Does nothing while every gain is 0 dB. */
        void process (float* left, float* right, int numSamples) noexcept;

        /** The EQ's gain at a frequency, in dB, for drawing its curve. */
        [[nodiscard]] static double responseDb (const ChannelEqSettings&, double sampleRate, double frequency) noexcept;

    private:
        struct State;
        State* state = nullptr;
    };

    /** Polarity, stereo separation (-1 widest, 0 unchanged, +1 mono) and swapped sides, in place. */
    void applyStereoTools (float* left, float* right, int numSamples, bool invertPolarity, float separation, bool swapSides) noexcept;

    /** Whole-sample stereo delay line. allocate() off the audio thread; process() is wait-free. */
    class StereoDelay
    {
    public:
        void allocate (int maxDelaySamples);
        void clear() noexcept;
        [[nodiscard]] int capacity() const noexcept { return size > 0 ? size - 1 : 0; }
        /** Delays the block by `delay` samples (clamped to the capacity; 0 passes it through). */
        void process (float* left, float* right, int numSamples, int delay) noexcept;

    private:
        std::vector<float> bufL, bufR;
        int size = 0, write = 0, lastDelay = 0;
    };
}
