#include "QaSession.h"

#include "Export.h"
#include "ProjectFile.h"
#include "Studio.h"

#include <ms/assistant/Conversation.h>
#include <ms/assistant/LocalModelClient.h>
#include <ms/assistant/SongTools.h>
#include <ms/model/Routing.h>
#include <ms/model/SongInfo.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

namespace ms::app
{
    namespace
    {
        using juce::var;

        var obj() { return var (new juce::DynamicObject()); }
        void put (var& o, const juce::Identifier& k, const var& v) { o.getDynamicObject()->setProperty (k, v); }

        struct Log
        {
            juce::File folder;
            var root = obj();
            juce::Array<var> steps;

            void step (const juce::String& name, var data)
            {
                put (data, "step", name);
                steps.add (data);
                std::fprintf (stderr, "[qa] %s\n", name.toRawUTF8());
                flush();
            }

            void flush()
            {
                put (root, "steps", steps);
                folder.getChildFile ("report.json").replaceWithText (juce::JSON::toString (root));
            }
        };

        var tracksInfo (const model::Project& p)
        {
            juce::Array<var> list;
            for (const auto& t : p.tracks)
            {
                auto o = obj();
                put (o, "name", juce::String::fromUTF8 (t.name.c_str()));
                put (o, "kind", model::trackKindName (t.kind));
                put (o, "channel", t.mixerChannel);
                if (t.mixerChannel >= 0 && t.mixerChannel < static_cast<int> (p.mixer.size()))
                {
                    const auto& ch = p.mixer[static_cast<size_t> (t.mixerChannel)];
                    put (o, "channelName", juce::String::fromUTF8 (ch.name.c_str()));
                    put (o, "channelOutput", ch.output);
                    put (o, "channelVolume", ch.volume);
                }
                put (o, "clips", static_cast<int> (t.clips.size()));
                list.add (o);
            }
            return list;
        }

        var mixerInfo (const model::Project& p)
        {
            juce::Array<var> list;
            for (size_t c = 0; c < p.mixer.size(); ++c)
            {
                const auto& ch = p.mixer[c];
                auto o = obj();
                put (o, "channel", static_cast<int> (c));
                put (o, "name", juce::String::fromUTF8 (ch.name.c_str()));
                put (o, "volume", ch.volume);
                put (o, "pan", ch.pan);
                put (o, "output", ch.output);
                put (o, "directOut", ch.directOut);
                put (o, "muted", ch.muted);
                juce::StringArray fx;
                for (const auto& e : ch.effects)
                    fx.add (juce::String::fromUTF8 (e.type.c_str()) + (e.bypassed ? " (bypassed)" : ""));
                put (o, "effects", fx.joinIntoString (", "));
                juce::Array<var> sends;
                for (const auto& s : ch.sends)
                {
                    auto so = obj();
                    put (so, "target", s.target);
                    put (so, "level", s.level);
                    put (so, "preFader", s.preFader);
                    sends.add (so);
                }
                put (o, "sends", sends);
                list.add (o);
            }
            return list;
        }

        var reportVar (const LoudnessReport& r)
        {
            auto o = obj();
            put (o, "seconds", r.seconds);
            put (o, "integratedLufs", r.integratedLufs);
            put (o, "maxShortTermLufs", r.maxShortTermLufs);
            put (o, "maxMomentaryLufs", r.maxMomentaryLufs);
            put (o, "truePeakDbtp", r.truePeakDbtp);
            put (o, "samplePeakDbfs", r.samplePeakDbfs);
            put (o, "loudnessRange", r.loudnessRange);
            put (o, "clippedSamples", static_cast<double> (r.clippedSamples));
            put (o, "gainDb", r.gainDb);
            put (o, "heldByCeiling", r.heldByCeiling);
            return o;
        }

        /** Exact float render: no master effects, no dither, no normalizing, no tail. */
        ExportOptions linear()
        {
            ExportOptions o;
            o.bitDepth = 32;
            o.dither = false;
            o.masterEffects = false;
            o.tailSeconds = 0.0;
            o.normalize = Normalize::off;
            return o;
        }

