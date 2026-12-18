#include "VocalRiderOffline.h"
#include "Export.h"

#include <algorithm>
#include <cmath>

namespace ms::app::vocalRiderOffline
{
    namespace
    {
        bool renderStereoBuffer (const model::Project& project, double fromBeat, double toBeat,
                                 double sampleRate, const engine::PluginLoadPolicy& policy,
                                 std::vector<float>& outL, std::vector<float>& outR,
                                 const std::atomic<bool>* cancel)
        {
            const double sec = std::max (0.0, project.secondsBetween (fromBeat, toBeat));
            const size_t approx = static_cast<size_t> (std::ceil (sec * sampleRate)) + 1024;
            outL.clear();
            outR.clear();
            outL.reserve (approx);
            outR.reserve (approx);

            return renderSong (project, fromBeat, toBeat, 0.0, sampleRate,
                               [&] (juce::AudioBuffer<float>& buf, int n) -> bool
                               {
                                   if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
                                       return false;
                                   const auto* l = buf.getReadPointer (0);
                                   const auto* r = buf.getNumChannels() > 1 ? buf.getReadPointer (1) : l;
                                   outL.insert (outL.end(), l, l + n);
                                   outR.insert (outR.end(), r, r + n);
                                   return true;
                               },
                               policy);
        }

        /** Prepares a private copy of `project` with only `vocalChannel` audible (master FX bypassed,
            and `riderEffectId` bypassed so we always analyze the pre-rider vocal). */
        model::Project makeVocalSoloProject (const model::Project& src, int vocalChannel, model::Id riderEffectId)
        {
            model::Project p = src;
            if (! p.mixer.empty())
            {
                p.mixer[0].effectsOn = false;
                p.mixer[0].muted = false;
                p.mixer[0].volume = 1.0f;
            }
            for (size_t c = 1; c < p.mixer.size(); ++c)
            {
                const bool isVocal = static_cast<int> (c) == vocalChannel;
                p.mixer[c].solo = isVocal;
                if (isVocal)
                {
                    p.mixer[c].muted = false;
                    p.mixer[c].output = 0;     // tap vocal channel straight to master so downstream buses never mute it
                    p.mixer[c].directOut = 0;
                    p.mixer[c].sends.clear();  // measure dry vocal channel without aux sends
                    for (auto& fx : p.mixer[c].effects)
                        if (fx.id == riderEffectId || (riderEffectId == model::invalidId && fx.type == "mrVocalRider"))
                            fx.bypassed = true;
                }
            }
            // Solo tracks routed to vocalChannel so the chosen vocal channel always renders cleanly
            for (auto& tr : p.tracks)
                tr.solo = (tr.mixerChannel == vocalChannel);
            return p;
        }

        /** Prepares a private copy of `project` representing the instrumental/backing reference
            strictly excluding `vocalChannel` (lead vocal muted + tracks on vocalChannel muted). */
        model::Project makeBackingProject (const model::Project& src, int vocalChannel, int backingBus)
        {
            model::Project p = src;
            if (! p.mixer.empty())
            {
                p.mixer[0].effectsOn = false;
                p.mixer[0].muted = false;
                p.mixer[0].volume = 1.0f;
            }
            for (auto& tr : p.tracks)
            {
                tr.solo = false;
                if (tr.mixerChannel == vocalChannel)
                    tr.muted = true;
            }
            for (auto& inst : p.instruments)
            {
                inst.solo = false;
                if (inst.mixerChannel == vocalChannel)
                    inst.muted = true;
            }
            for (size_t c = 1; c < p.mixer.size(); ++c)
            {
                p.mixer[c].solo = false;
                if (static_cast<int> (c) == vocalChannel)
                {
                    p.mixer[c].muted = true;
                    p.mixer[c].sends.clear();
                }
            }
            if (backingBus > 0 && backingBus < static_cast<int> (p.mixer.size()))
            {
                // Solo the specific backing bus (ProjectPlayer solo-in-place keeps its upstream feeds audible,
                // while vocalChannel remains explicitly muted above so lead is strictly excluded).
                p.mixer[static_cast<size_t> (backingBus)].solo = true;
            }
            return p;
        }
    }

