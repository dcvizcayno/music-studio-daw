#include <ms/model/Mastering.h>
#include <ms/model/Roles.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ms::model::mastering
{
    namespace
    {
        std::string fmt (const char* pattern, double a, double b = 0.0)
        {
            char text[160];
            std::snprintf (text, sizeof (text), pattern, a, b);
            return text;
        }

        bool vocalRole (roles::Role r) noexcept
        {
            return r == roles::Role::leadVocal || r == roles::Role::backingVocal;
        }

        bool masterHasLimiter (const Project& p, bool& last)
        {
            last = false;
            if (p.mixer.empty())
                return false;
            const auto& fx = p.mixer.front().effects;
            const auto it = std::find_if (fx.begin(), fx.end(), [] (const Effect& e) { return e.type == "limiter" && ! e.bypassed; });
            if (it == fx.end())
                return false;
            // The last effect that is on must be the limiter.
            for (auto r = fx.rbegin(); r != fx.rend(); ++r)
                if (! r->bypassed)
                {
                    last = r->type == "limiter";
                    break;
                }
            return true;
        }
    }

    const std::array<BandEdge, bandCount>& bands() noexcept
    {
        static const std::array<BandEdge, bandCount> list { {
            { "Sub", 20.0, 60.0 }, { "Low", 60.0, 250.0 }, { "Low mids", 250.0, 500.0 }, { "Mids", 500.0, 2000.0 },
            { "High mids", 2000.0, 4000.0 }, { "Presence", 4000.0, 8000.0 }, { "Air", 8000.0, 20000.0 } } };
        return list;
    }

    std::vector<Check> checks (const Project& p, const Measure& m, float targetLufs, float ceilingDbtp)
    {
        std::vector<Check> out;
        auto add = [&out] (const char* id, const char* step, const char* title, Status s, std::string detail)
        {
            out.push_back ({ id, step, title, std::move (detail), s });
        };
        const auto notMeasured = std::string ("Press Measure to check this.");

        // Correct: the mix arrives with headroom.
        if (! m.valid || m.preMasterPeakDbfs <= -119.0f)
            add ("headroom", "correct", "Mix arrives with headroom", Status::notMeasured, notMeasured);
        else if (m.preMasterPeakDbfs >= 0.0f)
            add ("headroom", "correct", "Mix arrives with headroom", Status::fail,
                 fmt ("Peaks reach %+.1f dBFS before the master's effects, so the mix already clips. Pull the loudest channels down a few dB.", m.preMasterPeakDbfs));
        else if (m.preMasterPeakDbfs > -3.0f)
            add ("headroom", "correct", "Mix arrives with headroom", Status::warn,
                 fmt ("Peaks at %.1f dBFS before the master's effects. Aim for about -6 to -3 dBFS so the master chain has room to work.", m.preMasterPeakDbfs));
        else
            add ("headroom", "correct", "Mix arrives with headroom", Status::ok,
                 fmt ("Peaks at %.1f dBFS before the master's effects, no clipping.", m.preMasterPeakDbfs));

        // Correct: the low end stays centred.
        if (! m.valid)
            add ("lowMono", "correct", "Low end stays centred", Status::notMeasured, notMeasured);
        else
        {
            const auto pct = std::round (m.lowMonoShare * 100.0f);
            const auto s = m.lowMonoShare >= 0.9f ? Status::ok : m.lowMonoShare >= 0.75f ? Status::warn : Status::fail;
            add ("lowMono", "correct", "Low end stays centred", s,
                 s == Status::ok ? fmt ("Below 120 Hz is %.0f%% mono.", pct)
                                 : fmt ("Below 120 Hz is only %.0f%% mono. Wide bass sounds thin on mono speakers and clubs; pan the bass and kick to the centre or narrow the low end.", pct));
        }

        // Limit: a limiter, last on the master.
        bool last = false;
        if (! masterHasLimiter (p, last))
            add ("limiter", "limit", "Limiter goes last", Status::fail,
                 "No limiter on the master. Add one in the last slot so peaks stay under the ceiling.");
        else if (! last)
            add ("limiter", "limit", "Limiter goes last", Status::warn,
                 "The limiter is on the master but not in the last slot, so effects after it can push peaks over the ceiling.");
        else
            add ("limiter", "limit", "Limiter goes last", Status::ok, "The limiter is in the master's last slot.");

        // Measure: true peak under the ceiling, loudness near the target.
        if (! m.valid)
        {
            add ("truePeak", "measure", "True peak under the ceiling", Status::notMeasured, notMeasured);
            add ("loudness", "measure", "Loudness near the target", Status::notMeasured, notMeasured);
        }
        else
        {
            const auto tp = m.truePeakDbtp;
            add ("truePeak", "measure", "True peak under the ceiling",
                 tp <= ceilingDbtp + 0.05f ? Status::ok : tp <= 0.0f ? Status::warn : Status::fail,
                 tp <= ceilingDbtp + 0.05f ? fmt ("%.1f dBTP, under %.1f.", tp, ceilingDbtp)
                                           : fmt ("%.1f dBTP is over the %.1f dBTP ceiling. Lower the limiter's ceiling or use its true-peak mode.", tp, ceilingDbtp));
            const auto diff = m.integratedLufs - targetLufs;
            const auto absDiff = std::abs (diff);
            std::string detail;
            if (absDiff <= 1.0f)
                detail = fmt ("%.1f LUFS, within 1 LU of the %.0f LUFS target.", m.integratedLufs, targetLufs);
            else if (diff > 0.0f)
                detail = fmt ("%.1f LU louder than the target. Services turn it down to about %.0f LUFS anyway, so the extra loudness only costs punch.", absDiff, targetLufs);
            else
                detail = fmt ("%.1f LU quieter than the target. Press Auto match or raise Gain, or keep it if the song needs the dynamics.", absDiff, 0.0);
            add ("loudness", "measure", "Loudness near the target", absDiff <= 1.0f ? Status::ok : Status::warn, detail);
        }

        // Verify: mono, the ending, listening on other systems.
        if (! m.valid)
        {
            add ("mono", "verify", "Mono keeps the song", Status::notMeasured, notMeasured);
            add ("ending", "verify", "The ending rings out", Status::notMeasured, notMeasured);
        }
        else
        {
            const auto loss = m.monoLossDb;
            add ("mono", "verify", "Mono keeps the song", loss <= 3.0f ? Status::ok : loss <= 6.0f ? Status::warn : Status::fail,
                 loss <= 3.0f ? fmt ("The mono sum is %.1f dB quieter. Fine under 3 dB.", loss)
                              : fmt ("The mono sum is %.1f dB quieter, so parts may vanish on phones and mono speakers. Look for wide stereo effects or out-of-phase layers.", loss));
            const auto cut = m.endLevelDbfs > -60.0f;
            add ("ending", "verify", "The ending rings out", cut ? Status::warn : Status::ok,
                 cut ? fmt ("Sound is still at %.0f dBFS when the export stops. Add a fade, a bar of space or a longer tail.", m.endLevelDbfs)
                     : std::string ("The song fades to silence before the export ends."));
        }
        add ("systems", "verify", "Heard on headphones, speakers and a phone", Status::manual,
             "Tick the Verify step in the Mastering guide once you have listened.");
        return out;
    }

    float matchGainDb (const Measure& master, const Measure& reference) noexcept
    {
        if (! master.valid || ! reference.valid || master.integratedLufs <= -69.0f || reference.integratedLufs <= -69.0f)
            return 0.0f;
        return std::clamp (master.integratedLufs - reference.integratedLufs, -24.0f, 12.0f);
    }

    namespace
    {
        /** The limiter that does the work: the last one that is on, or null. */
        const Effect* workingLimiter (const Project& p) noexcept
        {
            if (p.mixer.empty())
                return nullptr;
            const auto& fx = p.mixer.front().effects;
            const auto it = std::find_if (fx.rbegin(), fx.rend(), [] (const Effect& e) { return e.type == "limiter" && ! e.bypassed; });
            return it == fx.rend() ? nullptr : &*it;
        }

        float param (const Effect& e, const char* id, float fallback)
        {
            const auto it = e.params.find (id);
            return it == e.params.end() ? fallback : it->second;
        }

        /** The working limiter's id, turning a bypassed one on or adding one when there is none. */
        Id ensureLimiter (Project& p, std::string& why)
        {
            if (const auto* working = workingLimiter (p))
                return working->id;
            auto& fx = p.mixer.front().effects;
            if (const auto off = std::find_if (fx.rbegin(), fx.rend(), [] (const Effect& e) { return e.type == "limiter"; }); off != fx.rend())
            {
                off->bypassed = false;
                off->params["gain"] = 0.0f;
                return off->id;
            }
            const auto id = p.addEffect (0, "limiter");
            if (id == invalidId)
                why = "The master's effect slots are full, so there is no room for a limiter. Remove one and try again.";
            return id;
        }
    }

    float masterGainDb (const Project& p) noexcept
    {
        if (p.mixer.empty())
            return 0.0f;
        const auto fader = 20.0f * std::log10 (std::max (p.mixer.front().volume, 0.001f));
        const auto* limiter = workingLimiter (p);
        return std::clamp (fader + (limiter != nullptr ? param (*limiter, "gain", 0.0f) : 0.0f), minMasterGainDb, maxMasterGainDb);
    }

    std::string masterGainBlocked (const Project& p)
    {
        if (p.mixer.empty())
            return "The song has no master channel.";
        if (! p.mixer.front().effectsOn)
            return "The master's effects are switched off. Switch them on in the mixer first.";
        const auto* limiter = workingLimiter (p);
        const auto drives = [&] (const auto& curve)
        {
            if (curve.points.empty())
                return false;
            return (curve.target == AutomationTarget::volume && curve.channel == 0)
                || (curve.target == AutomationTarget::effectParam && limiter != nullptr && curve.effectId == limiter->id && curve.param == "gain");
        };
        if (std::any_of (p.automation.begin(), p.automation.end(), [&] (const AutomationLane& l) { return l.enabled && drives (l); })
            || std::any_of (p.automationClips.begin(), p.automationClips.end(), drives))
            return "The master's fader or limiter input is automated, so the gain follows that curve. Change the curve instead.";
        return {};
    }

    bool setMasterGainDb (Project& p, float db, std::string& why)
    {
        why = masterGainBlocked (p);
        if (! why.empty())
            return false;
        db = std::clamp (db, minMasterGainDb, maxMasterGainDb);
        const auto* working = workingLimiter (p);
        auto id = working != nullptr ? working->id : invalidId;
        if (db > 0.0f && id == invalidId && (id = ensureLimiter (p, why)) == invalidId)
            return false;
        if (id != invalidId)
            p.findEffect (id)->params["gain"] = std::max (0.0f, db);
        p.mixer.front().volume = db < 0.0f ? std::pow (10.0f, db / 20.0f) : 1.0f;
        return true;
    }

    bool prepareLimiter (Project& p, float ceilingDbtp, std::string& why)
    {
        why = masterGainBlocked (p);
        if (! why.empty())
            return false;
        const auto id = ensureLimiter (p, why);
        if (id == invalidId)
            return false;
        auto& fx = p.mixer.front().effects;
        const auto it = std::find_if (fx.begin(), fx.end(), [id] (const Effect& e) { return e.id == id; });
        it->params["ceiling"] = std::min (param (*it, "ceiling", -1.0f), ceilingDbtp);
        std::rotate (it, std::next (it), fx.end());   // last, so nothing after it can lift peaks again
        return true;
    }

    const std::array<VersionInfo, 4>& versions() noexcept
    {
        static const std::array<VersionInfo, 4> list { {
            { Version::main, "main", "Master", "The finished song through the master chain", "" },
            { Version::instrumental, "instrumental", "Instrumental", "Everything but the vocals, same master chain", " (Instrumental)" },
            { Version::acappella, "acappella", "A cappella", "Only the vocals and their effects", " (A cappella)" },
            { Version::forMastering, "forMastering", "Mix for mastering", "No master effects, for an outside engineer", " (Mix for mastering)" } } };
        return list;
    }

    bool isVocalChannel (const Project& p, int channel)
    {
        return vocalRole (roles::channelRole (p, channel).role);
    }

    bool makeVersion (Project& p, Version v, std::string& why)
    {
        why.clear();
        if (v == Version::main || v == Version::forMastering)
            return true;

        std::vector<int> vocalChannels;
        for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
            if (isVocalChannel (p, c))
                vocalChannels.push_back (c);
        // Vocal tracks that go straight to the master have no channel of their own.
        std::vector<Track*> vocalTracks;
        for (auto& t : p.tracks)
            if (t.mixerChannel <= 0 && vocalRole (roles::guessFromName (t.name, p.roleRules)))
                vocalTracks.push_back (&t);

        if (vocalChannels.empty() && vocalTracks.empty())
        {
            why = "No vocal channel found. Set a channel's role to Lead vocal or Backing vocal (mixer strip menu > Role).";
            return false;
        }

        if (v == Version::instrumental)
        {
            for (const auto c : vocalChannels)
                p.mixer[static_cast<size_t> (c)].muted = true;
            for (auto* t : vocalTracks)
                t->muted = true;
            return true;
        }

        // A cappella: only the vocals (and the buses they feed) play. Solo keeps vocal channels;
        // whatever goes straight to the master is not a channel solo can hold back, so it is muted
        // unless it is a vocal track.
        if (! vocalChannels.empty())
        {
            for (auto& ch : p.mixer)
                ch.solo = false;
            for (const auto c : vocalChannels)
                p.mixer[static_cast<size_t> (c)].solo = true;
        }
        for (auto& t : p.tracks)
            if (t.kind != TrackKind::folder && t.mixerChannel <= 0)
                t.muted = std::find (vocalTracks.begin(), vocalTracks.end(), &t) == vocalTracks.end();
        for (auto& inst : p.instruments)
            if (inst.mixerChannel <= 0 || vocalChannels.empty())
                inst.muted = true;
        if (vocalChannels.empty())
            for (auto& t : p.tracks)
                if (t.kind != TrackKind::folder && t.mixerChannel > 0)
                    t.muted = true;
        return true;
    }
}
