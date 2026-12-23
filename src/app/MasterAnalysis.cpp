#include "MasterAnalysis.h"
#include "Export.h"

#include <ms/dsp/Loudness.h>

#include <algorithm>
#include <cmath>

namespace ms::app::mastering
{
    namespace
    {
        constexpr double renderRate = 48000.0;
        constexpr double maxSeconds = 600.0;
        constexpr double tailSeconds = 2.0;

        float toDb (double energy) noexcept
        {
            return energy > 1.0e-12 ? static_cast<float> (10.0 * std::log10 (energy)) : -120.0f;
        }

        /** Energy of the mono sum between two frequencies (two 2nd-order sections each side). */
        double bandEnergy (const juce::AudioBuffer<float>& audio, double sr, double lowHz, double highHz)
        {
            juce::IIRFilter hp1, hp2, lp1, lp2;
            const auto nyquist = sr * 0.5;
            const bool useLow = lowHz > 0.0, useHigh = highHz < nyquist * 0.95;
            if (useLow)
            {
                hp1.setCoefficients (juce::IIRCoefficients::makeHighPass (sr, lowHz));
                hp2.setCoefficients (juce::IIRCoefficients::makeHighPass (sr, lowHz));
            }
            if (useHigh)
            {
                lp1.setCoefficients (juce::IIRCoefficients::makeLowPass (sr, highHz));
                lp2.setCoefficients (juce::IIRCoefficients::makeLowPass (sr, highHz));
            }
            const auto n = audio.getNumSamples();
            const auto* l = audio.getReadPointer (0);
            const auto* r = audio.getReadPointer (std::min (1, audio.getNumChannels() - 1));
            double sum = 0.0;
            for (int i = 0; i < n; ++i)
            {
                auto x = 0.5f * (l[i] + r[i]);
                if (useLow)
                    x = hp2.processSingleSampleRaw (hp1.processSingleSampleRaw (x));
                if (useHigh)
                    x = lp2.processSingleSampleRaw (lp1.processSingleSampleRaw (x));
                sum += static_cast<double> (x) * x;
            }
            return sum;
        }

        bool render (const model::Project& song, juce::AudioBuffer<float>& out, const std::atomic<bool>* cancel,
                     const std::function<void (float)>& progress, float from, float span)
        {
            const auto toBeat = song.contentEndBeat();
            const auto seconds = song.secondsBetween (0.0, toBeat) + tailSeconds;
            const auto total = static_cast<int> (std::ceil (seconds * renderRate));
            out.setSize (2, std::max (1, total));
            out.clear();
            int written = 0;
            // renderSong reports "stopped" when the sink ends it, which is also how a full render ends.
            (void) renderSong (song, 0.0, toBeat, tailSeconds, renderRate, [&] (juce::AudioBuffer<float>& b, int n)
            {
                const auto take = std::min (n, total - written);
                for (int ch = 0; ch < 2 && take > 0; ++ch)
                    out.copyFrom (ch, written, b, std::min (ch, b.getNumChannels() - 1), 0, take);
                written += std::max (0, take);
                if (progress)
                    progress (from + span * static_cast<float> (written) / static_cast<float> (total));
                return ! (cancel != nullptr && cancel->load()) && written < total;
            });
            return ! (cancel != nullptr && cancel->load());
        }

        juce::String cannotMeasure (const model::Project& song)
        {
            const auto toBeat = song.contentEndBeat();
            if (toBeat <= 0.0)
                return "The song has nothing to measure yet.";
            if (song.secondsBetween (0.0, toBeat) > maxSeconds)
                return "The song is longer than 10 minutes, which the Master tab does not measure.";
            return {};
        }

        constexpr const char* stopped = "Measuring was stopped.";
        constexpr const char* silent = "The song is silent through the master. Unmute something, or check the master's output.";

        /** The same song without the master's effects: the headroom the master chain gets. */
        bool measureHeadroom (model::Project dry, juce::AudioBuffer<float>& audio, model::mastering::Measure& out,
                              const std::atomic<bool>* cancel, const std::function<void (float)>& progress, float from, float span)
        {
            if (! dry.mixer.empty())
                dry.mixer.front().effectsOn = false;
            if (! render (dry, audio, cancel, progress, from, span))
                return false;
            float peak = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                peak = std::max (peak, audio.getMagnitude (ch, 0, audio.getNumSamples()));
            out.preMasterPeakDbfs = juce::Decibels::gainToDecibels (peak, -120.0f);
            return true;
        }