    AnalyzeOutcome analyzeProject (const model::Project& project,
                                   const AnalyzeRequest& request,
                                   const std::atomic<bool>* cancel)
    {
        AnalyzeOutcome out;
        out.fromBeat = request.fromBeat;
        out.toBeat = request.toBeat;

        if (request.vocalChannel <= 0 || request.vocalChannel >= static_cast<int> (project.mixer.size()))
        {
            out.status = core::Result::failure ("Selected vocal channel is not in the mixer.");
            return out;
        }
        if (request.toBeat <= request.fromBeat + 1.0e-4)
        {
            out.status = core::Result::failure ("Select a non-empty region to analyze.");
            return out;
        }

        const double sr = request.sampleRate > 8000.0 ? request.sampleRate : 48000.0;
        const double durSec = project.secondsBetween (request.fromBeat, request.toBeat);
        if (durSec <= 0.02 || durSec > 600.0)
        {
            out.status = core::Result::failure ("Analysis region must be between 0.02 s and 10 minutes.");
            return out;
        }

        if (request.backingBus > 0 && ! model::vocalRider::isBackingBusLeadFree (project, request.vocalChannel, request.backingBus))
        {
            out.status = core::Result::failure ("Chosen backing bus includes the lead vocal channel. Pick a lead-free bus or Auto Instrumental.");
            return out;
        }

        // 1. Render pre-rider vocal stem for [fromBeat, toBeat)
        std::vector<float> vocalL, vocalR;
        const auto vocalProj = makeVocalSoloProject (project, request.vocalChannel, request.riderEffectId);
        if (! renderStereoBuffer (vocalProj, request.fromBeat, request.toBeat, sr, request.pluginPolicy, vocalL, vocalR, cancel))
        {
            out.analysis.cancelled = true;
            out.status = core::Result::failure ("Analysis cancelled.");
            return out;
        }

        // 2. Render optional backing reference (excluding lead)
        std::vector<float> musicL, musicR;
        const bool wantBacking = (request.backingBus == backingAutoInstrumental) || (request.backingBus > 0);
        if (wantBacking)
        {
            const auto backingProj = makeBackingProject (project, request.vocalChannel, request.backingBus);
            if (! renderStereoBuffer (backingProj, request.fromBeat, request.toBeat, sr, request.pluginPolicy, musicL, musicR, cancel))
            {
                out.analysis.cancelled = true;
                out.status = core::Result::failure ("Analysis cancelled.");
                return out;
            }
        }

        auto settings = request.settings;
        settings.regionStartSec = project.secondsAt (request.fromBeat);
        out.analysis = dsp::vocalRider::analyzeOffline (
            vocalL.data(), vocalR.data(), static_cast<int> (vocalL.size()),
            wantBacking && ! musicL.empty() ? musicL.data() : nullptr,
            wantBacking && ! musicR.empty() ? musicR.data() : nullptr,
            static_cast<int> (musicL.size()),
            sr, settings, cancel);

        if (out.analysis.cancelled)
            out.status = core::Result::failure ("Analysis cancelled.");
        else if (! out.analysis.valid)
            out.status = core::Result::failure ("Could not analyze vocal audio in the selected region.");

        return out;
    }

    std::vector<std::pair<double, float>> curveToBeatPairs (
        const model::Project& project,
        const std::vector<dsp::vocalRider::GainPoint>& curve)
    {
        std::vector<std::pair<double, float>> out;
        out.reserve (curve.size());
        for (const auto& pt : curve)
            out.emplace_back (project.beatAt (pt.timeSec), pt.gainDb);
        return out;
    }

    std::vector<model::AutomationPoint> curveToAutomationPoints (
        const model::Project& project,
        const std::vector<dsp::vocalRider::GainPoint>& curve)
    {
        std::vector<model::AutomationPoint> out;
        out.reserve (curve.size());
        for (const auto& pt : curve)
            out.push_back ({ project.beatAt (pt.timeSec), pt.gainDb, 0.0f });
        return out;
    }

    std::vector<model::vocalRider::PhraseSpan> acceptedPhraseSpansBeats (
        const model::Project& project,
        const dsp::vocalRider::AnalysisResult& analysis,
        const std::vector<bool>* acceptedOverride)
    {
        std::vector<model::vocalRider::PhraseSpan> spans;
        for (size_t i = 0; i < analysis.phrases.size(); ++i)
        {
            const bool acc = (acceptedOverride != nullptr && i < acceptedOverride->size())
                                 ? (*acceptedOverride)[i]
                                 : analysis.phrases[i].accepted;
            if (! acc)
                continue;
            spans.push_back ({ project.beatAt (analysis.phrases[i].startSec),
                               project.beatAt (analysis.phrases[i].endSec) });
        }
        return spans;
    }

