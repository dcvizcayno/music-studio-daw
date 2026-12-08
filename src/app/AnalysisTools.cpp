#include "AnalysisTools.h"

#include "MixAnalysis.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ms::app
{
    namespace
    {
        using assistant::ToolResult;
        using juce::var;

        constexpr int maxTracks = 16;

        var obj() { return var (new juce::DynamicObject()); }
        void put (var& o, const juce::Identifier& k, const var& v) { o.getDynamicObject()->setProperty (k, v); }
        double r1 (double v) { return std::round (v * 10.0) / 10.0; }
        double r2 (double v) { return std::round (v * 100.0) / 100.0; }
        bool isNumber (const var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }

        /** The bar range in beats; toBeat -1 = the end of the content. */
        bool rangeOf (const model::Project& p, const var& in, double& fromBeat, double& toBeat, juce::String& error)
        {
            const auto perBar = p.beatsPerBar();
            fromBeat = 0.0;
            toBeat = -1.0;
            for (const auto* key : { "from_bar", "to_bar" })
            {
                const auto& v = in[key];
                if (v.isVoid())
                    continue;
                if (! isNumber (v) || ! std::isfinite (static_cast<double> (v)) || static_cast<double> (v) < 1.0 || static_cast<double> (v) > 10000.0)
                {
                    error = juce::String ("'") + key + "' must be a bar number from 1";
                    return false;
                }
                (juce::String (key) == "from_bar" ? fromBeat : toBeat) = (static_cast<double> (v) - 1.0) * perBar;
            }
            if (toBeat >= 0.0 && toBeat <= fromBeat)
            {
                error = "'to_bar' must come after 'from_bar'";
                return false;
            }
            return true;
        }

        std::optional<model::Id> trackOf (const model::Project& p, const var& v, juce::String& error, bool required = false)
        {
            if (v.isVoid())
            {
                if (required) error = "missing track id";
                return std::nullopt;
            }
            const auto id = static_cast<model::Id> (v.toString().getLargeIntValue());
            if (p.findTrack (id) == nullptr)
            {
                error = "no track with id " + v.toString();
                return std::nullopt;
            }
            return id;
        }

        var bar (const model::Project& p, double beat)
        {
            const auto perBar = p.beatsPerBar();
            return "bar " + juce::String (static_cast<int> (std::floor (beat / perBar)) + 1) + ", beat " + juce::String (r2 (std::fmod (beat, perBar) + 1.0));
        }

        var describeLevels (const analysis::Levels& l)
        {
            auto o = obj();
            put (o, "peak_dbfs", r1 (l.peakDbfs));
            put (o, "rms_dbfs", r1 (l.rmsDbfs));
            put (o, "integrated_lufs", r1 (l.integratedLufs));
            put (o, "true_peak_dbtp", r1 (l.truePeakDbtp));
            put (o, "crest_db", r1 (l.crestDb));
            put (o, "loudness_range_lu", r1 (l.loudnessRange));
            put (o, "seconds", r2 (l.seconds));
            if (l.peakDbfs <= -100.0f) put (o, "note", "silent in this range");
            return o;
        }

        juce::String label (const model::Project& p, std::optional<model::Id> t)
        {
            if (! t) return "the mix";
            return "'" + juce::String::fromUTF8 (p.findTrack (*t)->name.c_str()) + "'";
        }

        ToolResult levelsTool (const model::Project& p, const var& in, const std::atomic<bool>& cancel)
        {
            double from = 0.0, to = -1.0;
            juce::String error;
            if (! rangeOf (p, in, from, to, error)) return ToolResult::failure (error);

            std::vector<model::Id> tracks;
            if (const auto* list = in["track_ids"].getArray())
            {
                for (const auto& v : *list)
                {
                    const auto t = trackOf (p, v, error, true);
                    if (! t) return ToolResult::failure (error);
                    tracks.push_back (*t);
                }
            }
            else if (! in["track_ids"].isVoid())
                return ToolResult::failure ("'track_ids' must be an array of track ids");
            else
                for (const auto& t : p.tracks)
                    if (! t.clips.empty())
                        tracks.push_back (t.id);
            if (static_cast<int> (tracks.size()) > maxTracks)
                return ToolResult::failure ("at most 16 tracks per call");
            const bool mix = in["mix"].isVoid() || static_cast<bool> (in["mix"]);

            auto o = obj();
            analysis::Clip clip;
            if (mix)
            {
                if (auto r = analysis::render (p, std::nullopt, from, to, clip, &cancel); r.failed())
                    return ToolResult::failure (juce::String::fromUTF8 (r.message().c_str()));
                put (o, "mix", describeLevels (analysis::levels (clip)));
            }
            juce::Array<var> list;
            for (const auto id : tracks)
            {
                if (auto r = analysis::render (p, id, from, to, clip, &cancel); r.failed())
                    return ToolResult::failure (juce::String::fromUTF8 (r.message().c_str()));
                auto t = describeLevels (analysis::levels (clip));
                put (t, "track_id", juce::String (static_cast<juce::int64> (id)));
                put (t, "track", juce::String::fromUTF8 (p.findTrack (id)->name.c_str()));
                if (p.findTrack (id)->muted) put (t, "muted", true);
                list.add (t);
            }
            if (! list.isEmpty()) put (o, "tracks", list);
            return ToolResult::success (o, {});
        }

        ToolResult singleTool (const model::Project& p, const juce::String& name, const var& in, const std::atomic<bool>& cancel)
        {
            double from = 0.0, to = -1.0;
            juce::String error;
            if (! rangeOf (p, in, from, to, error)) return ToolResult::failure (error);
            const auto track = trackOf (p, in["track_id"], error);
            if (error.isNotEmpty()) return ToolResult::failure (error);

            float sensitivity = 9.0f;
            if (name == "analyze_transients" && ! in["sensitivity_db"].isVoid())
            {
                const auto& v = in["sensitivity_db"];
                if (! isNumber (v) || static_cast<double> (v) < 3.0 || static_cast<double> (v) > 24.0)
                    return ToolResult::failure ("'sensitivity_db' must be between 3 and 24");
                sensitivity = static_cast<float> (static_cast<double> (v));
            }

            analysis::Clip clip;
            if (auto r = analysis::render (p, track, from, to, clip, &cancel); r.failed())
                return ToolResult::failure (juce::String::fromUTF8 (r.message().c_str()));

            auto o = obj();
            put (o, "source", label (p, track));
            if (name == "analyze_frequency")
            {
                juce::Array<var> bands;
                const auto all = analysis::frequencyBalance (clip);
                const analysis::Band* loudest = nullptr;
                for (const auto& b : all)
                {
                    auto bo = obj();
                    put (bo, "band", b.name);
                    put (bo, "hz", juce::String (static_cast<int> (b.lowHz)) + "-" + juce::String (static_cast<int> (b.highHz)));
                    put (bo, "level_db", r1 (b.db));
                    put (bo, "share_percent", r1 (b.share * 100.0));
                    bands.add (bo);
                }
                for (const auto& b : all)
                    if (loudest == nullptr || b.share > loudest->share) loudest = &b;
                put (o, "bands", bands);
                if (loudest != nullptr && loudest->share > 0.0f) put (o, "strongest_band", loudest->name);
                return ToolResult::success (o, {});
            }
            if (name == "analyze_stereo")
            {
                const auto s = analysis::stereoImage (clip);
                if (s.silent) { put (o, "note", "silent in this range"); return ToolResult::success (o, {}); }
                put (o, "correlation", r2 (s.correlation));
                put (o, "width_percent", r1 (s.width * 100.0));
                put (o, "balance_db", r1 (s.balanceDb));
                put (o, "mono_loss_db", r1 (s.monoLossDb));
                put (o, "reads_as", s.width < 0.02f ? "mono" : s.width < 0.15f ? "narrow" : s.width < 0.35f ? "wide" : "very wide");
                if (s.correlation < 0.0f) put (o, "warning", "negative correlation: parts cancel when summed to mono");
                return ToolResult::success (o, {});
            }
            if (name == "analyze_transients")
            {
                const auto t = analysis::transients (clip, sensitivity);
                put (o, "count", static_cast<int> (t.seconds.size()));
                juce::Array<var> at;
                std::vector<double> beats;
                for (const auto s : t.seconds)
                {
                    const auto beat = p.beatAt (p.secondsAt (clip.fromBeat) + s);
                    beats.push_back (beat);
                    if (at.size() < 64) at.add (bar (p, beat));
                }
                put (o, "at", at);
                if (beats.size() >= 2)
                {
                    std::vector<double> gaps;
                    for (size_t i = 1; i < beats.size(); ++i) gaps.push_back (beats[i] - beats[i - 1]);
                    const auto mean = std::accumulate (gaps.begin(), gaps.end(), 0.0) / static_cast<double> (gaps.size());
                    double var2 = 0.0;
                    for (const auto g : gaps) var2 += (g - mean) * (g - mean);
                    const auto spread = std::sqrt (var2 / static_cast<double> (gaps.size()));
                    put (o, "average_spacing_beats", r2 (mean));
                    put (o, "regularity", spread < 0.05 * mean ? "steady" : spread < 0.25 * mean ? "mostly steady" : "irregular");
                }
                return ToolResult::success (o, {});
            }
            return ToolResult::failure ("unknown analysis '" + name + "'");
        }

        ToolResult maskingTool (const model::Project& p, const var& in, const std::atomic<bool>& cancel)
        {
            double from = 0.0, to = -1.0;
            juce::String error;
            if (! rangeOf (p, in, from, to, error)) return ToolResult::failure (error);
            const auto a = trackOf (p, in["track_id_a"], error, true);
            if (! a) return ToolResult::failure (error);
            const auto b = trackOf (p, in["track_id_b"], error, true);
            if (! b) return ToolResult::failure (error);
            if (*a == *b) return ToolResult::failure ("give two different tracks");

            analysis::Clip ca, cb;
            if (auto r = analysis::render (p, a, from, to, ca, &cancel); r.failed())
                return ToolResult::failure (juce::String::fromUTF8 (r.message().c_str()));
            if (auto r = analysis::render (p, b, from, to, cb, &cancel); r.failed())
                return ToolResult::failure (juce::String::fromUTF8 (r.message().c_str()));
            const auto m = analysis::masking (ca, cb);

            auto o = obj();
            put (o, "a", label (p, a));
            put (o, "b", label (p, b));
            put (o, "score", r2 (m.score));
            put (o, "reads_as", m.score < 0.1f ? "little masking" : m.score < 0.35f ? "some masking" : "strong masking");
            juce::Array<var> bands, carve;
            for (const auto& band : m.bands)
            {
                auto bo = obj();
                put (bo, "hz", juce::String (static_cast<int> (band.lowHz)) + "-" + juce::String (static_cast<int> (band.highHz)));
                put (bo, "a_db", r1 (band.aDb));
                put (bo, "b_db", r1 (band.bDb));
                put (bo, "overlap_percent", r1 (band.overlap * 100.0));
                bands.add (bo);
                if (band.overlap >= 0.3f)
                    carve.add (juce::String (static_cast<int> (std::sqrt (band.lowHz * band.highHz))) + " Hz");
            }
            put (o, "bands", bands);
            if (! carve.isEmpty()) put (o, "carve_near", carve);
            return ToolResult::success (o, {});
        }
    }

    namespace
    {
        /** Measures a track's peak and works out the level change that lands it on a target.
            Changes nothing: the model applies the change with adjust_track_level, so the edit
            stays one visible, undoable step. */
        ToolResult peakTargetTool (const model::Project& p, const var& in, const std::atomic<bool>& cancel)
        {
            double from = 0.0, to = -1.0;
            juce::String error;
            if (! rangeOf (p, in, from, to, error)) return ToolResult::failure (error);
            const auto track = trackOf (p, in["track_id"], error, true);
            if (! track) return ToolResult::failure (error);
            const auto& t = in["peak_dbfs"];
            if (! isNumber (t) || static_cast<double> (t) < -60.0 || static_cast<double> (t) > 0.0)
                return ToolResult::failure ("'peak_dbfs' must be between -60 and 0");
            const auto target = static_cast<double> (t);

            analysis::Clip clip;
            if (auto r = analysis::render (p, track, from, to, clip, &cancel); r.failed())
                return ToolResult::failure (juce::String::fromUTF8 (r.message().c_str()));
            const auto l = analysis::levels (clip);

            auto o = obj();
            put (o, "track", label (p, track));
            put (o, "peak_dbfs", r1 (l.peakDbfs));
            put (o, "target_peak_dbfs", r1 (target));
            if (l.peakDbfs <= -100.0f)
            {
                put (o, "note", "the track is silent in this range, so there is no level to change");
                return ToolResult::success (o, {});
            }
            const auto change = r1 (target - l.peakDbfs);
            put (o, "change_db", change);
            if (std::abs (change) < 0.1)
            {
                put (o, "note", "already on target");
                return ToolResult::success (o, {});
            }
            auto next = obj();
            put (next, "tool", "adjust_track_level");
            auto nextIn = obj();
            put (nextIn, "track_id", juce::String (static_cast<juce::int64> (*track)));
            put (nextIn, "change_db", change);
            put (next, "input", nextIn);
            put (o, "next", next);
            return ToolResult::success (o, {});
        }
    }

    assistant::ToolResult runAnalysisTool (const model::Project& p, const juce::String& name, const juce::var& input,
                                           const std::atomic<bool>& cancel)
    {
        try
        {
            const auto in = input.isObject() ? input : var (new juce::DynamicObject());
            if (name == "analyze_levels")  return levelsTool (p, in, cancel);
            if (name == "analyze_masking") return maskingTool (p, in, cancel);
            if (name == "measure_peak_target") return peakTargetTool (p, in, cancel);
            if (name == "analyze_frequency" || name == "analyze_stereo" || name == "analyze_transients")
                return singleTool (p, name, in, cancel);
            return ToolResult::failure ("unknown analysis '" + name + "'");
        }
        catch (const std::exception& e)
        {
            return ToolResult::failure (juce::String ("internal error: ") + e.what());
        }
    }
}
