#include <ms/dsp/PluckedString.h>

#include <algorithm>
#include <cmath>

namespace ms::dsp::plucked
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;
        constexpr double twoPi = 6.28318530717958647692;
    }

    const std::array<PresetInfo, 5>& presets() noexcept
    {
        static const std::array<PresetInfo, 5> list {{
            { "steel", "Acoustic Steel",   { 0.20f, 0.26f, 0.75f, 0.0f, 0.16f, 0.42f } },
            { "nylon", "Nylon Classical",  { 0.34f, 0.44f, 0.65f, 0.0f, 0.18f, 0.48f } },
            { "muted", "Palm-Muted Funk",  { 0.15f, 0.62f, 0.85f, 0.0f, 0.035f, 0.25f } },
            { "bass",  "Warm Finger Bass", { 0.38f, 0.52f, 0.70f, 0.0f, 0.12f, 0.30f } },
            { "harp",  "Concert Harp",     { 0.44f, 0.16f, 0.60f, 0.0f, 0.55f, 0.38f } }
        }};
        return list;
    }

    Params presetParams (std::string_view id) noexcept
    {
        for (const auto& p : presets())
            if (id == p.id)
                return p.params;
        return presets()[0].params;
    }

    void PluckedStringSynth::BodyFilter::setBandpass (double fc, double q, double sr) noexcept
    {
        const double w0 = twoPi * std::clamp (fc, 40.0, sr * 0.42) / sr;
        const double c = std::cos (w0);
        const double s = std::sin (w0);
        const double alpha = s / (2.0 * std::max (0.5, q));
        const double a0 = 1.0 + alpha;
        b0 = alpha / a0;
        b1 = 0.0;
        b2 = -alpha / a0;
        a1 = (-2.0 * c) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void PluckedStringSynth::Voice::clear() noexcept
    {
        delayLine.fill (0.0f);
        writePos = 0;
        apPrevIn = apPrevOut = 0.0f;
        lpPrev = 0.0f;
        dcPrevIn = dcPrevOut = 0.0f;
        active = false;
        held = false;
        releasing = false;
        panicMuting = false;
        midiKey = -1;
        envGain = 1.0f;
        stealFade = 1.0f;
        energyEst = 0.0f;
        quietSamples = 0;
    }

    PluckedStringSynth::PluckedStringSynth()
    {
        prepare (48000.0);
    }

    void PluckedStringSynth::prepare (double sr)
    {
        sampleRate = sr > 0.0 ? sr : 48000.0;
        bodyAirL.setBandpass (112.0, 4.5, sampleRate);
        bodyAirR.setBandpass (116.0, 4.5, sampleRate);
        bodyTopL.setBandpass (228.0, 3.8, sampleRate);
        bodyTopR.setBandpass (234.0, 3.8, sampleRate);
        reset();
    }

    void PluckedStringSynth::reset() noexcept
    {
        for (auto& v : voices)
            v.clear();
        bodyAirL.reset();
        bodyAirR.reset();
        bodyTopL.reset();
        bodyTopR.reset();
        sustainDown = false;
        pitchBendSt = 0.0f;
        panicFade = 1.0f;
        panicActive = false;
        voiceAgeCounter = 0;
        rng = 0x51a7c3d9u;
    }

    void PluckedStringSynth::setParams (const Params& p) noexcept
    {
        pExcitation.store (std::clamp (p.excitationPosition, 0.05f, 0.50f), std::memory_order_relaxed);
        pDamping.store (std::clamp (p.damping, 0.0f, 1.0f), std::memory_order_relaxed);
        pVelocity.store (std::clamp (p.velocityResponse, 0.0f, 1.0f), std::memory_order_relaxed);
        pTuning.store (std::clamp (p.tuningCents, -100.0f, 100.0f), std::memory_order_relaxed);
        pRelease.store (std::clamp (p.release, 0.015f, 2.0f), std::memory_order_relaxed);
        pBody.store (std::clamp (p.bodyResonance, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    Params PluckedStringSynth::currentParams() const noexcept
    {
        return {
            pExcitation.load (std::memory_order_relaxed),
            pDamping.load (std::memory_order_relaxed),
            pVelocity.load (std::memory_order_relaxed),
            pTuning.load (std::memory_order_relaxed),
            pRelease.load (std::memory_order_relaxed),
            pBody.load (std::memory_order_relaxed)
        };
    }

    float PluckedStringSynth::nextNoise() noexcept
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float> (static_cast<std::int32_t> (rng)) * (1.0f / 2147483648.0f);
    }

    void PluckedStringSynth::updateVoicePitch (Voice& v, const Params& p) noexcept
    {
        const double semi = static_cast<double> (v.midiKey - 69)
                          + static_cast<double> (pitchBendSt)
                          + static_cast<double> (p.tuningCents) / 100.0;
        const double freq = std::clamp (440.0 * std::pow (2.0, semi / 12.0), 26.0, sampleRate * 0.22);
        const double period = sampleRate / freq;
        const double w = twoPi * freq / sampleRate;

        // Two-point loop lowpass H_lp(z) = (1 - a) + a * z^-1, where a in [0.06, 0.48].
        // Higher damping => larger a (darker high-frequency decay).
        const double a = std::clamp (0.08 + 0.40 * static_cast<double> (p.damping), 0.05, 0.48);
        v.lpAlpha = static_cast<float> (a);

        // Exact phase delay of H_lp at fundamental frequency w (in samples).
        const double lpDelay = std::atan2 (a * std::sin (w), (1.0 - a) + a * std::cos (w)) / std::max (1.0e-9, w);

        // Split remaining delay into integer delay + 1st-order Thiran allpass fractional delay in [0.25, 1.25).
        const double rem = std::clamp (period - lpDelay, 4.0, static_cast<double> (Voice::maxDelay - 8));
        int intDelay = static_cast<int> (std::floor (rem - 0.25));
        intDelay = std::clamp (intDelay, 2, Voice::maxDelay - 8);
        const double frac = std::clamp (rem - static_cast<double> (intDelay), 0.10, 1.35);

        // Frequency-exact 1st-order allpass coefficient: matches phase delay `frac` at frequency w!
        const double num = std::sin (0.5 * w * (1.0 - frac));
        const double den = std::sin (0.5 * w * (1.0 + frac));
        double eta = (std::fabs (den) > 1.0e-9) ? (num / den) : ((1.0 - frac) / (1.0 + frac));
        eta = std::clamp (eta, -0.82, 0.82);

        v.delayInt = intDelay;
        if (v.writePos >= v.delayInt)
            v.writePos = 0;
        v.apEta = static_cast<float> (eta);

        // Natural frequency-dependent T60 sustain (low strings sustain longer than high strings).
        // Base T60: 6.5 s (open) down to 0.45 s (heavily damped), scaled smoothly by pitch.
        const double pitchScale = std::pow (220.0 / std::max (40.0, freq), 0.35);
        const double t60 = std::clamp ((6.5 * std::pow (0.07, static_cast<double> (p.damping))) * pitchScale, 0.18, 9.0);
        // Compensate for H_lp's exact magnitude at fundamental w so damping controls T60 predictably.
        const double lpMag = std::hypot ((1.0 - a) + a * std::cos (w), -a * std::sin (w));
        const double desiredCycleGain = std::pow (10.0, -3.0 * period / (t60 * sampleRate));
        const double loopG = std::clamp (desiredCycleGain / std::max (0.25, lpMag), 0.80, 0.9994);
        v.loopGain = static_cast<float> (loopG);
    }

    void PluckedStringSynth::noteOn (int midiKey, float velocity) noexcept
    {
        panicActive = false;
        panicFade = 1.0f;
        const int key = std::clamp (midiKey, 21, 108);
        const float vel = std::clamp (velocity, 0.02f, 1.0f);
        const auto p = currentParams();

        // Voice allocation: free voice -> quietest releasing voice -> oldest active voice (stable stealing).
        Voice* target = nullptr;
        for (auto& v : voices)
            if (! v.active) { target = &v; break; }

        if (target == nullptr)
        {
            for (auto& v : voices)
                if (v.releasing && (target == nullptr || v.energyEst < target->energyEst))
                    target = &v;
        }
        if (target == nullptr)
        {
            target = &voices[0];
            for (auto& v : voices)
                if (v.age < target->age)
                    target = &v;
        }

        // If re-striking the exact same key, smoothly fade out any previous ringing instance of that key.
        for (auto& v : voices)
            if (&v != target && v.active && v.midiKey == key && ! v.panicMuting)
            {
                v.releasing = true;
                v.held = false;
                v.releaseCoef = static_cast<float> (std::exp (-1.0 / (0.012 * sampleRate)));
            }

        auto& v = *target;
        v.clear();
        v.active = true;
        v.midiKey = key;
        v.age = ++voiceAgeCounter;
        updateVoicePitch (v, p);

        // Velocity scales both amplitude and excitation lowpass cutoff (soft = warm, hard = crisp).
        const float velAmp = (1.0f - p.velocityResponse) * 0.65f + p.velocityResponse * (0.22f + 0.78f * vel);
        const float exciteBright = std::clamp (0.14f + 0.80f * ((1.0f - p.velocityResponse) * 0.55f + p.velocityResponse * vel), 0.10f, 0.96f);

        // Build physical plucked-string excitation directly into delayLine (zero heap allocs!):
        // blends a genuine bridge-to-neck triangular pluck displacement (rich fundamental + natural
        // pluck-position harmonic notches) with a velocity-shaped filtered pick-noise transient.
        const int len = std::clamp (v.delayInt, 4, Voice::maxDelay - 4);
        std::array<float, Voice::maxDelay> raw {};
        float filt = 0.0f;
        const double pickPos = std::clamp (static_cast<double> (p.excitationPosition), 0.05, 0.50);
        const float noiseBlend = 0.20f + 0.50f * exciteBright;   // soft pluck = warmer triangle; hard = brighter pick attack
        double mean = 0.0;
        for (int i = 0; i < len; ++i)
        {
            const double u = static_cast<double> (i) / static_cast<double> (len);
            // Physical triangle wave with apex at pickPos (normalized to [-1, +1] before DC removal)
            const double tri = (u < pickPos) ? (u / pickPos) : ((1.0 - u) / (1.0 - pickPos));
            const float n = nextNoise();
            filt += exciteBright * (n - filt);
            raw[static_cast<size_t> (i)] = static_cast<float> ((2.0 * tri - 1.0) * (1.0 - 0.35 * noiseBlend)) + filt * noiseBlend;
            mean += static_cast<double> (raw[static_cast<size_t> (i)]);
        }
        mean /= static_cast<double> (len);
        for (int i = 0; i < len; ++i)
            raw[static_cast<size_t> (i)] -= static_cast<float> (mean);

        // Comb-filter by pluck excitation position (bridge 0.05..neck 0.50) to reinforce string node nulls.
        const int combDelay = std::clamp (static_cast<int> (std::lround (pickPos * static_cast<double> (len))), 1, std::max (1, len - 1));
        double rmsAcc = 0.0;
        for (int i = 0; i < len; ++i)
        {
            const float comb = raw[static_cast<size_t> (i)] - 0.55f * (i >= combDelay ? raw[static_cast<size_t> (i - combDelay)] : 0.0f);
            v.delayLine[static_cast<size_t> (i)] = comb;
            rmsAcc += static_cast<double> (comb) * static_cast<double> (comb);
        }
        const float rms = static_cast<float> (std::sqrt (rmsAcc / static_cast<double> (len)));
        const float norm = (rms > 1.0e-5f) ? (0.42f * velAmp / rms) : 0.0f;
        for (int i = 0; i < len; ++i)
            v.delayLine[static_cast<size_t> (i)] *= norm;

        v.writePos = 0;
        v.envGain = 1.0f;
        v.releaseCoef = static_cast<float> (std::exp (-1.0 / (std::max (0.015, static_cast<double> (p.release)) * sampleRate)));
        v.energyEst = velAmp;

        // Natural subtle acoustic stereo spread across pitch range (low strings slightly left, high slightly right).
        const float pan = std::clamp (0.5f + static_cast<float> (key - 60) * 0.008f, 0.25f, 0.75f);
        const float angle = pan * static_cast<float> (pi * 0.5);
        v.panL = std::cos (angle);
        v.panR = std::sin (angle);
    }

    void PluckedStringSynth::noteOff (int midiKey) noexcept
    {
        const int key = std::clamp (midiKey, 21, 108);
        const auto p = currentParams();
        const float relCoef = static_cast<float> (std::exp (-1.0 / (std::max (0.015, static_cast<double> (p.release)) * sampleRate)));
        for (auto& v : voices)
        {
            if (v.active && v.midiKey == key && ! v.releasing)
            {
                if (sustainDown)
                    v.held = true;
                else
                {
                    v.releasing = true;
                    v.releaseCoef = relCoef;
                }
            }
        }
    }

    void PluckedStringSynth::setSustainPedal (bool down) noexcept
    {
        sustainDown = down;
        if (! down)
        {
            const auto p = currentParams();
            const float relCoef = static_cast<float> (std::exp (-1.0 / (std::max (0.015, static_cast<double> (p.release)) * sampleRate)));
            for (auto& v : voices)
            {
                if (v.active && v.held)
                {
                    v.held = false;
                    v.releasing = true;
                    v.releaseCoef = relCoef;
                }
            }
        }
    }

    void PluckedStringSynth::setPitchBendSemitones (float semitones) noexcept
    {
        pitchBendSt = std::clamp (semitones, -12.0f, 12.0f);
        const auto p = currentParams();
        for (auto& v : voices)
            if (v.active)
                updateVoicePitch (v, p);
    }

    void PluckedStringSynth::allNotesOff() noexcept
    {
        sustainDown = false;
        const auto p = currentParams();
        const float relCoef = static_cast<float> (std::exp (-1.0 / (std::max (0.015, static_cast<double> (p.release)) * sampleRate)));
        for (auto& v : voices)
        {
            if (v.active)
            {
                v.held = false;
                v.releasing = true;
                v.releaseCoef = relCoef;
            }
        }
    }

    void PluckedStringSynth::allSoundOff() noexcept
    {
        sustainDown = false;
        panicActive = true;
        const float panicCoef = static_cast<float> (std::exp (-1.0 / (0.002 * sampleRate)));   // ~2 ms click-free mute
        for (auto& v : voices)
        {
            if (v.active)
            {
                v.held = false;
                v.releasing = true;
                v.panicMuting = true;
                v.releaseCoef = panicCoef;
            }
        }
    }

    int PluckedStringSynth::activeVoiceCount() const noexcept
    {
        int n = 0;
        for (const auto& v : voices)
            if (v.active) ++n;
        return n;
    }

    void PluckedStringSynth::render (float* left, float* right, int numSamples) noexcept
    {
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;

        const auto p = currentParams();
        const float bodyMix = p.bodyResonance * 0.45f;
        const float dcR = 0.996f;

        // Refresh voice damping/tuning smoothly at block start if changed live.
        for (auto& v : voices)
            if (v.active)
                updateVoicePitch (v, p);

        for (int i = 0; i < numSamples; ++i)
        {
            float sumL = 0.0f;
            float sumR = 0.0f;

            for (auto& v : voices)
            {
                if (! v.active)
                    continue;

                const int idx = v.writePos;
                const float delayed = v.delayLine[static_cast<size_t> (idx)];

                // Two-point lowpass loop filter
                const float lp = (1.0f - v.lpAlpha) * delayed + v.lpAlpha * v.lpPrev;
                v.lpPrev = delayed;

                // Exact 1st-order Thiran allpass fractional delay
                const float apOut = v.apEta * lp + v.apPrevIn - v.apEta * v.apPrevOut;
                v.apPrevIn = lp;
                v.apPrevOut = apOut;

                // Loop feedback gain (additional gentle damping when note is releasing)
                float fb = apOut * v.loopGain;
                if (v.releasing)
                    v.envGain *= v.releaseCoef;
                if (! std::isfinite (fb))
                    fb = 0.0f;

                v.delayLine[static_cast<size_t> (idx)] = fb;
                if (++v.writePos >= v.delayInt)
                    v.writePos = 0;

                // DC blocker + output envelope
                const float dcOut = fb - v.dcPrevIn + dcR * v.dcPrevOut;
                v.dcPrevIn = fb;
                v.dcPrevOut = dcOut;

                const float sig = dcOut * v.envGain;
                v.energyEst = v.energyEst * 0.995f + std::fabs (sig) * 0.005f;
                sumL += sig * v.panL;
                sumR += sig * v.panR;

                if (std::fabs (sig) < 1.0e-5f && v.energyEst < 1.0e-5f)
                {
                    if (++v.quietSamples > (v.panicMuting ? 32 : 512))
                        v.clear();
                }
                else
                {
                    v.quietSamples = 0;
                }
            }

            // Subtle stereo acoustic guitar body resonance (air mode + top-plate mode)
            if (bodyMix > 0.001f)
            {
                const float resL = bodyAirL.process (sumL) + 0.7f * bodyTopL.process (sumL);
                const float resR = bodyAirR.process (sumR) + 0.7f * bodyTopR.process (sumR);
                sumL += resL * bodyMix;
                sumR += resR * bodyMix;
            }

            if (panicActive)
            {
                panicFade = std::max (0.0f, panicFade - 1.0f / std::max (1.0f, static_cast<float> (0.006 * sampleRate)));
                sumL *= panicFade;
                sumR *= panicFade;
                if (panicFade <= 0.0f)
                {
                    bodyAirL.reset();
                    bodyAirR.reset();
                    bodyTopL.reset();
                    bodyTopR.reset();
                    for (auto& v : voices)
                        if (v.panicMuting)
                            v.clear();
                    panicActive = false;
                }
            }

            left[i]  += std::isfinite (sumL) ? sumL : 0.0f;
            right[i] += std::isfinite (sumR) ? sumR : 0.0f;
        }
    }
}