        float integratedOf (const juce::AudioBuffer<float>& audio)
        {
            dsp::LoudnessMeter meter;
            meter.prepare (renderRate);
            for (int i = 0; i < audio.getNumSamples(); i += 512)
                meter.process (audio.getReadPointer (0, i), audio.getReadPointer (1, i), std::min (512, audio.getNumSamples() - i));
            return meter.reading().integrated;
        }
    }

    model::mastering::Measure measureAudio (const juce::AudioBuffer<float>& audio, double sr)
    {
        model::mastering::Measure m;
        const auto n = audio.getNumSamples();
        if (n <= 0 || sr <= 0.0 || audio.getNumChannels() == 0)
            return m;
        m.valid = true;
        m.seconds = n / sr;
        const auto* l = audio.getReadPointer (0);
        const auto* r = audio.getReadPointer (std::min (1, audio.getNumChannels() - 1));

        // Loudness, true peak, range and the short-term curve (one reading a second).
        dsp::LoudnessMeter meter;
        meter.prepare (sr);
        const auto second = static_cast<int> (sr);
        for (int pos = 0; pos < n; pos += second)
        {
            const auto len = std::min (second, n - pos);
            for (int i = 0; i < len; i += 512)
                meter.process (l + pos + i, r + pos + i, std::min (512, len - i));
            if (len == second)
                m.shortTerm.push_back (meter.reading().shortTerm);
        }
        const auto reading = meter.reading();
        m.integratedLufs = reading.integrated;
        m.truePeakDbtp = reading.truePeakDb;
        m.loudnessRange = reading.range;

        // Sample peak, stereo and mono energy.
        float peak = 0.0f;
        double ll = 0.0, rr = 0.0, mid = 0.0;
        for (int i = 0; i < n; ++i)
        {
            peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            ll += static_cast<double> (l[i]) * l[i];
            rr += static_cast<double> (r[i]) * r[i];
            const auto mono = 0.5 * (static_cast<double> (l[i]) + r[i]);
            mid += mono * mono;
        }
        m.samplePeakDbfs = juce::Decibels::gainToDecibels (peak, -120.0f);
        m.monoLossDb = std::max (0.0f, toDb ((ll + rr) * 0.5) - toDb (mid));

        // Below 120 Hz: how much of the energy is mid rather than side.
        {
            juce::IIRFilter fl1, fl2, fr1, fr2;
            for (auto* f : { &fl1, &fl2, &fr1, &fr2 })
                f->setCoefficients (juce::IIRCoefficients::makeLowPass (sr, 120.0));
            double lowMid = 0.0, lowSide = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const auto a = fl2.processSingleSampleRaw (fl1.processSingleSampleRaw (l[i]));
                const auto b = fr2.processSingleSampleRaw (fr1.processSingleSampleRaw (r[i]));
                const auto mm = 0.5 * (static_cast<double> (a) + b), ss = 0.5 * (static_cast<double> (a) - b);
                lowMid += mm * mm;
                lowSide += ss * ss;
            }
            m.lowMonoShare = lowMid + lowSide > 1.0e-12 ? static_cast<float> (lowMid / (lowMid + lowSide)) : 1.0f;
        }

        // The last 50 ms.
        {
            const auto len = std::min (n, static_cast<int> (0.05 * sr));
            double e = 0.0;
            for (int i = n - len; i < n; ++i)
                e += 0.5 * (static_cast<double> (l[i]) * l[i] + static_cast<double> (r[i]) * r[i]);
            m.endLevelDbfs = toDb (e / std::max (1, len));
        }