        bool render (Log& log, const model::Project& p, const juce::String& name, const ExportOptions& o, const juce::String& note)
        {
            const auto target = log.folder.getChildFile (name);
            const auto start = juce::Time::getMillisecondCounterHiRes();
            const auto r = exportSong (p, target, o);
            auto d = obj();
            put (d, "file", name);
            put (d, "note", note);
            put (d, "ok", r.result.ok());
            if (! r.result.ok())
                put (d, "error", juce::String (r.result.message()));
            put (d, "renderMs", juce::Time::getMillisecondCounterHiRes() - start);
            put (d, "report", reportVar (r.report));
            juce::StringArray files;
            for (const auto& f : r.files)
                files.add (f.getRelativePathFrom (log.folder));
            put (d, "files", files.joinIntoString ("|"));
            if (o.normalize != Normalize::off || o.masterEffects)
            {
                juce::Array<var> checks;
                for (const auto& t : releaseTargets())
                {
                    auto c = obj();
                    put (c, "target", juce::String (t.name));
                    juce::StringArray lines;
                    for (const auto& s : releaseCheck (r.report, t))
                        lines.add (juce::String::fromUTF8 (s.c_str()));
                    put (c, "findings", lines);
                    checks.add (c);
                }
                put (d, "releaseCheck", checks);
            }
            log.step ("render " + name, d);
            return r.result.ok();
        }

        model::Track* trackStarting (model::Project& p, const char* prefix)
        {
            for (auto& t : p.tracks)
                if (juce::String::fromUTF8 (t.name.c_str()).startsWith (prefix))
                    return &t;
            return nullptr;
        }

        int channelOf (model::Project& p, const char* prefix)
        {
            const auto* t = trackStarting (p, prefix);
            return t != nullptr ? t->mixerChannel : -1;
        }

        model::Effect* addFx (model::Project& p, int channel, const char* type, std::initializer_list<std::pair<const char*, float>> params)
        {
            if (channel < 0 || p.addEffect (channel, type) == model::invalidId)
                return nullptr;
            auto& e = p.mixer[static_cast<size_t> (channel)].effects.back();
            for (const auto& [k, v] : params)
                e.params[k] = v;
            return &e;
        }
    }

