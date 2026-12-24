#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <atomic>
#include <complex>
#include <memory>
#include <vector>

/** Mr ClarAir (ADR-0217): a two-band parallel high-frequency equalizer.

    Signal flow, 0 samples of latency, linear, no oversampling:

        x    = input * inputTrim
        out  = outputTrim * (x + decode (contour (encode (x)) + shine (encode (x))))

    Each band is a shelf minus one, so it only ever adds a difference to the untouched signal: with both bands at
    0 dB the output is the input, bit for bit. A shelf's corner moves as its gain changes. encode/decode are
    nothing (Stereo, Dual mono) or an orthonormal Mid-Side matrix, which the dry signal never passes through.

    Pure C++20, no allocation, locks or files. */
namespace ms::dsp::mrClarAir
{
    enum class Mode { stereo, dualMono, midSide };
    enum class Contour { broad, upper, out };            ///< from 800 Hz, from 3 kHz, off
    enum class Shine { crisp, bright, glass, breath };   ///< from 4.5 kHz, 8.5 kHz, 18.5 kHz (gentle), 12 kHz (steep)

    inline constexpr float contourMaxDb = 15.0f, contourCutMaxDb = 7.0f, shineMaxDb = 12.0f;

    struct Lane
    {
        Contour contour = Contour::upper;
        bool contourCut = false;
        float contourDb = 0.0f;       ///< 0 .. 15, the stored amount; Cut plays 7 at most
        bool shineIn = true;
        Shine shine = Shine::bright;
        float shineDb = 0.0f;         ///< 0 .. 12

        /** The gains that really run: signed, capped, and 0 for a band that is out. */
        [[nodiscard]] float playedContourDb() const noexcept;
        [[nodiscard]] float playedShineDb() const noexcept;
    };

    struct Settings
    {
        float inputDb = 0.0f, outputDb = 0.0f;
        Mode mode = Mode::stereo;
        std::array<Lane, 2> lanes {};   ///< Stereo uses the first for both sides
    };

    /** H(z) - 1 of a shelf: c0..c2 over 1 + a1 z^-1 + a2 z^-2. */
    struct Coefficients
    {
        double c0 = 0, c1 = 0, c2 = 0, a1 = 0, a2 = 0;
        [[nodiscard]] std::complex<double> at (double radiansPerSample) const noexcept;
    };
    [[nodiscard]] Coefficients contourShelf (Contour, double gainDb, double sampleRate) noexcept;
    [[nodiscard]] Coefficients shineShelf (Shine, double gainDb, double sampleRate) noexcept;

    /** What one lane does at `hz`, in dB, from the filters that run. Trims are not included. */
    struct Response { double contourDb = 0, shineDb = 0, sumDb = 0; };
    [[nodiscard]] Response responseAt (const Lane&, double hz, double sampleRate) noexcept;

    /** What the editor shows. */
    struct Telemetry
    {
        std::array<float, 2> inputPeakDb { -120.0f, -120.0f }, outputPeakDb { -120.0f, -120.0f };   ///< after each trim
        float vuDb = -120.0f;      ///< output, both sides averaged, about 300 ms; a sine reads its peak level in dBFS
        bool inputClipped = false, outputClipped = false;   ///< latched until resetClip()
    };

    class Engine
    {
    public:
        void prepare (double sampleRate) noexcept;
        void reset() noexcept;

        /** In place. right may be null for mono, which uses the first lane. */
        void process (float* left, float* right, int numSamples, const Settings&) noexcept;

        [[nodiscard]] static constexpr int latencySamples() noexcept { return 0; }
        [[nodiscard]] Telemetry telemetry() const noexcept;   ///< any thread
        void resetClip() noexcept;                            ///< any thread

    private:
        static constexpr int tick = 16;   ///< samples between coefficient updates, counted across blocks

        struct Shelf
        {
            Coefficients now, step;
            double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
            double run (double x) noexcept;
            void aim (const Coefficients&, bool jump) noexcept;
            void advance() noexcept;
        };
        /** One complete arrangement of shapes and mode. Two exist so a change can crossfade. */
        struct Path
        {
            Mode mode = Mode::stereo;
            std::array<Contour, 2> contour { Contour::upper, Contour::upper };
            std::array<Shine, 2> shine { Shine::bright, Shine::bright };
            std::array<Shelf, 2> contourShelf {}, shineShelf {};
            void run (double l, double r, bool stereo, double& dl, double& dr) noexcept;
        };
        struct Glide
        {
            double value = 0;
            bool towards (double target, double coef) noexcept;   ///< true while it moved
        };

        void aim (Path&, bool jump) noexcept;

        double rate = 48000.0, tickCoef = 1, trimCoef = 1, fadeStep = 1, vuCoef = 1, peakDecay = 1;
        std::array<Path, 2> paths {};
        int active = 0, tickLeft = 0;
        double fade = 1;            ///< 1 = only paths[active]
        bool primed = false, moving = false;
        std::array<Glide, 2> contourGain {}, shineGain {};
        double inGain = 1, outGain = 1, vu = 0;
        std::array<double, 2> inPeak {}, outPeak {};
        std::array<std::atomic<float>, 2> inDb { -120.0f, -120.0f }, outDb { -120.0f, -120.0f };
        std::atomic<float> vuShown { -120.0f };
        std::atomic<bool> inClip { false }, outClip { false };
    };

    // ---- The registered effect ------------------------------------------------------------------------

    inline constexpr int inputIndex = 0, outputIndex = 1, modeIndex = 2, laneStart = 3, laneSize = 6, paramCount = 15;
    /** Offsets inside a lane. */
    inline constexpr int contourShape = 0, contourCut = 1, contourAmount = 2, shineIn = 3, shineShape = 4, shineAmount = 5;
    [[nodiscard]] constexpr int laneParam (int lane, int offset) noexcept { return laneStart + lane * laneSize + offset; }

    [[nodiscard]] Settings settingsFrom (const std::array<float, paramCount>&) noexcept;
    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;   ///< any thread
    void resetClip (Effect&) noexcept;                                ///< any thread
}
