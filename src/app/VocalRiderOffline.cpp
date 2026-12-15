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
}