    bool runQaSession (Studio& studio, const QaSessionArgs& a)
    {
        Log log;
        log.folder = a.out;
        a.out.createDirectory();
        put (log.root, "stems", a.stems.getFullPathName());

        // 1 New song with song info, as the New Song form does.
        model::SongInfo info;
        info[model::SongField::title] = a.title.toStdString();
        info[model::SongField::released] = "Single";
        info[model::SongField::key] = a.key.toStdString();
        info[model::SongField::dateRecorded] = a.date.toStdString();
        for (const auto& spec : model::songFields())
            if (spec.kind == model::SongFieldKind::person || spec.field == model::SongField::author)
                info[spec.field] = a.credit.toStdString();
        {
            auto d = obj();
            juce::StringArray problems;
            for (const auto& spec : model::songFields())
                if (const auto why = model::songFieldProblem (spec.field, info[spec.field]); ! why.empty())
                    problems.add (juce::String (spec.label) + ": " + juce::String::fromUTF8 (why.c_str()));
            put (d, "problems", problems);
            studio.newSong (false, info);
            put (d, "tracks", tracksInfo (studio.project()));
            put (d, "bpm", studio.project().bpm);
            log.step ("new song", d);
        }

        // 2 Import every stem as File > Import Audio does (a new track each).
        auto stems = a.stems.findChildFiles (juce::File::findFiles, false, "*.wav");
        stems.sort();
        {
            auto d = obj();
            juce::StringArray failed;
            for (const auto& f : stems)
                if (const auto r = studio.importAudio (f, 0.0); r.failed())
                    failed.add (f.getFileName() + ": " + juce::String (r.message()));
            auto& p = studio.project();
            put (d, "files", stems.size());
            put (d, "failed", failed);
            put (d, "tracks", tracksInfo (p));
            put (d, "mixer", mixerInfo (p));
            put (d, "contentEndSeconds", p.secondsAt (p.contentEndBeat()));
            put (d, "bpm", p.bpm);
            log.step ("import stems", d);
        }

        // 3 Typed tempo, as the transport's tempo box does.
        if (a.bpm > 0.0)
        {
            studio.checkpoint();
            studio.project().setTempo (a.bpm);   // what the transport's tempo box calls
            studio.changed();
            auto& p = studio.project();
            auto d = obj();
            put (d, "bpm", p.bpm);
            put (d, "contentEndSeconds", p.secondsAt (p.contentEndBeat()));
            auto fast = p;
            fast.setTempo (140.0);
            put (d, "contentEndSecondsAt140", fast.secondsAt (fast.contentEndBeat()));
            juce::Array<var> clips;
            for (const auto& t : p.tracks)
                for (const auto& c : t.clips)
                {
                    auto o = obj();
                    put (o, "track", juce::String::fromUTF8 (t.name.c_str()));
                    put (o, "lengthBeats", c.lengthBeats);
                    put (o, "lengthSeconds", p.secondsBetween (c.startBeat, c.startBeat + c.lengthBeats));
                    clips.add (o);
                }
            put (d, "clips", clips);
            log.step ("set tempo", d);
        }

        const auto base = studio.project();
        if (studio.saveTo (a.out.getChildFile ("01 imported.mssong")).failed())
            log.step ("save failed", obj());

        // 4 Unity mix and per-track stems, exact float: should null against the stem sum.
        {
            auto o = linear();
            render (log, base, "A1 unity mix.wav", o, "faders as imported, master effects off");
            o.stems = StemMode::tracks;
            o.stemNames = "{n} {name}";
            a.out.getChildFile ("A2 stems").createDirectory();
            render (log, base, "A2 stems/mix.wav", o, "per-track stems");
            auto fast = base;
            fast.setTempo (140.0);
            render (log, fast, "A3 unity mix at 140 BPM.wav", linear(), "same mix after a faster tempo; should null against A1");
        }

        // 5 Routing: vocal and drum groups, reverb and delay returns, bus level and mute.
        auto routed = base;
        int vocals = -1, drums = -1, reverb = -1, delay = -1;
        {
            auto d = obj();
            vocals = model::routing::routeToNewGroup (routed, { channelOf (routed, "0 "), channelOf (routed, "1 ") });
            drums = model::routing::routeToNewGroup (routed, { channelOf (routed, "2 "), channelOf (routed, "6 ") });
            put (d, "vocalBus", vocals);
            put (d, "drumBus", drums);
            put (d, "valid", vocals > 0 && drums > 0);
            if (vocals <= 0 || drums <= 0)
                std::fprintf (stderr, "[qa] FAIL: group buses were refused (mixer has %d channels); B results are not valid\n", static_cast<int> (routed.mixer.size()));
            put (d, "mixer", mixerInfo (routed));
            log.step ("route groups", d);
            render (log, routed, "B1 groups dry.wav", linear(), "vocals and drums through unity groups; should null against A1");

            auto muted = routed;
            if (vocals > 0) muted.mixer[static_cast<size_t> (vocals)].muted = true;
            render (log, muted, "B2 vocal bus muted.wav", linear(), "should equal stems 2-8 only");

            auto down = routed;
            if (vocals > 0) down.mixer[static_cast<size_t> (vocals)].volume *= 0.5f;
            render (log, down, "B3 vocal bus -6dB.wav", linear(), "vocal contribution 6.02 dB lower");

            auto fx = routed;
            reverb = model::routing::addEffectsBus (fx, "reverb", "Vocal reverb");
            delay = model::routing::addEffectsBus (fx, "delay", "Vocal delay");
            auto e = obj();
            put (e, "reverbBus", reverb);
            put (e, "delayBus", delay);
            put (e, "sendLead", model::routing::addSend (fx, channelOf (fx, "0 "), reverb, 0.5f));
            put (e, "sendBacking", model::routing::addSend (fx, channelOf (fx, "1 "), reverb, 0.5f));
            put (e, "sendLeadDelay", model::routing::addSend (fx, channelOf (fx, "0 "), delay, 0.3f));
            put (e, "loopRefused", ! model::routing::setOutput (fx, vocals, vocals));
            put (e, "mixer", mixerInfo (fx));
            log.step ("add returns", e);
            auto o = linear();
            o.tailSeconds = 3.0;
            render (log, fx, "B4 with returns.wav", o, "A1 plus reverb and delay returns, 3 s tail");
            o.stems = StemMode::buses;
            o.stemNames = "{n} {name}";
            a.out.getChildFile ("B5 bus stems").createDirectory();
            render (log, fx, "B5 bus stems/mix.wav", o, "per-bus stems; should sum to the mix");
            routed = fx;
        }

        // 6 Channel effects: EQ on the bass, compressor on the lead, saturator on the guitar.
        auto mixed = routed;
        {
            auto d = obj();
            put (d, "bassEq", addFx (mixed, channelOf (mixed, "3 "), "eq", { { "lowGain", 6.0f } }) != nullptr);
            put (d, "leadComp", addFx (mixed, channelOf (mixed, "0 "), "compressor", { { "threshold", -30.0f }, { "ratio", 6.0f }, { "attack", 5.0f }, { "release", 100.0f } }) != nullptr);
            put (d, "guitarHpf", addFx (mixed, channelOf (mixed, "4 "), "eq", { { "lowCut", 200.0f } }) != nullptr);
            put (d, "mixer", mixerInfo (mixed));
            log.step ("channel effects", d);
            auto o = linear();
            o.tailSeconds = 3.0;
            o.stems = StemMode::tracks;
            o.stemNames = "{n} {name}";
            a.out.getChildFile ("C1 fx stems").createDirectory();
            render (log, mixed, "C1 fx stems/mix.wav", o, "per-track stems with channel effects");
        }

        // 7 Co-producer: a local model adds an instrument (optional).
        if (a.model.isNotEmpty())
        {
            auto d = obj();
            assistant::LocalModelSettings s;
            s.model = a.model;
            assistant::LocalModelClient client (s);
            assistant::Conversation chat (assistant::Conversation::defaultSystemPrompt());
            juce::Array<var> activity;
            std::atomic<bool> cancel { false };
            auto copy = mixed;
            const auto before = copy.tracks.size();
            const auto prompt = juce::String ("This song is in D major at ") + juce::String (copy.bpm) +
                " BPM and lasts about 146 seconds. Add a soft pad instrument on its own new MIDI track that holds the chords "
                "D, Bm, G, A (one bar each, repeating) from bar 9 to bar 25. Keep it quiet under the vocals.";
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            std::atomic<bool> finished { false };
            std::thread watchdog ([&]
            {
                for (int i = 0; i < 900 && ! finished; ++i)   // 15 minutes at most
                    std::this_thread::sleep_for (std::chrono::seconds (1));
                if (! finished)
                    cancel = true;
            });
            const auto edits = chat.send (client, prompt,
                [&copy] (const juce::String& name, const juce::var& input) { return assistant::SongTools::run (copy, name, input, nullptr); },
                [&activity] (const assistant::Activity& act)
                {
                    if (act.kind == assistant::Activity::Kind::assistantTextDelta)
                        return;
                    auto o = obj();
                    put (o, "kind", static_cast<int> (act.kind));
                    put (o, "text", act.text.substring (0, 600));
                    activity.add (o);
                },
                cancel);
            finished = true;
            watchdog.join();
            put (d, "timedOut", cancel.load());
            put (d, "model", a.model);
            put (d, "prompt", prompt);
            put (d, "edits", edits);
            put (d, "seconds", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0);
            put (d, "activity", activity);
            put (d, "tracksAdded", static_cast<int> (copy.tracks.size() - before));
            put (d, "tracks", tracksInfo (copy));
            put (d, "mixer", mixerInfo (copy));
            log.step ("co-producer", d);
            if (copy.tracks.size() > before)
            {
                auto o = linear();
                o.tailSeconds = 3.0;
                o.stems = StemMode::tracks;
                o.stemNames = "{n} {name}";
                a.out.getChildFile ("D1 coproducer stems").createDirectory();
                render (log, copy, "D1 coproducer stems/mix.wav", o, "with the co-producer's instrument");
                mixed = copy;
            }
        }

        // 8 Master: the co-producer's streaming profile on the master, then the delivery files.
        {
            auto d = obj();
            auto r = assistant::SongTools::run (mixed, "set_master_profile", juce::JSON::parse ("{\"profile\":\"streaming_balanced\"}"), nullptr);
            put (d, "ok", r.ok);
            put (d, "summary", r.summary);
            put (d, "error", r.error);
            put (d, "mixer", mixerInfo (mixed));
            log.step ("master profile", d);

            ExportOptions o;
            o.bitDepth = 24;
            o.tailSeconds = 3.0;
            o.masterEffects = true;
            o.normalize = Normalize::off;
            render (log, mixed, "E1 master chain only 24bit.wav", o, "master chain, no normalizing");
            o.normalize = Normalize::loudness;
            o.targetLufs = -14.0f;
            o.ceilingDbtp = -1.0f;
            render (log, mixed, "E2 master -14 LUFS 24bit.wav", o, "master chain, loudness normalized to -14, ceiling -1 dBTP");
            o.format = ExportFormat::flac;
            render (log, mixed, "E3 master -14 LUFS.flac", o, "FLAC with song tags");
            auto tags = obj();
            for (const auto& [k, v] : readFlacTags (a.out.getChildFile ("E3 master -14 LUFS.flac")))
                put (tags, juce::Identifier (juce::String (k)), juce::String::fromUTF8 (v.c_str()));
            auto t = obj();
            put (t, "tags", tags);
            log.step ("flac tags", t);
        }

        // 9 The delivery master: the same chain, loudness reached with the limiter's input gain
        //   (not export normalizing) and the ceiling set so the true peak stays under -1 dBTP.
        {
            model::Effect* limiter = nullptr;
            for (auto& e : mixed.mixer[0].effects)
                if (e.type == "limiter" && ! e.bypassed)
                    limiter = &e;
            auto d = obj();
            if (limiter != nullptr)
            {
                limiter->params["ceiling"] = -1.5f;   // sample-peak limiter: leave room for inter-sample peaks
                ExportOptions o;
                o.bitDepth = 24;
                o.tailSeconds = 3.0;
                o.masterEffects = true;
                o.normalize = Normalize::off;
                juce::Array<var> passes;
                const auto probe = a.out.getChildFile ("F0 probe.wav");
                for (int pass = 0; pass < 4; ++pass)
                {
                    const auto r = exportSong (mixed, probe, o);
                    auto pv = obj();
                    put (pv, "inputGainDb", limiter->params["gain"]);
                    put (pv, "report", reportVar (r.report));
                    passes.add (pv);
                    if (! r.result.ok() || std::abs (r.report.integratedLufs + 14.0f) < 0.15f)
                        break;
                    limiter->params["gain"] = juce::jlimit (0.0f, 24.0f, limiter->params["gain"] + (-14.0f - r.report.integratedLufs));
                }
                probe.deleteFile();
                put (d, "passes", passes);
                put (d, "mixer", mixerInfo (mixed));
                log.step ("tune master", d);
                render (log, mixed, "F1 Door Half-Open master 24bit.wav", o, "delivery master: limiter input gain to -14 LUFS, ceiling -1.5 dBFS");
                o.format = ExportFormat::flac;
                render (log, mixed, "F2 Door Half-Open master.flac", o, "delivery master, FLAC with tags");
            }
            else
            {
                put (d, "error", "no limiter on the master");
                log.step ("tune master", d);
            }
        }

        const auto saved = saveProject (mixed, a.out.getChildFile ("02 mixed and mastered.mssong"));
        auto d = obj();
        put (d, "ok", saved.ok());
        log.step ("save", d);
        put (log.root, "done", true);
        log.flush();
        return true;
    }
}