    AnalyzeOutcome buildCapturedDraft (
        const model::Project& project,
        const std::vector<dsp::vocalRider::HistoryPoint>& capturedPoints,
        const dsp::vocalRider::Settings& settings,
        double sampleRate)
    {
        AnalyzeOutcome out;
        if (capturedPoints.size() < 2)
        {
            out.status = core::Result::failure ("No ride samples captured during playback.");
            return out;
        }

        // Partition into forward-monotonic beat passes across loops/seeks; keep the latest pass
        // that covers a non-trivial beat range so loop wraparounds never tangle the curve.
        std::vector<std::vector<dsp::vocalRider::HistoryPoint>> passes;
        passes.emplace_back();
        for (const auto& pt : capturedPoints)
        {
            auto& cur = passes.back();
            if (! cur.empty() && (pt.discontinuity || pt.beat < cur.back().beat - 0.02 || pt.beat > cur.back().beat + 4.0))
                passes.emplace_back();
            passes.back().push_back (pt);
        }

        const std::vector<dsp::vocalRider::HistoryPoint>* bestPass = nullptr;
        for (auto it = passes.rbegin(); it != passes.rend(); ++it)
        {
            if (it->size() >= 2 && (it->back().beat - it->front().beat) > 0.05)
            {
                bestPass = &(*it);
                break;
            }
        }
        if (bestPass == nullptr)
        {
            out.status = core::Result::failure ("Captured pass is too short to build a phrase draft.");
            return out;
        }

        out.fromBeat = bestPass->front().beat;
        out.toBeat = bestPass->back().beat;

        auto& res = out.analysis;
        res.settings = settings;
        res.sampleRate = sampleRate > 8000.0 ? sampleRate : 48000.0;
        res.regionStartSec = project.secondsAt (out.fromBeat);
        res.regionEndSec = project.secondsAt (out.toBeat);
        if (res.regionEndSec <= res.regionStartSec + 0.02)
        {
            out.status = core::Result::failure ("Captured range is too short.");
            return out;
        }

        res.frames.reserve (bestPass->size());
        int activeMusicFrames = 0;
        float maxUp = 0.0f, maxDown = 0.0f, maxGapUp = 0.0f;
        for (const auto& hp : *bestPass)
        {
            dsp::vocalRider::Frame fr;
            fr.timeSec = project.secondsAt (hp.beat);
            fr.vocalDb = hp.vocalDb;
            fr.musicDb = hp.musicDb;
            fr.isPause = hp.isPause;
            fr.isBreath = hp.isBreath;
            fr.isVoiced = ! hp.isPause && ! hp.isBreath;
            fr.gainDb = std::clamp (hp.gainDb, -settings.maxDownDb, settings.maxUpDb);
            if (fr.isPause || fr.isBreath)
                fr.gainDb = std::min (fr.gainDb, 0.0f);
            if (hp.musicDb > -60.0f)
                ++activeMusicFrames;
            maxUp = std::max (maxUp, fr.gainDb);
            maxDown = std::max (maxDown, -fr.gainDb);
            if (fr.isPause)
                maxGapUp = std::max (maxGapUp, fr.gainDb);
            if (res.frames.empty() || fr.timeSec > res.frames.back().timeSec + 1.0e-5)
                res.frames.push_back (fr);
        }

        if (res.frames.size() < 2)
        {
            out.status = core::Result::failure ("Captured pass has insufficient frames.");
            return out;
        }

        res.hasActiveBacking = activeMusicFrames >= 3;
        res.maxUpAppliedDb = maxUp;
        res.maxDownAppliedDb = maxDown;
        res.gapMaxUpwardDb = maxGapUp;

        // Segment voiced frames into editable phrases (bridge < 200 ms consonant dips; >= 50 ms span)
        const size_t n = res.frames.size();
        std::vector<bool> inPhrase (n, false);
        for (size_t i = 0; i < n; ++i)
            inPhrase[i] = res.frames[i].isVoiced;

        size_t gapStart = n;
        for (size_t i = 0; i < n; ++i)
        {
            if (! inPhrase[i])
            {
                if (gapStart == n)
                    gapStart = i;
            }
            else
            {
                if (gapStart < n && gapStart > 0 && (res.frames[i].timeSec - res.frames[gapStart].timeSec) <= 0.20)
                    for (size_t k = gapStart; k < i; ++k)
                        inPhrase[k] = true;
                gapStart = n;
            }
        }

        int phraseId = 1;
        for (size_t i = 0; i < n; )
        {
            if (! inPhrase[i])
            {
                ++i;
                continue;
            }
            size_t end = i;
            while (end < n && inPhrase[end])
                ++end;
            const double tStart = res.frames[i].timeSec;
            const double tEnd = res.frames[end - 1].timeSec;
            if ((tEnd - tStart) >= 0.05)
            {
                dsp::vocalRider::Phrase ph;
                ph.id = phraseId++;
                ph.startSec = std::max (res.regionStartSec, tStart);
                ph.endSec = std::min (res.regionEndSec, tEnd + 0.02);
                ph.accepted = true;
                ph.trimDb = 0.0f;
                float mn = 12.0f, mx = -12.0f;
                for (size_t k = i; k < end; ++k)
                {
                    mn = std::min (mn, res.frames[k].gainDb);
                    mx = std::max (mx, res.frames[k].gainDb);
                }
                ph.minGainDb = mn;
                ph.maxGainDb = mx;
                res.phrases.push_back (ph);
            }
            i = end;
        }

        // If the captured ride had gain movement without discrete voiced phrases, keep a single reviewable phrase
        if (res.phrases.empty())
        {
            dsp::vocalRider::Phrase ph;
            ph.id = 1;
            ph.startSec = res.regionStartSec;
            ph.endSec = res.regionEndSec;
            ph.accepted = true;
            ph.trimDb = 0.0f;
            res.phrases.push_back (ph);
        }

        res.valid = true;
        return out;
    }
}