        // Seven bands relative to the whole mono sum.
        const auto whole = bandEnergy (audio, sr, 0.0, sr);
        const auto& edges = model::mastering::bands();
        for (size_t b = 0; b < edges.size(); ++b)
        {
            const auto e = bandEnergy (audio, sr, edges[b].lowHz, std::min (edges[b].highHz, sr * 0.45));
            m.bandDb[b] = whole > 1.0e-12 ? std::max (-60.0f, toDb (e / whole)) : -60.0f;
        }
        return m;
    }

    juce::String measureSong (const model::Project& song, model::mastering::Measure& out,
                              const std::atomic<bool>* cancel, const std::function<void (float)>& progress)
    {
        out = {};
        if (const auto error = cannotMeasure (song); error.isNotEmpty())
            return error;

        juce::AudioBuffer<float> audio;
        if (! render (song, audio, cancel, progress, 0.0f, 0.6f))
            return stopped;
        out = measureAudio (audio, renderRate);
        if (out.samplePeakDbfs <= -100.0f)
        {
            out = {};
            return silent;
        }
        if (! measureHeadroom (song, audio, out, cancel, progress, 0.6f, 0.4f))
            return stopped;
        if (progress)
            progress (1.0f);
        return {};
    }

    juce::String matchSong (model::Project& song, float targetLufs, float ceilingDbtp, Match& match, model::mastering::Measure& out,
                            const std::atomic<bool>* cancel, const std::function<void (float)>& progress)
    {
        namespace mm = model::mastering;
        constexpr int maxPasses = 6;
        constexpr float closeEnough = 0.1f;
        out = {};
        match = {};
        if (const auto error = cannotMeasure (song); error.isNotEmpty())
            return error;
        std::string why;
        song.clearListeners();   // a copy of an open song: its edits here must not reach the app
        match.gainDb = match.startGainDb = mm::masterGainDb (song);
        if (! mm::prepareLimiter (song, ceilingDbtp, why) || ! mm::setMasterGainDb (song, match.gainDb, why))
            return juce::String::fromUTF8 (why.c_str());

        // The number of passes is not known ahead, so each one takes a share of what is left.
        float done = 0.0f;
        juce::AudioBuffer<float> audio, best;
        float gain = match.gainDb, bestLufs = -70.0f, lastGain = 0.0f, lastLufs = 0.0f;
        for (int pass = 0; pass < maxPasses; ++pass)
        {
            (void) mm::setMasterGainDb (song, gain, why);
            const auto share = (0.9f - done) * 0.45f;
            if (! render (song, audio, cancel, progress, done, share))
                return stopped;
            done += share;
            const auto lufs = integratedOf (audio);
            if (lufs <= -69.0f)
                return silent;
            match.passes = pass + 1;
            if (pass == 0)
                match.startLufs = lufs;
            if (pass == 0 || std::abs (lufs - targetLufs) < std::abs (bestLufs - targetLufs))
            {
                bestLufs = lufs;
                match.gainDb = gain;
                std::swap (best, audio);
            }
            if (std::abs (lufs - targetLufs) <= closeEnough)
                break;
            // How much loudness a decibel of gain gave last time: 1 without limiting, less with it.
            const auto slope = pass == 0 || std::abs (gain - lastGain) < 0.01f
                                   ? 1.0f : std::clamp ((lufs - lastLufs) / (gain - lastGain), 0.15f, 1.0f);
            lastGain = gain;
            lastLufs = lufs;
            const auto next = std::clamp (gain + (targetLufs - lufs) / slope, mm::minMasterGainDb, mm::maxMasterGainDb);
            if (std::abs (next - gain) < 0.01f)
                break;   // at the end of the range
            gain = next;
        }

        (void) mm::setMasterGainDb (song, match.gainDb, why);
        out = measureAudio (best, renderRate);
        match.lostToLimiting = std::max (0.0f, (match.gainDb - match.startGainDb) - (bestLufs - match.startLufs));
        if (! measureHeadroom (song, audio, out, cancel, progress, done, 1.0f - done))
        {
            out = {};
            return stopped;
        }
        return {};
    }

    juce::String measureFile (const juce::File& file, model::mastering::Measure& out,
                              juce::AudioBuffer<float>& audio, double& sampleRate)
    {
        out = {};
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return "Cannot read " + file.getFileName() + " as audio.";
        const auto frames = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples,
                                                                     static_cast<juce::int64> (maxSeconds * reader->sampleRate)));
        audio.setSize (2, frames);
        audio.clear();
        if (! reader->read (&audio, 0, frames, 0, true, true))
            return "Cannot read " + file.getFileName() + ".";
        if (reader->numChannels == 1)
            audio.copyFrom (1, 0, audio, 0, 0, frames);
        sampleRate = reader->sampleRate;
        out = measureAudio (audio, sampleRate);
        return {};
    }
}
