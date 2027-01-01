#include <ArticulationMapFile.h>
#include <ProjectFile.h>
#include <ms/model/Takes.h>
#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrDiodeCrush.h>
#include <ms/dsp/MrFabPi.h>
#include <ms/model/History.h>
#include <ms/model/Harmony.h>
#include <ms/model/Lyrics.h>
#include <ms/model/Takes.h>
#include <ms/model/Routing.h>
#include <ms/model/TrackGroups.h>
#include <ms/model/Arrangements.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Launch.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms;
using Catch::Approx;

TEST_CASE ("Songs survive a save and load round trip", "[songfile]")
{
    auto original = model::Project::createDemo();
    original.bpm = 101.5;
    original.timeSigNumerator = 6;
    original.timeSigDenominator = 8;
    original.addEffect (1, "plugin", "/plugins/Reverb ÄÖ.vst3");  // non-ASCII path
    const auto comp = original.addEffect (2, "compressor");
    original.findEffect (comp)->params["ratio"] = 6.0f;
    original.findEffect (comp)->sidechain = 1;
    original.findEffect (comp)->bypassed = true;
    original.mixer[3].sends = { { 5, 0.4f, true } };  // replaces the demo's reverb send
    original.mixer[4].output = 5;
    const auto drums = original.tracks.front().id;
    original.addAudioClip (drums, "/audio/take 1.wav", 8.0, 4.0);

    const auto json = app::projectToJson (original);
    model::Project loaded;
    const auto result = app::projectFromJson (json, loaded);
    REQUIRE (result.ok());

    CHECK (loaded.bpm == original.bpm);
    CHECK (loaded.timeSigNumerator == 6);
    CHECK (loaded.timeSigDenominator == 8);
    CHECK (loaded.instruments.size() == original.instruments.size());
    CHECK (loaded.patterns.size() == original.patterns.size());
    CHECK (loaded.tracks.size() == original.tracks.size());
    CHECK (loaded.mixer.size() == original.mixer.size());
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects.front().isPlugin());
    CHECK (loaded.mixer[1].effects.front().pluginPath == "/plugins/Reverb ÄÖ.vst3");
    REQUIRE (loaded.mixer[2].effects.size() == 1);
    const auto& c = loaded.mixer[2].effects.front();
    CHECK (c.type == "compressor");
    CHECK (c.params.at ("ratio") == 6.0f);
    CHECK (c.sidechain == 1);
    CHECK (c.bypassed);
    REQUIRE (loaded.mixer[3].sends.size() == 1);
    CHECK (loaded.mixer[3].sends[0].target == 5);
    CHECK (loaded.mixer[3].sends[0].level == 0.4f);
    CHECK (loaded.mixer[3].sends[0].preFader);
    CHECK (loaded.mixer[4].output == 5);
    CHECK (loaded.mixer[2].effects.front().id != model::invalidId);

    for (size_t i = 0; i < original.instruments.size(); ++i)
    {
        CHECK (loaded.instruments[i].id == original.instruments[i].id);
        CHECK (loaded.instruments[i].kind == original.instruments[i].kind);
        CHECK (loaded.instruments[i].preset == original.instruments[i].preset);
        CHECK (loaded.instruments[i].mixerChannel == original.instruments[i].mixerChannel);
    }

    for (size_t p = 0; p < original.patterns.size(); ++p)
    {
        CHECK (loaded.patterns[p].steps == original.patterns[p].steps);
        CHECK (loaded.patterns[p].notes.size() == original.patterns[p].notes.size());
    }

    const auto& clips = loaded.tracks.front().clips;
    CHECK (clips.size() == original.tracks.front().clips.size());
    CHECK (clips.back().kind == model::ClipKind::audio);
    CHECK (clips.back().audioFile == "/audio/take 1.wav");

    // New ids never collide with loaded ones.
    CHECK (loaded.peekNextId() > original.instruments.back().id);
}

TEST_CASE ("Bad song files are rejected with a reason", "[songfile]")
{
    model::Project p;
    CHECK (app::projectFromJson ("not json {", p).failed());
    CHECK (app::projectFromJson ("{\"format\": \"something-else\"}", p).failed());
    CHECK (app::projectFromJson ("{\"format\": \"music-studio-song\", \"version\": 999}", p).failed());
}

TEST_CASE ("Version 1 songs load their plugin inserts as effects", "[songfile]")
{
    const juce::String json = R"({"format":"music-studio-song","version":1,"nextId":"10","bpm":100,
        "mixer":[{"name":"Master","volume":1,"pan":0,"inserts":[]},
                 {"name":"Keys","volume":0.8,"pan":0,"inserts":["/fx/Verb.vst3"]}]})";
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixer.size() == 2);
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects[0].type == "plugin");
    CHECK (loaded.mixer[1].effects[0].pluginPath == "/fx/Verb.vst3");
    CHECK (loaded.mixer[1].output == 0);
}

TEST_CASE ("Routing outside the mixer falls back safely", "[songfile]")
{
    const juce::String json = R"({"format":"music-studio-song","version":2,"nextId":"10","bpm":100,
        "mixer":[{"name":"Master"},
                 {"name":"A","output":9,"sends":[{"target":0,"level":1},{"target":7,"level":1}],
                  "effects":[{"type":"compressor","sidechain":12,"params":{"ratio":"oops"}}]}]})";
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.mixer[1].output == 0);
    CHECK (loaded.mixer[1].sends.empty());
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects[0].sidechain == -1);
    CHECK (loaded.mixer[1].effects[0].params.empty());
}

TEST_CASE ("Track solo and order are saved", "[songfile]")
{
    auto original = model::Project::createDemo();
    const auto last = original.tracks.back().id;
    original.moveTrack (last, 0);
    original.tracks[1].solo = true;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.tracks.size() == original.tracks.size());
    CHECK (loaded.tracks[0].id == last);
    CHECK (loaded.tracks[1].solo);
    CHECK_FALSE (loaded.tracks[0].solo);
}

TEST_CASE ("Automation survives a save and load, with its effect found by position", "[songfile][automation]")
{
    auto original = model::Project::createDemo();
    REQUIRE (! original.automation.empty());   // the demo's high-cut sweep
    const auto first = original.addEffect (3, "saturator");
    const auto second = original.addEffect (3, "delay");
    (void) first;
    const auto mix = original.addAutomationLane (model::AutomationTarget::effectParam, 3, second, "mix");
    original.findLane (mix)->setPoint ({ 2.0, 0.1f });
    original.findLane (mix)->setPoint ({ 6.0, 0.6f });
    original.findLane (mix)->enabled = false;
    const auto pan = original.addAutomationLane (model::AutomationTarget::pan, 2);
    original.findLane (pan)->setPoint ({ 0.0, -0.5f, 0.25f });
    original.findLane (pan)->setPoint ({ 4.0, 0.5f });
    original.findLane (pan)->mode = model::AutomationMode::touch;
    original.findLane (pan)->rows = 2;
    original.findLane (pan)->height = 111;   // ADR-0224

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.automation.size() == original.automation.size());

    const auto& delayInLoaded = loaded.mixer[3].effects.back();
    const auto* l = loaded.findLaneFor (model::AutomationTarget::effectParam, 3, delayInLoaded.id, "mix");
    REQUIRE (l != nullptr);
    CHECK_FALSE (l->enabled);
    REQUIRE (l->points.size() == 2);
    CHECK (l->points[1].beat == 6.0);
    CHECK (l->points[1].value == 0.6f);
    REQUIRE (loaded.findLaneFor (model::AutomationTarget::pan, 2) != nullptr);
    CHECK (loaded.findLaneFor (model::AutomationTarget::pan, 2)->points[0].value == -0.5f);
    CHECK (loaded.findLaneFor (model::AutomationTarget::pan, 2)->points[0].curve == 0.25f);
    CHECK (loaded.findLaneFor (model::AutomationTarget::pan, 2)->points[1].curve == 0.0f);
    CHECK (loaded.findLaneFor (model::AutomationTarget::pan, 2)->mode == model::AutomationMode::touch);
    CHECK (loaded.findLaneFor (model::AutomationTarget::pan, 2)->rows == 2);
    CHECK (loaded.findLaneFor (model::AutomationTarget::pan, 2)->height == 111);
    CHECK (l->height == 0);
    CHECK (loaded.findLaneFor (model::AutomationTarget::effectParam, 3, delayInLoaded.id, "mix")->mode == model::AutomationMode::read);
}

TEST_CASE ("Bad automation in a file is dropped", "[songfile][automation]")
{
    const auto json = R"({ "format": "music-studio-song", "version": 3, "bpm": 120,
        "mixer": [ { "name": "Master" }, { "name": "A", "effects": [ { "type": "eq" } ] } ],
        "automation": [
            { "target": "volume", "channel": 7, "points": [[0, 1]] },
            { "target": "effect", "channel": 1, "effect": 4, "param": "mix", "points": [[0, 1]] },
            { "target": "wobble", "channel": 1, "points": [[0, 1]] },
            { "target": "pan", "channel": 1, "points": [[8, 0.5], [2, -0.5], ["x", 1], [4]] },
            { "target": "pan", "channel": 1, "points": [[0, 0]] }
        ] })";
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.automation.size() == 1);          // only the first valid pan lane
    const auto& lane = loaded.automation.front();
    REQUIRE (lane.points.size() == 2);                // malformed points skipped
    CHECK (lane.points[0].beat == 2.0);               // and sorted
}

TEST_CASE ("Songs from a newer version are refused", "[songfile]")
{
    model::Project loaded;
    CHECK (app::projectFromJson (R"({ "format": "music-studio-song", "version": 99 })", loaded).failed());
}

TEST_CASE ("Clip offsets and fades are saved", "[songfile][clips]")
{
    auto original = model::Project::createDemo();
    const auto drums = original.tracks.front().id;
    const auto audio = original.addAudioClip (drums, "/audio/take.wav", 40.0, 8.0);
    original.findClip (audio)->fadeInBeats = 1.5;
    original.findClip (audio)->fadeOutBeats = 2.0;
    original.findClip (audio)->gain = 0.5f;
    auto& first = original.tracks.front().clips.front();
    first.lengthBeats = 8.0;
    const auto right = original.splitClip (first.id, first.startBeat + 2.0);
    REQUIRE (right != model::invalidId);

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& clips = loaded.tracks.front().clips;
    const auto hasOffset = std::any_of (clips.begin(), clips.end(), [] (const model::Clip& c) { return c.patternOffsetBeats == 2.0; });
    CHECK (hasOffset);
    const auto it = std::find_if (clips.begin(), clips.end(), [] (const model::Clip& c) { return c.kind == model::ClipKind::audio; });
    REQUIRE (it != clips.end());
    CHECK (it->fadeInBeats == 1.5);
    CHECK (it->fadeOutBeats == 2.0);
    CHECK (it->gain == 0.5f);
}

TEST_CASE ("Clip colour, loop, fade shapes and crossfade are saved", "[songfile][clips]")
{
    auto original = model::Project::createDemo();
    const auto track = original.tracks.front().id;
    const auto audio = original.addAudioClip (track, "/audio/loop.wav", 40.0, 8.0);
    auto& c = *original.findClip (audio);
    c.loop = true;
    c.crossfade = false;
    c.fadeInBeats = 1.0;
    c.fadeOutBeats = 1.0;
    c.fadeInShape = model::FadeShape::sCurve;
    c.fadeOutShape = model::FadeShape::fast;
    c.colour = 0xff336699u;
    model::enableTempoMatch (c, 96.0);
    c.audioFile = "/audio/loop 96 to 120.wav";
    c.fittedBpm = 120.0;
    original.tracks.front().clips.front().colour = 0xffaa5500u;   // a pattern clip

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& clips = loaded.tracks.front().clips;
    const auto it = std::find_if (clips.begin(), clips.end(), [] (const model::Clip& x) { return x.kind == model::ClipKind::audio; });
    REQUIRE (it != clips.end());
    CHECK (it->loop);
    CHECK_FALSE (it->crossfade);
    CHECK (it->fadeInShape == model::FadeShape::sCurve);
    CHECK (it->fadeOutShape == model::FadeShape::fast);
    CHECK (it->colour == 0xff336699u);
    CHECK (it->sourceBpm == 96.0);
    CHECK (it->fittedBpm == 120.0);
    CHECK (it->tempoSourceFile == "/audio/loop.wav");
    CHECK (it->audioFile == "/audio/loop 96 to 120.wav");
    CHECK (clips.front().colour == 0xffaa5500u);

    // Older files: defaults.
    model::Project plain;
    REQUIRE (app::projectFromJson (app::projectToJson (model::Project::createDemo()), plain).ok());
    for (const auto& x : plain.tracks.front().clips)
    {
        CHECK (x.colour == 0u);
        CHECK_FALSE (x.loop);
        CHECK (x.crossfade);
    }
}

TEST_CASE ("Plugin state is saved with plugin instruments and effects", "[songfile][plugins]")
{
    model::Project original;
    original.addInstrument ("Synth", model::InstrumentKind::plugin, "/plugins/Synth.clap");
    original.instruments.back().pluginState = "TVN2MQAAgD4=";
    original.addInstrument ("Keys", model::InstrumentKind::synth);
    original.addEffect (1, "plugin", "/fx/Verb.vst3");
    original.mixer[1].effects.back().pluginState = "AAEC";
    original.addEffect (1, "eq");

    const auto json = app::projectToJson (original);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.instruments[0].pluginState == "TVN2MQAAgD4=");
    CHECK (loaded.instruments[1].pluginState.empty());
    CHECK (loaded.mixer[1].effects[0].pluginState == "AAEC");
    CHECK (loaded.mixer[1].effects[1].pluginState.empty());
    CHECK_FALSE (json.contains ("\"pluginState\": \"\""));

    // Anything that is not base64 text is dropped; the plugin then starts with its defaults.
    const juce::String bad = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,
        "instruments":[{"id":"1","name":"S","kind":"plugin","plugin":"/p.clap","pluginState":"<script>"},
                       {"id":"2","name":"T","kind":"plugin","plugin":"/p.clap","pluginState":42}],
        "mixer":[{"name":"Master"}]})";
    REQUIRE (app::projectFromJson (bad, loaded).ok());
    CHECK (loaded.instruments[0].pluginState.empty());
    CHECK (loaded.instruments[1].pluginState.empty());
}

TEST_CASE ("A frozen track stays frozen through a save and load", "[songfile][freeze]")
{
    auto original = model::Project::createDemo();
    auto& t = original.tracks[1];
    t.frozen = true;
    t.frozenStems = { { 2, "/music/Bass freeze ch2.wav", 8.0 }, { 3, "/music/Bass freeze ch3.wav", 8.0 } };
    t.frozenSignature = original.freezeSignature (t);
    REQUIRE (original.playsFrozen (t));

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& lt = loaded.tracks[1];
    CHECK (lt.frozen);
    REQUIRE (lt.frozenStems.size() == 2);
    CHECK (lt.frozenStems[1].channel == 3);
    CHECK (lt.frozenStems[1].file == "/music/Bass freeze ch3.wav");
    CHECK (lt.frozenStems[1].startBeat == 8.0);
    CHECK (lt.frozenSignature == t.frozenSignature);
    CHECK (loaded.playsFrozen (lt));
    CHECK_FALSE (loaded.tracks[0].frozen);

    // Bad stems are dropped; a freeze without stems is off.
    const juce::String bad = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,"mixer":[{"name":"Master"}],
        "tracks":[{"id":"1","name":"T","freeze":{"on":true,"signature":"ff","stems":[{"channel":"x","file":"/a.wav"},{"channel":1,"file":""},{"channel":1,"file":"/b.wav","start":-4}]}}]})";
    REQUIRE (app::projectFromJson (bad, loaded).ok());
    CHECK (loaded.tracks[0].frozenStems.empty());
    CHECK_FALSE (loaded.tracks[0].frozen);
}

TEST_CASE ("Take groups and their comp are saved", "[songfile][takes]")
{
    model::Project original;
    original.bpm = 100.0;
    const auto track = original.addTrack ("Vocals");
    std::vector<model::Take> takes (2);
    for (int i = 0; i < 2; ++i)
    {
        model::Clip c;
        c.kind = model::ClipKind::audio;
        c.audioFile = "/tmp/take" + std::to_string (i) + ".wav";
        c.startBeat = 4.0;
        c.lengthBeats = 8.0;
        takes[static_cast<size_t> (i)].name = "Take " + std::to_string (i + 1);
        takes[static_cast<size_t> (i)].clips.push_back (c);
    }
    const auto group = model::addTakes (original, track, 4.0, 12.0, takes);
    REQUIRE (model::setComp (original, track, group, 6.0, 8.0, model::findTakeGroup (original, track, group)->takes[0].id));

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& t = loaded.tracks.at (0);
    REQUIRE (t.takeGroups.size() == 1);
    const auto& g = t.takeGroups[0];
    REQUIRE (g.takes.size() == 2);
    CHECK (g.takes[1].name == "Take 2");
    REQUIRE (g.comp.size() == 3);
    CHECK (g.comp[1].takeId == g.takes[0].id);
    CHECK (g.comp[0].takeId == g.takes[1].id);
    // The comp pieces are rebuilt, not stored twice.
    CHECK (std::count_if (t.clips.begin(), t.clips.end(), [] (const auto& c) { return c.takeGroup != model::invalidId; }) == 3);
    CHECK (t.clips.size() == 3);
}

TEST_CASE ("Controller lanes survive a save and load", "[songfile][controls]")
{
    auto original = model::Project::createDemo();
    auto& pattern = original.patterns.front();
    const auto inst = original.instruments.front().id;
    pattern.controls[inst][1] = { { 0.0, 0.25f }, { 2.5, 1.0f } };
    pattern.controls[inst][model::pitchBendLane] = { { 1.0, 0.75f } };
    pattern.controls[inst][7] = {};   // empty lanes are not saved

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& lanes = loaded.findPattern (pattern.id)->controls.at (inst);
    CHECK (lanes.size() == 2);
    REQUIRE (lanes.at (1).size() == 2);
    CHECK (lanes.at (1)[1].beat == 2.5);
    CHECK (lanes.at (1)[1].value == 1.0f);
    CHECK (lanes.at (model::pitchBendLane)[0].value == 0.75f);
    CHECK (loaded.freezeSignature (loaded.tracks.front()) == original.freezeSignature (original.tracks.front()));
}

TEST_CASE ("Bad controller data in a file is dropped", "[songfile][controls]")
{
    auto song = model::Project::createDemo();
    const auto inst = song.instruments.front().id;
    auto json = app::projectToJson (song);
    // Hand-edit: a lane out of range, a malformed point and a value out of range.
    json = json.replace ("\"notes\"", "\"controls\": {\"" + juce::String (static_cast<juce::int64> (inst))
                         + "\": {\"300\": [[0, 1]], \"1\": [[1, 5], \"x\", [-2, 0.5]]}}, \"notes\"", false);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    for (const auto& p : loaded.patterns)
        if (const auto it = p.controls.find (inst); it != p.controls.end())
        {
            CHECK (it->second.count (300) == 0);
            REQUIRE (it->second.at (1).size() == 2);
            CHECK (it->second.at (1)[0].beat == 0.0);   // clamped from -2
            CHECK (it->second.at (1)[1].value == 1.0f);  // clamped from 5
        }
}

TEST_CASE ("General MIDI instruments keep their sound through a save and load", "[songfile][gm]")
{
    model::Project p;
    const auto piano = p.addInstrument ("Piano", model::InstrumentKind::soundfont);
    p.findInstrument (piano)->program = 4;
    const auto kit = p.addInstrument ("Kit", model::InstrumentKind::soundfont);
    p.findInstrument (kit)->bank = 128;
    p.findInstrument (kit)->program = 25;
    p.findInstrument (kit)->soundFont = "/sounds/Other kit.sf2";

    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (p), back).ok());
    const auto* a = back.findInstrument (piano);
    const auto* b = back.findInstrument (kit);
    REQUIRE (a != nullptr);
    REQUIRE (b != nullptr);
    CHECK (a->kind == model::InstrumentKind::soundfont);
    CHECK (a->bank == 0);
    CHECK (a->program == 4);
    CHECK (a->soundFont.empty());
    CHECK (b->bank == 128);
    CHECK (b->program == 25);
    CHECK (b->soundFont == "/sounds/Other kit.sf2");
}

TEST_CASE ("The looper's pads and settings survive a save and load", "[songfile][looper]")
{
    model::Project p;
    p.mixer.push_back ({ "Loops", 1.0f, 0.0f, false, false, {}, {}, 0 });
    p.looper.recordBars = 4;
    p.looper.quantize = model::LaunchQuantize::beat;
    auto& pad = p.looper.pads[3];
    pad.name = "Bass groove";
    pad.audioFile = "/loops/bass.wav";
    pad.lengthBeats = 8.0;
    pad.gain = 0.5f;
    pad.mixerChannel = 1;
    p.looper.pads[15].name = "Named but empty";

    const auto json = app::projectToJson (p);
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    CHECK (back.looper.recordBars == 4);
    CHECK (back.looper.quantize == model::LaunchQuantize::beat);
    const auto& b = back.looper.pads[3];
    CHECK (b.name == "Bass groove");
    CHECK (b.audioFile == "/loops/bass.wav");
    CHECK (b.lengthBeats == 8.0);
    CHECK (b.gain == 0.5f);
    CHECK (b.mixerChannel == 1);
    CHECK (back.looper.pads[15].name == "Named but empty");
    CHECK (back.looper.pads[0].empty());

    // A song without a looper writes no looper key.
    CHECK_FALSE (app::projectToJson (model::Project {}).contains ("\"looper\""));
}

TEST_CASE ("Bad looper data in a file is clamped or dropped", "[songfile][looper]")
{
    const juce::String json = R"({ "format": "music-studio-song", "version": 3, "bpm": 120,
        "mixer": [ { "name": "Master" } ],
        "looper": { "recordBars": 99, "quantize": "sometimes",
                    "pads": [ { "index": 40, "file": "/x.wav", "lengthBeats": 4 },
                              { "index": 1, "file": "/y.wav", "lengthBeats": -3, "gain": 9, "channel": 7 } ] } })";
    model::Project p;
    REQUIRE (app::projectFromJson (json, p).ok());
    CHECK (p.looper.recordBars == model::Looper::maxRecordBars);
    CHECK (p.looper.quantize == model::LaunchQuantize::bar);
    CHECK (p.looper.pads[1].audioFile == "/y.wav");
    CHECK (p.looper.pads[1].lengthBeats == 0.0);
    CHECK (p.looper.pads[1].empty());
    CHECK (p.looper.pads[1].gain == 2.0f);
    CHECK (p.looper.pads[1].mixerChannel == 0);
}

TEST_CASE ("Looper groups, one-shots, layers and options survive a save and load", "[songfile][looper]")
{
    model::Project p;
    p.looper.recordBars = 0;   // free length
    p.looper.quantize = model::LaunchQuantize::loop;
    p.looper.bankSize = 8;
    p.looper.hearInput = true;
    p.looper.capturePerformance = false;
    p.looper.firstLoopSetsTempo = true;
    auto& pad = p.looper.pads[2];
    pad.audioFile = "/loops/two.wav";
    pad.lengthBeats = 4.0;
    pad.group = 3;
    pad.oneShot = true;
    pad.undoLayers = { "/loops/base.wav", "/loops/one.wav" };
    pad.redoLayers = { "/loops/three.wav" };

    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (p), back).ok());
    CHECK (back.looper.recordBars == 0);
    CHECK (back.looper.quantize == model::LaunchQuantize::loop);
    CHECK (back.looper.bankSize == 8);
    CHECK (back.looper.hearInput);
    CHECK_FALSE (back.looper.capturePerformance);
    CHECK (back.looper.firstLoopSetsTempo);
    const auto& b = back.looper.pads[2];
    CHECK (b.group == 3);
    CHECK (b.oneShot);
    CHECK (b.undoLayers == pad.undoLayers);
    CHECK (b.redoLayers == pad.redoLayers);
    CHECK (back.looper.pads[0].group == 0);
    CHECK_FALSE (back.looper.pads[0].oneShot);

    // Old files (no new keys) keep today's defaults.
    model::Project old;
    REQUIRE (app::projectFromJson (R"({ "format": "music-studio-song", "version": 3, "bpm": 120,
        "mixer": [ { "name": "Master" } ], "looper": { "recordBars": 2, "pads": [] } })", old).ok());
    CHECK (old.looper.bankSize == 16);
    CHECK (old.looper.capturePerformance);
    CHECK_FALSE (old.looper.hearInput);
}

TEST_CASE ("Markers survive a save and load", "[songfile][markers]")
{
    model::Project p;
    p.addMarker (16.0, "Chorus");
    p.addMarker (0.0, "Intro \xc3\xa9");
    const auto json = app::projectToJson (p);
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    REQUIRE (back.markers.size() == 2);
    CHECK (back.markers[0].name == "Intro \xc3\xa9");
    CHECK (back.markers[0].beat == 0.0);
    CHECK (back.markers[1].name == "Chorus");
    CHECK (back.markers[1].beat == 16.0);
    CHECK (back.markers[0].id != back.markers[1].id);
    CHECK_FALSE (app::projectToJson (model::Project {}).contains ("\"markers\""));
}

TEST_CASE ("Track kinds and folders survive a save and load", "[songfile][tracks]")
{
    model::Project original;
    const auto folder = original.addTrack ("Drums bus", model::TrackKind::folder);
    const auto kick = original.addTrack ("Kick", model::TrackKind::audio);
    const auto bus = original.addTrack ("Bus 1", model::TrackKind::bus);
    REQUIRE (original.setTrackFolder (kick, folder));
    original.findTrack (folder)->collapsed = true;
    (void) bus;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.tracks.size() == 3);
    CHECK (loaded.tracks[0].kind == model::TrackKind::folder);
    CHECK (loaded.tracks[0].collapsed);
    CHECK (loaded.tracks[1].folder == loaded.tracks[0].id);
    CHECK (loaded.tracks[2].kind == model::TrackKind::bus);

    // Older songs have no kind: the clips decide (the demo's pattern tracks are MIDI).
    auto json = app::projectToJson (model::Project::createDemo());
    json = json.replace ("\"kind\": \"midi\"", "\"kindOld\": 1");
    model::Project old;
    REQUIRE (app::projectFromJson (json, old).ok());
    CHECK (old.tracks.front().kind == model::TrackKind::midi);

    // A folder link to something that is not a folder is dropped.
    auto bad = app::projectToJson (original).replace ("\"kind\": \"folder\"", "\"kind\": \"audio\"");
    model::Project fixed;
    REQUIRE (app::projectFromJson (bad, fixed).ok());
    CHECK (fixed.tracks[1].folder == model::invalidId);
}

TEST_CASE ("Tempo changes survive a save and load", "[songfile][tempo]")
{
    model::Project p;
    p.bpm = 128.0;
    REQUIRE (p.setTempoPoint (32.0, 96.5));
    REQUIRE (p.setTempoPoint (16.0, 140.0));
    const auto json = app::projectToJson (p);
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    REQUIRE (back.tempoPoints.size() == 2);
    CHECK (back.tempoPoints[0].beat == 16.0);
    CHECK (back.tempoPoints[0].bpm == 140.0);
    CHECK (back.tempoPoints[1].bpm == 96.5);
    CHECK_FALSE (app::projectToJson (model::Project {}).contains ("\"tempoPoints\""));

    // Bad points are dropped on load.
    model::Project bad;
    REQUIRE (app::projectFromJson (R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":120,"tempoPoints": [ { "beat": 0, "bpm": 90 }, { "beat": 8, "bpm": 60 } ] })", bad).ok());
    REQUIRE (bad.tempoPoints.size() == 1);
    CHECK (bad.tempoPoints[0].beat == 8.0);
}

TEST_CASE ("Program lanes, follow and MIDI channel survive a save and load", "[songfile][program]")
{
    model::Project p;
    const auto inst = p.addInstrument ("GM", model::InstrumentKind::soundfont);
    p.findInstrument (inst)->followProgramChanges = false;
    p.findInstrument (inst)->midiChannel = 16;
    const auto pat = p.addPattern ("A");
    p.findPattern (pat)->controls[inst][model::programLane] = { { 2.0, 40.0f / 127.0f } };
    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (p), back).ok());
    const auto* i = back.findInstrument (inst);
    REQUIRE (i != nullptr);
    CHECK_FALSE (i->followProgramChanges);
    CHECK (i->midiChannel == 16);
    const auto& lane = back.findPattern (pat)->controls.at (inst).at (model::programLane);
    REQUIRE (lane.size() == 1);
    CHECK (lane[0].beat == 2.0);
    CHECK (std::lround (lane[0].value * 127.0f) == 40);
}

TEST_CASE ("Mixer mono and plugin automation lanes survive a save and load", "[songfile][automation]")
{
    auto original = model::Project::createDemo();
    original.mixer[2].mono = true;
    const auto fx = original.addEffect (2, "plugin", "/plugins/Some Filter.clap");
    const auto lane = original.addAutomationLane (model::AutomationTarget::effectParam, 2, fx, "plugin:12");
    original.findLane (lane)->label = "Cutoff";
    original.findLane (lane)->setPoint ({ 0.0, 0.2f });

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    CHECK (loaded.mixer[2].mono);
    CHECK_FALSE (loaded.mixer[1].mono);
    const auto& pluginInLoaded = loaded.mixer[2].effects.back();
    const auto* l = loaded.findLaneFor (model::AutomationTarget::effectParam, 2, pluginInLoaded.id, "plugin:12");
    REQUIRE (l != nullptr);
    CHECK (l->label == "Cutoff");
    CHECK (l->points.front().value == 0.2f);
}

TEST_CASE ("Direct outputs, send mute and polarity, graph positions survive a save and load", "[songfile][routing]")
{
    auto original = model::Project::createDemo();
    original.mixer[1].directOut = 2;
    original.mixer[2].directOut = -1;
    original.mixer[3].graphX = 120.0f;
    original.mixer[3].graphY = 48.5f;
    original.mixer[4].sends.push_back ({ 5, 0.5f, false, true, true });

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    CHECK (loaded.mixer[1].directOut == 2);
    CHECK (loaded.mixer[2].directOut == -1);
    CHECK (loaded.mixer[5].directOut == 0);
    CHECK (loaded.mixer[3].graphX == 120.0f);
    CHECK (loaded.mixer[3].graphY == 48.5f);
    CHECK (loaded.mixer[5].graphX < 0.0f);
    REQUIRE_FALSE (loaded.mixer[4].sends.empty());
    CHECK (loaded.mixer[4].sends.back().muted);
    CHECK (loaded.mixer[4].sends.back().inverted);
}

TEST_CASE ("Co-producer chats are saved in the song file, outside the model", "[songfile][assistant]")
{
    const auto original = model::Project::createDemo();

    auto* chat = new juce::DynamicObject();
    chat->setProperty ("title", "Make a beat");
    chat->setProperty ("entries", juce::JSON::parse (R"([{ "kind": 0, "text": "Make a beat" }, { "kind": 1, "text": "Done." }])"));
    juce::Array<juce::var> chats { juce::var (chat) };
    auto* extras = new juce::DynamicObject();
    extras->setProperty ("assistantChats", chats);
    extras->setProperty ("bpm", 1.0);   // not an extra key: ignored, the model's value wins

    const auto json = app::projectToJson (original, juce::var (extras));
    model::Project loaded;
    juce::var found;
    REQUIRE (app::projectFromJson (json, loaded, &found).ok());

    CHECK (loaded.bpm == original.bpm);
    REQUIRE (found["assistantChats"].isArray());
    CHECK (found["assistantChats"].size() == 1);
    CHECK (found["assistantChats"][0]["title"].toString() == "Make a beat");
    CHECK (found["assistantChats"][0]["entries"][1]["text"].toString() == "Done.");
    CHECK (! found.hasProperty ("bpm"));

    // A song without chats has none, and old readers that pass no extras still load it.
    juce::var none;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded, &none).ok());
    CHECK (! none.hasProperty ("assistantChats"));
    REQUIRE (app::projectFromJson (json, loaded).ok());
}

TEST_CASE ("A track's input is saved, and odd values are clamped", "[songfile][inputs]")
{
    auto original = model::Project::createDemo();
    original.tracks[0].input = { 4, 1 };
    original.tracks[1].input = { 0, 0 };
    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    CHECK (loaded.tracks[0].input == model::TrackInput { 4, 1 });
    CHECK (loaded.tracks[1].input.none());
    CHECK (loaded.tracks[2].input == model::TrackInput {});

    auto json = app::projectToJson (original).replace ("\"channels\": 1", "\"channels\": 7").replace ("\"first\": 4", "\"first\": 900");
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.tracks[0].input.channels == 2);
    CHECK (loaded.tracks[0].input.first == model::TrackInput::maxInputs - 2);
}

TEST_CASE ("Song info is saved, loaded and checked", "[songfile][songinfo]")
{
    auto song = model::Project::createDemo();
    using F = model::SongField;
    song.info[F::title] = "Door Half-Open";
    song.info[F::author] = "Danyel OZ (Danielito C. Vizcayno)";
    song.info[F::released] = "Single";
    song.info[F::key] = "D";
    song.info[F::dateRecorded] = "2026-11-26";
    (void) model::fillEmptyPeople (song.info, "Danielito C. Vizcayño");   // non-ASCII survives

    const auto json = app::projectToJson (song);
    CHECK (json.contains ("\"songInfo\""));
    CHECK (json.contains ("\"dateRecorded\": \"2026-11-26\""));
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    CHECK (back.info == song.info);
    CHECK (model::isSongInfoComplete (back.info));

    // Songs from before song info have none, and still load.
    model::Project plain;
    CHECK_FALSE (app::projectToJson (plain).contains ("songInfo"));
    model::Project plainBack;
    REQUIRE (app::projectFromJson (app::projectToJson (plain), plainBack).ok());
    CHECK (plainBack.info.empty());

    // A hand-edited file cannot smuggle in a bad key, date or release type.
    auto edited = json.replace ("\"key\": \"D\"", "\"key\": \"Z\"").replace ("2026-11-26", "2026-02-31").replace ("\"Single\"", "\"Bootleg\"");
    model::Project fixed;
    REQUIRE (app::projectFromJson (edited, fixed).ok());
    CHECK (fixed.info[F::key].empty());
    CHECK (fixed.info[F::dateRecorded].empty());
    CHECK (fixed.info[F::released].empty());
    CHECK (fixed.info[F::title] == "Door Half-Open");
}

TEST_CASE ("Ten effects per channel survive a save and load; songs with fewer load as they were", "[songfile][mixer]")
{
    STATIC_REQUIRE (model::MixerChannel::maxEffects == 10);
    auto original = model::Project::createDemo();
    original.mixer[1].effects.clear();
    for (int i = 0; i < model::MixerChannel::maxEffects; ++i)
        REQUIRE (original.addEffect (1, i % 2 == 0 ? "eq" : "compressor") != model::invalidId);
    CHECK (original.addEffect (1, "eq") == model::invalidId);   // the eleventh is refused

    // Automation on the tenth slot is stored by position and must find it again.
    const auto tenth = original.mixer[1].effects.back().id;
    original.findEffect (tenth)->params["ratio"] = 3.0f;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.mixer[1].effects.size() == 10);
    CHECK (loaded.mixer[1].effects.back().type == "compressor");
    CHECK (loaded.mixer[1].effects.back().params.at ("ratio") == 3.0f);

    // A song from before this change (at most 8 inserts) loads unchanged.
    auto older = model::Project::createDemo();
    older.mixer[2].effects.clear();
    for (int i = 0; i < 8; ++i)
        older.addEffect (2, "delay");
    model::Project olderLoaded;
    REQUIRE (app::projectFromJson (app::projectToJson (older), olderLoaded).ok());
    CHECK (olderLoaded.mixer[2].effects.size() == 8);
}

TEST_CASE ("Muted notes and clips are saved", "[songfile]")
{
    auto original = model::Project::createDemo();
    const auto withNotes = std::find_if (original.patterns.begin(), original.patterns.end(),
                                         [] (const model::Pattern& p) { return ! p.notes.empty() && ! p.notes.begin()->second.empty(); });
    REQUIRE (withNotes != original.patterns.end());
    const auto index = static_cast<size_t> (withNotes - original.patterns.begin());
    auto& notes = withNotes->notes.begin()->second;
    notes.front().muted = true;
    original.tracks.front().clips.front().muted = true;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& loadedNotes = loaded.patterns[index].notes.begin()->second;
    CHECK (loadedNotes.front().muted);
    CHECK (loaded.tracks.front().clips.front().muted);
    CHECK (std::count_if (loadedNotes.begin(), loadedNotes.end(), [] (const model::Note& n) { return n.muted; }) == 1);
}

TEST_CASE ("Save new version numbers the file after the last one", "[songfile]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("ms-version-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
    dir.createDirectory();
    const auto song = dir.getChildFile ("My Song.mssong");
    song.replaceWithText ("{}");
    CHECK (app::nextVersionFile (song).getFileName() == "My Song_2.mssong");
    dir.getChildFile ("My Song_2.mssong").replaceWithText ("{}");
    CHECK (app::nextVersionFile (song).getFileName() == "My Song_3.mssong");
    CHECK (app::nextVersionFile (dir.getChildFile ("My Song_2.mssong")).getFileName() == "My Song_3.mssong");
    CHECK (app::nextVersionFile (dir.getChildFile ("Mix_v2_9.mssong")).getFileName() == "Mix_v2_10.mssong");
    dir.deleteRecursively();
}

TEST_CASE ("A sampler channel's file and settings, and solo, survive a save and load (ADR-0065)", "[songfile][sampler]")
{
    model::Project original;
    const auto id = original.addInstrument ("Vox chop", model::InstrumentKind::sampler);
    auto& s = original.findInstrument (id)->sampler;
    s.file = "/samples/vox chop.wav";
    s.rootKey = 57;
    s.pitch = -3.5f;
    s.attack = 0.01f;
    s.release = 0.4f;
    s.oneShot = false;
    s.reverse = true;
    s.cutGroup = 2;
    original.findInstrument (id)->solo = true;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto* inst = loaded.findInstrument (id);
    REQUIRE (inst != nullptr);
    CHECK (inst->kind == model::InstrumentKind::sampler);
    CHECK (inst->solo);
    CHECK (inst->sampler.file == s.file);
    CHECK (inst->sampler.rootKey == 57);
    CHECK (inst->sampler.pitch == -3.5f);
    CHECK (inst->sampler.attack == 0.01f);
    CHECK (inst->sampler.release == 0.4f);
    CHECK_FALSE (inst->sampler.oneShot);
    CHECK (inst->sampler.reverse);
    CHECK (inst->sampler.cutGroup == 2);

    // Other instruments carry no sampler block.
    model::Project plain;
    plain.addInstrument ("Kick", model::InstrumentKind::kick);
    CHECK_FALSE (app::projectToJson (plain).contains ("\"sampler\""));
}

TEST_CASE ("Per-note properties, colours, slides and portamento are saved only when set (ADR-0068)", "[songfile]")
{
    auto original = model::Project::createDemo();
    const auto withNotes = std::find_if (original.patterns.begin(), original.patterns.end(),
                                         [] (const model::Pattern& p) { return ! p.notes.empty() && p.notes.begin()->second.size() >= 2; });
    REQUIRE (withNotes != original.patterns.end());
    const auto index = static_cast<size_t> (withNotes - original.patterns.begin());
    auto& notes = withNotes->notes.begin()->second;
    auto& n = notes.front();
    n.pan = 0.25f;
    n.release = 0.9f;
    n.finePitch = 0.75f;
    n.modX = 0.1f;
    n.modY = 0.95f;
    n.group = 15;
    n.slide = true;
    n.porta = true;

    const auto json = app::projectToJson (original);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    const auto& back = loaded.patterns[index].notes.begin()->second;
    CHECK (back.front().pan == 0.25f);
    CHECK (back.front().release == 0.9f);
    CHECK (back.front().finePitch == 0.75f);
    CHECK (back.front().modX == 0.1f);
    CHECK (back.front().modY == 0.95f);
    CHECK (back.front().group == 15);
    CHECK (back.front().slide);
    CHECK (back.front().porta);
    CHECK_FALSE (model::hasNoteExpression (back[1]));   // untouched notes stay at the defaults

    // Untouched notes write none of the new keys, so the file reads the same in older builds.
    CHECK (json.contains ("\"group\": 15"));
    CHECK (json.indexOf ("\"modY\"") == json.lastIndexOf ("\"modY\""));
}

TEST_CASE ("The chord lane and its parts survive a save and load", "[songfile][chords]")
{
    namespace h = model::harmony;
    model::Project p;
    p.info[model::SongField::key] = "C";
    auto g = h::diatonic (4, 4);
    g.inversion = 1;
    g.shape = h::sus4 | h::flat9;
    g.voicing = static_cast<int> (h::Spread::drop2);
    h::placeChord (p, h::diatonic (0), 0.0, 4.0);
    h::placeChord (p, g, 4.0, 2.0);
    auto bb = h::borrowed (6, h::Borrow::parallel);
    bb.bass = 0;
    h::placeChord (p, bb, 6.0, 2.0);
    model::ChordSymbol e;
    e.secondaryOf = 5;
    e.notes = 4;
    h::placeChord (p, e, 8.0, 4.0);
    p.chordLaneShown = true;
    const auto keys = p.addInstrument ("Keys", model::InstrumentKind::synth);
    const auto pattern = h::writePart (p, keys, h::PartStyle::block);

    const auto json = app::projectToJson (p);
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    REQUIRE (back.chords.size() == 4);
    for (size_t i = 0; i < 4; ++i)
    {
        CHECK (back.chords[i].sameChord (p.chords[i]));
        CHECK (back.chords[i].beat == p.chords[i].beat);
        CHECK (back.chords[i].lengthBeats == p.chords[i].lengthBeats);
    }
    CHECK (h::chordName (back.chords[2], h::laneKey (back)) == "Bb/C");
    CHECK (back.chordLaneShown);
    REQUIRE (back.chordParts.size() == 1);
    CHECK (back.chordParts[0].pattern == pattern);
    CHECK (back.chordParts[0].signature == p.chordParts[0].signature);
    // The loaded part is still recognised as untouched: a chord edit rewrites it.
    back.chords[0].degree = 5;
    CHECK (h::updateParts (back).rewritten == 1);

    const auto plain = app::projectToJson (model::Project {});
    CHECK_FALSE (plain.contains ("\"chords\""));
    CHECK_FALSE (plain.contains ("chordLaneShown"));
}

TEST_CASE ("Bad chord values in a song file fall back to defaults", "[songfile][chords]")
{
    model::Project p;
    auto json = app::projectToJson (p);
    json = json.replaceFirstOccurrenceOf ("{", "{\"chords\": [{\"beat\": 0, \"length\": 4, \"degree\": 9, \"notes\": 99, \"bass\": 40, \"secondaryOf\": 0, \"voicing\": 7},"
                                             " {\"beat\": \"x\", \"length\": -1}, {\"beat\": 4, \"length\": 2, \"quality\": 3}],"
                                             " \"chordParts\": [{\"pattern\": \"777\", \"instrument\": \"778\"}],");
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    REQUIRE (back.chords.size() == 2);
    CHECK (back.chords[0].degree == 0);
    CHECK (back.chords[0].notes == 3);
    CHECK (back.chords[0].bass == -1);
    CHECK (back.chords[0].secondaryOf == -1);
    CHECK (back.chords[0].voicing == 0);
    CHECK (back.chords[1].quality == 3);
    CHECK (back.chordParts.empty());
}

TEST_CASE ("FL-style channel controls are saved, and older songs load at rest", "[songfile][mixer]")
{
    auto original = model::Project::createDemo();
    auto& m = original.mixer[2];
    m.effectsOn = false;
    m.eq.lowFreq = 80.0f;
    m.eq.lowGain = 2.5f;
    m.eq.midFreq = 350.0f;
    m.eq.midGain = -4.0f;
    m.eq.midWidth = 2.0f;
    m.eq.highFreq = 9000.0f;
    m.eq.highGain = 1.5f;
    m.invertPolarity = true;
    m.separation = -0.4f;
    m.swapSides = true;
    m.delayMs = 7.5f;
    m.dock = model::MixerDock::right;
    original.mixer[1].dock = model::MixerDock::left;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& l = loaded.mixer[2];
    CHECK_FALSE (l.effectsOn);
    CHECK (l.eq == m.eq);
    CHECK (l.invertPolarity);
    CHECK (l.separation == -0.4f);
    CHECK (l.swapSides);
    CHECK (l.delayMs == 7.5f);
    CHECK (l.dock == model::MixerDock::right);
    CHECK (loaded.mixer[1].dock == model::MixerDock::left);

    // Channels at rest write none of it, so songs stay readable by older builds.
    const auto plain = app::projectToJson (model::Project::createDemo());
    for (const auto* key : { "effectsOn", "\"eq\": {", "invertPolarity", "separation", "swapSides", "delayMs", "dock" })
        CHECK_FALSE (plain.contains (key));
    model::Project old;
    REQUIRE (app::projectFromJson (plain, old).ok());
    for (const auto& ch : old.mixer)
    {
        CHECK (ch.channelControlsAtRest());
        CHECK (ch.dock == model::MixerDock::middle);
    }

    // Out-of-range values are clamped on load.
    auto wild = app::projectToJson (original).replace ("\"separation\": -0.4", "\"separation\": -7").replace ("\"delayMs\": 7.5", "\"delayMs\": 99999");
    model::Project clamped;
    REQUIRE (app::projectFromJson (wild, clamped).ok());
    CHECK (clamped.mixer[2].separation == -1.0f);
    CHECK (clamped.mixer[2].delayMs == model::MixerChannel::maxDelayMs);
}

TEST_CASE ("A channel state file keeps a channel's sound without its routing", "[songfile][mixer]")
{
    auto song = model::Project::createDemo();
    auto& m = song.mixer[1];
    m.name = "Lead vox";
    m.volume = 0.6f;
    m.eq.midGain = -2.0f;
    m.separation = 0.25f;
    m.output = 3;
    m.sends = { { 4, 0.3f } };
    const auto comp = song.addEffect (1, "compressor");
    song.findEffect (comp)->params["ratio"] = 4.0f;
    song.findEffect (comp)->sidechain = 2;
    song.addEffect (1, "plugin", "/plugins/Verb.vst3");
    song.mixer[1].effects.back().pluginState = "AAEC";

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("ms-channel", app::channelStateExtension);
    REQUIRE (app::saveChannelState (song.mixer[1], file).ok());
    const auto text = file.loadFileAsString();
    CHECK_FALSE (text.contains ("\"sends\""));
    CHECK_FALSE (text.contains ("\"output\""));
    CHECK_FALSE (text.contains ("sidechain"));

    model::MixerChannel loaded;
    REQUIRE (app::loadChannelState (file, loaded).ok());
    CHECK (loaded.name == "Lead vox");
    CHECK (loaded.volume == 0.6f);
    CHECK (loaded.eq.midGain == -2.0f);
    CHECK (loaded.separation == 0.25f);
    CHECK (loaded.output == 0);
    CHECK (loaded.sends.empty());
    REQUIRE (loaded.effects.size() == song.mixer[1].effects.size());
    CHECK (loaded.effects[static_cast<size_t> (loaded.effects.size() - 2)].params.at ("ratio") == 4.0f);
    CHECK (loaded.effects[static_cast<size_t> (loaded.effects.size() - 2)].sidechain == -1);
    CHECK (loaded.effects.back().pluginState == "AAEC");

    const auto song2 = file.getSiblingFile ("not-a-channel.mschannel");
    REQUIRE (song2.replaceWithText ("{\"format\":\"something else\"}"));
    CHECK (app::loadChannelState (song2, loaded).failed());
    CHECK (app::loadChannelState (file.getSiblingFile ("missing.mschannel"), loaded).failed());
    file.deleteFile();
    song2.deleteFile();
}

TEST_CASE ("Arrangements, clip groups and track locks survive a save and load (ADR-0072)", "[songfile][arrangements]")
{
    model::Project song;
    const auto pat = song.addPattern ("Hook");
    const auto t = song.addTrack ("Hook", model::TrackKind::midi);
    const auto a = song.addPatternClip (t, pat, 0.0);
    const auto b = song.addPatternClip (t, pat, 4.0);
    (void) song.addPatternClip (t, pat, 8.0);
    REQUIRE (model::arrangements::group (song, { a, b }) != model::invalidId);
    REQUIRE (model::arrangements::setContentLock (song, t, true));
    song.addMarker (4.0, "Drop");
    (void) model::arrangements::add (song, "Radio edit", true);   // shown: the clone
    song.loopEndBeat = 8.0;
    (void) model::arrangements::add (song, "Sketch", false);
    REQUIRE (model::arrangements::switchTo (song, 1));

    const auto json = app::projectToJson (song);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (model::arrangements::names (loaded) == std::vector<std::string> { "Arrangement", "Radio edit", "Sketch" });
    CHECK (loaded.arrangementIndex == 1);
    CHECK (loaded.arrangementName == "Radio edit");
    CHECK (loaded.loopEndBeat == 8.0);
    REQUIRE (loaded.tracks.size() == 1);
    const auto& clips = loaded.tracks[0].clips;
    REQUIRE (clips.size() == 3);
    CHECK (clips[0].group != model::invalidId);
    CHECK (clips[0].group == clips[1].group);
    CHECK (clips[2].group == model::invalidId);
    CHECK (loaded.tracks[0].contentLock);
    CHECK (loaded.tracks[0].lockedPattern == pat);
    CHECK (loaded.markers.size() == 1);

    // The stored ones keep their clips, markers and fresh, unique ids.
    REQUIRE (loaded.otherArrangements.size() == 2);
    const auto& first = loaded.otherArrangements[0];
    REQUIRE (first.tracks.size() == 1);
    CHECK (first.tracks[0].clips.size() == 3);
    CHECK (first.tracks[0].clips[0].id != clips[0].id);
    CHECK (first.tracks[0].clips[0].group != clips[0].group);   // each arrangement its own groups
    CHECK (first.markers.size() == 1);
    CHECK (loaded.otherArrangements[1].tracks[0].clips.empty());
    const auto storedClip = first.tracks[0].clips[0].id;
    REQUIRE (model::arrangements::switchTo (loaded, 0));
    CHECK (loaded.findClip (storedClip) != nullptr);

    // A song with one arrangement writes none of the new keys.
    model::Project plain;
    CHECK_FALSE (app::projectToJson (plain).contains ("otherArrangements"));
}

TEST_CASE ("Key changes and transpose survive a save and load", "[songfile][chords][keys]")
{
    namespace h = model::harmony;
    model::Project p;
    p.info[model::SongField::key] = "C";
    REQUIRE (h::setKeyFrom (p, 32.0, *model::scale::parseSongKey ("D Dorian"), h::KeepMode::shape));
    REQUIRE (h::setKeyFrom (p, 64.0, *model::scale::parseSongKey ("Eb"), h::KeepMode::shape));
    p.transpose = -3;
    const auto json = app::projectToJson (p);
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    REQUIRE (back.keyChanges.size() == 2);
    CHECK (back.keyChanges[0].beat == 32.0);
    CHECK (back.keyChanges[0].key == "D Dorian");
    CHECK (back.keyChanges[1].key == "Eb");
    CHECK (h::keyAt (back, 40.0) == *model::scale::parseSongKey ("D Dorian"));
    CHECK (back.transpose == -3);

    const auto plain = app::projectToJson (model::Project {});
    CHECK_FALSE (plain.contains ("keyChanges"));
    CHECK_FALSE (plain.contains ("transpose"));
}

TEST_CASE ("Bad key changes and transpose values in a song file are dropped", "[songfile][keys]")
{
    model::Project p;
    auto json = app::projectToJson (p);
    json = json.replaceFirstOccurrenceOf ("{", "{\"keyChanges\": [{\"beat\": 0, \"key\": \"D\"}, {\"beat\": 8, \"key\": \"H minor\"},"
                                             " {\"beat\": 16, \"key\": \"F#m\"}, {\"beat\": 16, \"key\": \"G\"}, {\"beat\": \"x\", \"key\": \"A\"}],"
                                             " \"transpose\": 40,");
    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    REQUIRE (back.keyChanges.size() == 1);
    CHECK (back.keyChanges[0].key == "F#m");
    CHECK (back.transpose == model::Project::maxTranspose);
}

TEST_CASE ("The lyrics lane survives a save and load (ADR-0076)", "[songfile][lyrics]")
{
    model::Project p;
    (void) model::lyrics::placeLine (p, 0.0, 4.0, "I left the door half open");
    (void) model::lyrics::placeLine (p, 4.0, 8.0, "Caf\xc3\xa9 lights \"and\" rain");
    p.lyricsLaneShown = true;
    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (p), back).ok());
    REQUIRE (back.lyrics.size() == 2);
    CHECK (back.lyrics[1].text == "Caf\xc3\xa9 lights \"and\" rain");
    CHECK (back.lyrics[1].lengthBeats == 8.0);
    CHECK (back.lyricsLaneShown);
    const auto plain = app::projectToJson (model::Project {});
    CHECK_FALSE (plain.contains ("\"lyrics\""));
    CHECK_FALSE (plain.contains ("lyricsLaneShown"));

    auto json = app::projectToJson (model::Project {});
    json = json.replaceFirstOccurrenceOf ("{", "{\"lyrics\": [{\"beat\": \"x\", \"text\": \"a\"}, {\"beat\": 0, \"length\": -2, \"text\": \"b\"}, {\"beat\": 0, \"length\": 4, \"text\": 5}],");
    model::Project bad;
    REQUIRE (app::projectFromJson (json, bad).ok());
    REQUIRE (bad.lyrics.size() == 1);
    CHECK (bad.lyrics[0].text == "5");
}

TEST_CASE ("Automation clips and their curves survive a save and load", "[songfile][autoclips]")
{
    auto original = model::Project::createDemo();
    const auto fx = original.addEffect (2, "compressor");
    model::AutomationLane control;
    control.target = model::AutomationTarget::effectParam;
    control.channel = 2;
    control.effectId = fx;
    control.param = "ratio";
    const auto curve = model::autoclips::create (original, control, "Squash", 8.0,
                                                 { { 0.0, 2.0f, 0.0f }, { 4.0, 8.0f, 0.5f }, { 8.0, 2.0f, 0.0f } });
    REQUIRE (curve != model::invalidId);
    const auto track = model::autoclips::trackNamed (original, "Automation");
    const auto clip = model::autoclips::place (original, track, curve, 16.0);
    original.findClip (clip)->patternOffsetBeats = 2.0;
    original.findClip (clip)->muted = true;
    // A curve on a removed channel keeps its clip but drives nothing.
    model::AutomationLane pan;
    pan.target = model::AutomationTarget::pan;
    pan.channel = 3;
    const auto orphan = model::autoclips::create (original, pan, "Orphan", 4.0, { { 0.0, -1.0f, 0.0f } });
    original.findAutomationClip (orphan)->channel = -1;
    model::autoclips::place (original, track, orphan, 0.0);

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.automationClips.size() == 2);
    const auto* a = loaded.findAutomationClip (curve);
    REQUIRE (a != nullptr);
    CHECK (a->name == "Squash");
    CHECK (a->target == model::AutomationTarget::effectParam);
    CHECK (a->channel == 2);
    CHECK (a->param == "ratio");
    const auto* fxLoaded = loaded.findEffect (a->effectId);
    REQUIRE (fxLoaded != nullptr);
    CHECK (fxLoaded->type == "compressor");
    CHECK (a->lengthBeats == 8.0);
    REQUIRE (a->points.size() == 3);
    CHECK (std::abs (a->points[1].curve - 0.5f) < 1.0e-6f);
    CHECK (loaded.findAutomationClip (orphan)->channel == -1);

    const auto* t = loaded.findTrack (track);
    REQUIRE (t != nullptr);
    REQUIRE (t->clips.size() == 2);
    const auto& c = t->clips[0].automationId == curve ? t->clips[0] : t->clips[1];
    CHECK (c.kind == model::ClipKind::automation);
    CHECK (c.startBeat == 16.0);
    CHECK (c.patternOffsetBeats == 2.0);
    CHECK (c.muted);
    CHECK (loaded.peekNextId() > std::max (curve, orphan));
}

TEST_CASE ("Automation clips whose curve is missing are dropped on load", "[songfile][autoclips]")
{
    auto original = model::Project::createDemo();
    model::AutomationLane vol;
    vol.target = model::AutomationTarget::volume;
    vol.channel = 1;
    const auto curve = model::autoclips::create (original, vol, "Fade", 4.0, { { 0.0, 1.0f, 0.0f } });
    const auto track = original.tracks.front().id;
    model::autoclips::place (original, track, curve, 0.0);
    const auto clipsBefore = original.findTrack (track)->clips.size();
    original.automationClips.clear();   // as if the curve list were cut from the file

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    CHECK (loaded.findTrack (track)->clips.size() == clipsBefore - 1);
}

TEST_CASE ("Clip launcher slots and settings survive a save and load", "[songfile][launch]")
{
    auto original = model::Project::createDemo();
    REQUIRE (model::launch::fillSlots (original) > 0);
    original.launchSync = model::LaunchQuantize::beat;
    original.keepPerformance = false;
    const auto& first = std::find_if (original.tracks.begin(), original.tracks.end(),
                                      [] (const model::Track& t) { return ! t.launchSlots.empty(); });
    REQUIRE (first != original.tracks.end());
    const auto trackId = first->id;
    const auto slots = first->launchSlots;
    // A slot whose pattern is gone is dropped when the song opens.
    auto broken = slots.begin()->second;
    broken.patternId = 999999;
    broken.kind = model::ClipKind::pattern;
    first->launchSlots[7] = broken;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    CHECK (loaded.launchSync == model::LaunchQuantize::beat);
    CHECK_FALSE (loaded.keepPerformance);
    const auto* t = loaded.findTrack (trackId);
    REQUIRE (t != nullptr);
    REQUIRE (t->launchSlots.size() == slots.size());
    for (const auto& [index, c] : slots)
    {
        REQUIRE (t->launchSlots.count (index) == 1);
        const auto& l = t->launchSlots.at (index);
        CHECK (l.kind == c.kind);
        CHECK (l.patternId == c.patternId);
        CHECK (l.audioFile == c.audioFile);
        CHECK (std::abs (l.lengthBeats - c.lengthBeats) < 1.0e-9);
        CHECK (l.id != model::invalidId);
    }
    CHECK (t->launchSlots.count (7) == 0);

    model::Project plain;
    REQUIRE (app::projectFromJson (app::projectToJson (model::Project::createDemo()), plain).ok());
    CHECK (plain.launchSync == model::LaunchQuantize::bar);
    CHECK (plain.keepPerformance);
}

TEST_CASE ("Track heights survive a save and load and stay in range (ADR-0087)", "[songfile][tracks]")
{
    auto original = model::Project::createDemo();
    REQUIRE (original.tracks.size() >= 2);
    original.tracks[0].height = model::trackHeightLarge;
    original.tracks[1].height = 0;   // normal: not written
    const auto json = app::projectToJson (original);

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.tracks[0].height == model::trackHeightLarge);
    CHECK (loaded.tracks[1].height == 0);
    CHECK (model::trackRowHeight (loaded.tracks[1]) == model::trackHeightNormal);

    model::Track t;
    t.height = 5;
    CHECK (model::trackRowHeight (t) == model::trackHeightMin);
    t.height = 9000;
    CHECK (model::trackRowHeight (t) == model::trackHeightMax);
}

TEST_CASE ("An audio clip's processing list survives a save and load (ADR-0087)", "[songfile][audioedit]")
{
    model::Project original;
    original.tracks.clear();
    const auto track = original.addTrack ("Vocal", model::TrackKind::audio);
    const auto clip = original.addAudioClip (track, "/audio/vocal.wav", 0.0, 8.0);
    original.findClip (clip)->noteProcessing ("Normalize -1 dB");
    original.findClip (clip)->noteProcessing ("Gain +6 dB");

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.tracks.size() == 1);
    REQUIRE (loaded.tracks[0].clips.size() == 1);
    const auto* c = &loaded.tracks[0].clips[0];
    CHECK (c->processing == std::vector<std::string> { "Normalize -1 dB", "Gain +6 dB" });
}

TEST_CASE ("Effect editor window positions survive a save and load (ADR-0088)", "[songfile][effects]")
{
    auto original = model::Project::createDemo();
    const auto fx = original.addEffect (1, "reverb");
    original.findEffect (fx)->windowX = 640;
    original.findEffect (fx)->windowY = 120;
    const auto other = original.addEffect (1, "delay");   // never opened: not written

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    const auto& effects = loaded.mixer[1].effects;
    REQUIRE (effects.size() >= 2);
    const auto& reverb = effects[effects.size() - 2];
    const auto& delay = effects.back();
    CHECK (reverb.type == "reverb");
    CHECK (reverb.windowX == 640);
    CHECK (reverb.windowY == 120);
    CHECK (delay.windowX == -1);
    (void) other;
}

TEST_CASE ("A record track survives a save and load (ADR-0089)", "[songfile][record]")
{
    model::Project original;
    original.tracks.clear();
    const auto plain = original.addTrack ("Vocal", model::TrackKind::audio);
    (void) model::routing::addRecordTrack (original);
    const auto json = app::projectToJson (original);

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.tracks.size() == 2);
    CHECK_FALSE (loaded.tracks[0].recordTrack);
    CHECK (loaded.tracks[1].recordTrack);
    CHECK (loaded.tracks[1].armed);
    (void) plain;
}

TEST_CASE ("Track groups survive a save and load (ADR-0090)", "[songfile][groups]")
{
    model::Project original;
    original.tracks.clear();
    const auto a = original.addTrack ("Kick in");
    const auto b = original.addTrack ("Snare top");
    model::groups::Options o;
    o.name = "Drums";
    o.linkEdits = false;
    const auto g = model::groups::create (original, { a, b }, o);
    REQUIRE (g != model::invalidId);
    const auto json = app::projectToJson (original);

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.trackGroups.size() == 1);
    CHECK (loaded.trackGroups[0] == original.trackGroups[0]);
    CHECK (loaded.findTrack (a)->group == g);
    CHECK (loaded.findTrack (b)->group == g);
}

TEST_CASE ("Lane trim, Off and Trim modes and folded lanes survive a save and load (ADR-0091)", "[songfile][automation]")
{
    model::Project original;
    original.tracks.clear();
    const auto t = original.addTrack ("Vocal");
    original.findTrack (t)->lanesHidden = true;
    model::AutomationLane l;
    l.id = original.newId();
    l.channel = 0;
    l.mode = model::AutomationMode::trim;
    l.trim = -3.5f;
    l.setPoint ({ 0.0, 0.8f });
    original.automation.push_back (l);
    auto off = l;
    off.id = original.newId();
    off.target = model::AutomationTarget::pan;
    off.channel = model::routing::giveTrackChannel (original, t);
    REQUIRE (off.channel > 0);
    off.mode = model::AutomationMode::off;
    off.trim = 0.0f;
    original.automation.push_back (off);
    const auto json = app::projectToJson (original);

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.automation.size() == 2);
    CHECK (loaded.automation[0].mode == model::AutomationMode::trim);
    CHECK (loaded.automation[0].trim == -3.5f);
    CHECK (loaded.automation[1].mode == model::AutomationMode::off);
    CHECK (loaded.findTrack (t)->lanesHidden);
}

namespace
{
    // The owner's articulation_map.json example (ADR-0106), as sent.
    const char* const ownersMap = R"({
  "schemaVersion": "1.0",
  "instrument": "Orchestral_Strings_Section",
  "universalRemoteOctave": "C0",
  "groups": [ { "id": "technique", "exclusive": true }, { "id": "color", "exclusive": false } ],
  "articulations": [
    { "canonicalId": "strings.legato", "label": "Legato", "group": "technique", "scope": "direction", "color": "#5EB1F6",
      "remoteTrigger": "D0", "timingOffsetMs": -75, "midi2AttributeId": 1, "fallbackCanonicalId": "strings.sustain",
      "activationSequence": [ { "type": "cc", "cc": 32, "value": 20 }, { "type": "note", "pitch": "C-1", "velocity": 100 } ],
      "offSequence": [], "modifiers": { "channel": 1, "velocityScale": 1.0, "lengthPercent": 102 } },
    { "canonicalId": "strings.con_sordino", "label": "Con Sordino", "group": "color", "scope": "direction", "color": "#A689F7",
      "remoteTrigger": "C#1", "timingOffsetMs": 0,
      "activationSequence": [ { "type": "cc", "cc": 68, "value": 127 } ],
      "offSequence": [ { "type": "cc", "cc": 68, "value": 0 } ] }
  ]
})";
}

TEST_CASE ("Articulation maps, note articulations and learnt fallbacks round-trip (ADR-0106)", "[songfile][articulation]")
{
    model::Project p;
    const auto inst = p.addInstrument ("Strings", model::InstrumentKind::plugin, "strings.clap");
    juce::StringArray problems;
    const auto map = app::articulationMaps::parse (ownersMap, problems);
    INFO (problems.joinIntoString ("\n"));
    REQUIRE (map);
    CHECK (problems.isEmpty());
    p.instruments.back().articulationMap = *map;
    app::articulationMaps::learnFallbacks (*map, p.articulationFallbacks);
    const auto pattern = p.addPattern ("A");
    model::Note n;
    n.articulation = "strings.legato";
    n.articulationAddOns = std::vector<std::string> { "strings.con_sordino" };
    p.addNote (pattern, inst, n);
    model::Note plain;
    plain.startBeat = 1.0;
    p.addNote (pattern, inst, plain);

    const auto text = app::projectToJson (p);
    model::Project back;
    REQUIRE_FALSE (app::projectFromJson (text, back).failed());
    REQUIRE (back.instruments.back().articulationMap);
    CHECK (*back.instruments.back().articulationMap == *map);
    CHECK (back.articulationFallbacks == p.articulationFallbacks);
    const auto& notes = back.findPattern (pattern)->notes.at (inst);
    REQUIRE (notes.size() == 2);
    CHECK (notes[0].articulation == "strings.legato");
    REQUIRE (notes[0].articulationAddOns);
    CHECK (*notes[0].articulationAddOns == std::vector<std::string> { "strings.con_sordino" });
    CHECK (notes[1].articulation.empty());
    CHECK_FALSE (notes[1].articulationAddOns);
    CHECK_FALSE (text.contains ("\"artAdd\": []"));
}

TEST_CASE ("The owner's articulation map reads as written (ADR-0106)", "[songfile][articulation]")
{
    juce::StringArray problems;
    const auto map = app::articulationMaps::parse (ownersMap, problems);
    REQUIRE (map);
    CHECK (map->name == "Orchestral_Strings_Section");
    REQUIRE (map->articulations.size() == 2);
    const auto* legato = map->find ("strings.legato");
    REQUIRE (legato != nullptr);
    CHECK (legato->timingOffsetMs == -75.0);
    CHECK (legato->fallback == "strings.sustain");
    CHECK (legato->midi2Attribute == 1);
    REQUIRE (legato->on.size() == 2);
    CHECK (legato->on[1].kind == model::articulation::Step::Kind::note);
    CHECK (legato->on[1].number == 0);   // C-1
    CHECK (legato->lengthPercent == 102.0f);
    CHECK (map->isAddOn ("strings.con_sordino"));
    CHECK_FALSE (map->isAddOn ("strings.legato"));

    // Bad steps are left out and named; a file that is not a map is refused.
    juce::StringArray bad;
    const auto partial = app::articulationMaps::parse (
        R"({"instrument":"X","articulations":[{"canonicalId":"a","activationSequence":[{"type":"note","pitch":"H9"},{"type":"cc","cc":1,"value":5}]},{"label":"no id"}]})", bad);
    REQUIRE (partial);
    CHECK (partial->articulations.size() == 1);
    CHECK (partial->articulations[0].on.size() == 1);
    CHECK (bad.size() == 2);
    juce::StringArray none;
    CHECK_FALSE (app::articulationMaps::parse ("[1,2]", none));
    CHECK (none.size() == 1);
}

TEST_CASE ("Effect windowScale round-trips, omits default, and clamps out-of-range values (ADR-0123)", "[songfile][effects]")
{
    model::Project original;
    const auto idA = original.addEffect (0, "mrToneEq");
    const auto idB = original.addEffect (0, "mrToneEq");
    auto* a = original.findEffect (idA);
    auto* b = original.findEffect (idB);
    REQUIRE (a != nullptr);
    REQUIRE (b != nullptr);
    a->windowScale = 1.45f;
    a->params["lowGain"] = 4.5f;
    a->params["input"] = 8.0f;
    b->windowScale = 0.0f;   // unset default: omitted from JSON

    const auto json = app::projectToJson (original);
    CHECK (json.contains ("\"windowScale\""));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixer[0].effects.size() == 2);
    CHECK (loaded.mixer[0].effects[0].type == "mrToneEq");
    CHECK (loaded.mixer[0].effects[0].windowScale == Catch::Approx (1.45f).margin (0.001f));
    CHECK (loaded.mixer[0].effects[0].params.at ("lowGain") == Catch::Approx (4.5f));
    CHECK (loaded.mixer[0].effects[0].params.at ("input") == Catch::Approx (8.0f));
    CHECK (loaded.mixer[0].effects[1].windowScale == 0.0f);

    // Out-of-range scales in hand-edited song files clamp cleanly to 0.5..2.0.
    const auto clampedJson = json.replace ("1.45", "5.0");
    model::Project clamped;
    REQUIRE (app::projectFromJson (clampedJson, clamped).ok());
    CHECK (clamped.mixer[0].effects[0].windowScale == Catch::Approx (2.0f));
}

TEST_CASE ("PanLaw and VCA faders round-trip and omit defaults cleanly (ADR-0128)", "[songfile][vca][panlaw]")
{
    model::Project empty;
    const auto defaultJson = app::projectToJson (empty);
    CHECK_FALSE (defaultJson.contains ("\"panLaw\""));
    CHECK_FALSE (defaultJson.contains ("\"vcas\""));

    model::Project original;
    original.mixer.resize (6);
    original.panLaw = model::PanLaw::compensated4_5dB;
    const auto drumsVca = original.addVca ("Drums VCA", { 1, 2, 3, 2, 0 });   // 0 (Master) and dup 2 ignored
    REQUIRE (drumsVca != 0);
    auto* v1 = original.findVca (drumsVca);
    REQUIRE (v1 != nullptr);
    CHECK (v1->channels == std::vector<int> { 1, 2, 3 });
    v1->gain = 0.72f;
    v1->muted = false;

    const auto bandVca = original.addVca ("All Band", { 2, 4 });
    REQUIRE (bandVca != 0);
    original.findVca (bandVca)->gain = 0.5f;

    CHECK (original.vcaGainForChannel (1) == Catch::Approx (0.72f));
    CHECK (original.vcaGainForChannel (2) == Catch::Approx (0.72f * 0.5f));   // stacked multiplicatively
    CHECK (original.vcaGainForChannel (0) == Catch::Approx (1.0f));           // Master never VCA-scaled

    original.findVca (bandVca)->muted = true;
    CHECK (original.vcaGainForChannel (2) == Catch::Approx (0.0f));           // muted VCA pulls member to 0
    CHECK_FALSE (original.vcaMutesChannel (1));
    CHECK (original.vcaMutesChannel (2));
    CHECK (original.vcaMutesChannel (4));

    const auto json = app::projectToJson (original);
    CHECK (json.contains ("\"panLaw\""));
    CHECK (json.contains ("compensated4_5dB"));
    CHECK (json.contains ("\"vcas\""));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.panLaw == model::PanLaw::compensated4_5dB);
    REQUIRE (loaded.vcas.size() == 2);
    CHECK (loaded.vcas[0].id == drumsVca);
    CHECK (loaded.vcas[0].name == "Drums VCA");
    CHECK (loaded.vcas[0].gain == Catch::Approx (0.72f));
    CHECK_FALSE (loaded.vcas[0].muted);
    CHECK (loaded.vcas[0].channels == std::vector<int> { 1, 2, 3 });
    CHECK (loaded.vcas[1].id == bandVca);
    CHECK (loaded.vcas[1].muted);
    CHECK (loaded.vcas[1].channels == std::vector<int> { 2, 4 });

    // nextId stays strictly above loaded VCA ids so adding another VCA never collides.
    const auto third = loaded.addVca ("Vox VCA", { 5 });
    CHECK (third > drumsVca);
    CHECK (third > bandVca);
    CHECK (loaded.removeVca (drumsVca));
    CHECK (loaded.vcas.size() == 2);
    CHECK_FALSE (loaded.removeVca (drumsVca));
}

TEST_CASE ("SharedBlob pluginState shares storage on Project copy and detaches on write (ADR-0128)", "[songfile][cow]")
{
    model::Project p1;
    p1.mixer.resize (2);
    const auto fxId = p1.addEffect (1, "plugin", "/plugins/Test.vst3");
    const auto instId = p1.addInstrument ("Synth", model::InstrumentKind::plugin);
    REQUIRE (p1.findEffect (fxId) != nullptr);
    REQUIRE (p1.findInstrument (instId) != nullptr);
    const std::string payload (64 * 1024, 'A');
    p1.findEffect (fxId)->pluginState = payload;
    p1.findInstrument (instId)->pluginState = std::string (32 * 1024, 'B');

    // Undo-stack copy: O(1) shared_ptr copy, zero heap copy of the 96 KB payloads.
    model::Project p2 = p1;
    CHECK (p1.findEffect (fxId)->pluginState.sharesStorageWith (p2.findEffect (fxId)->pluginState));
    CHECK (p1.findInstrument (instId)->pluginState.sharesStorageWith (p2.findInstrument (instId)->pluginState));
    CHECK (p2.findEffect (fxId)->pluginState == payload);

    // Mutating p2 detaches cleanly without touching p1.
    p2.findEffect (fxId)->pluginState = std::string ("changed");
    CHECK_FALSE (p1.findEffect (fxId)->pluginState.sharesStorageWith (p2.findEffect (fxId)->pluginState));
    CHECK (p1.findEffect (fxId)->pluginState == payload);
    CHECK (p2.findEffect (fxId)->pluginState == "changed");

    // Identical content still compares equal even with separate storage.
    model::SharedBlob copyBlob (payload);
    CHECK_FALSE (copyBlob.sharesStorageWith (p1.findEffect (fxId)->pluginState));
    CHECK (copyBlob == p1.findEffect (fxId)->pluginState);
}

TEST_CASE ("saveProject writes folder-local media as relative paths so moving a project folder stays portable (ADR-0128)", "[songfile][portable]")
{
    struct ScopedDir
    {
        juce::File dir;
        ScopedDir()
        {
            dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("ms-portable-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            dir.createDirectory();
        }
        ~ScopedDir() { dir.deleteRecursively(); }
    };

    ScopedDir tmp;
    const auto songDir = tmp.dir.getChildFile ("My Track");
    const auto stemsDir = songDir.getChildFile ("Stems");
    const auto externalDir = tmp.dir.getChildFile ("External Library");
    REQUIRE (stemsDir.createDirectory());
    REQUIRE (externalDir.createDirectory());

    const auto localStem = stemsDir.getChildFile ("vox.wav");
    const auto externalSample = externalDir.getChildFile ("snare.wav");
    REQUIRE (localStem.replaceWithText ("RIFF local vox"));
    REQUIRE (externalSample.replaceWithText ("RIFF external snare"));

    model::Project original;
    const auto voxTrack = original.addTrack ("Vox");
    original.addAudioClip (voxTrack, localStem.getFullPathName().toStdString(), 0.0, 4.0);
    const auto samplerId = original.addInstrument ("Snare", model::InstrumentKind::sampler);
    original.findInstrument (samplerId)->sampler.file = externalSample.getFullPathName().toStdString();

    const auto songFile = songDir.getChildFile ("My Track.mssong");
    REQUIRE (app::saveProject (original, songFile).ok());

    // On disk, folder-local stem is stored as a portable forward-slash relative path,
    // while the outside library sample stays absolute.
    const auto rawJson = songFile.loadFileAsString();
    CHECK (rawJson.contains ("\"Stems/vox.wav\""));
    CHECK_FALSE (rawJson.contains (stemsDir.getFullPathName()));
    CHECK (rawJson.contains ("snare.wav"));

    // Move the entire song folder to a brand-new location and reload.
    const auto movedDir = tmp.dir.getChildFile ("Moved To Another Drive Folder");
    REQUIRE (songDir.moveFileTo (movedDir));
    const auto movedSong = movedDir.getChildFile ("My Track.mssong");

    model::Project reloaded;
    REQUIRE (app::loadProject (movedSong, reloaded).ok());
    const auto* t = reloaded.findTrack (voxTrack);
    REQUIRE (t != nullptr);
    REQUIRE (t->clips.size() == 1);
    const juce::File resolvedLocal (juce::String::fromUTF8 (t->clips[0].audioFile.c_str()));
    CHECK (resolvedLocal == movedDir.getChildFile ("Stems").getChildFile ("vox.wav"));
    CHECK (resolvedLocal.loadFileAsString() == "RIFF local vox");

    const auto* s = reloaded.findInstrument (samplerId);
    REQUIRE (s != nullptr);
    CHECK (juce::File (juce::String::fromUTF8 (s->sampler.file.c_str())) == externalSample);
}

TEST_CASE ("Mr Denoise versioned profile persists per instance and resets noiseOnly/learn on reopen (ADR-0141)", "[songfile][effects][mrDenoise]")
{
    model::Project original;
    const auto id = original.addEffect (0, "mrDenoise");
    auto* fx = original.findEffect (id);
    REQUIRE (fx != nullptr);
    fx->params["reductionDb"] = 14.0f;
    fx->params["noiseOnly"] = 1.0f;
    fx->params["learn"] = 1.0f;
    fx->pluginState = "mrDenoise:v1:48000:48:-45.00,-44.50,-44.00,-43.50,-43.00,-42.50,-42.00,-41.50,-41.00,-40.50,-40.00,-39.50,-39.00,-38.50,-38.00,-37.50,-37.00,-36.50,-36.00,-35.50,-35.00,-34.50,-34.00,-33.50,-33.00,-32.50,-32.00,-31.50,-31.00,-30.50,-30.00,-29.50";

    const auto json = app::projectToJson (original);
    CHECK (json.contains ("mrDenoise:v1:48000:48:"));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixer[0].effects.size() == 1);
    const auto& lfx = loaded.mixer[0].effects[0];
    CHECK (lfx.type == "mrDenoise");
    CHECK (lfx.pluginState == fx->pluginState);
    CHECK (lfx.params.at ("reductionDb") == Catch::Approx (14.0f));
    CHECK (lfx.params.at ("noiseOnly") == 0.0f);
    CHECK (lfx.params.at ("learn") == 0.0f);
}

TEST_CASE ("Mr Limiter factory preset state and automation lanes survive project save and reopen", "[songfile][effects][limiter][presets]")
{
    model::Project original = model::Project::createDemo();
    const auto limId = original.addEffect (0, "limiter");
    auto* fx = original.findEffect (limId);
    REQUIRE (fx != nullptr);

    // Apply Mr Limiter factory preset ("Acoustic Pop").
    dsp::EffectType resolved {};
    const auto* preset = dsp::findBuiltInPreset ("mrLimiterAcousticPop", &resolved);
    REQUIRE (preset != nullptr);
    REQUIRE (resolved == dsp::EffectType::limiter);
    const auto vals = dsp::valuesFor (dsp::EffectType::limiter, *preset);
    const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
    REQUIRE (vals.size() == specs.size());
    for (size_t i = 0; i < specs.size(); ++i)
        fx->params[specs[i].id] = vals[i];

    // Add an automation lane on limiter input gain to confirm automation compatibility.
    const auto gainLaneId = original.addAutomationLane (model::AutomationTarget::effectParam, 0, limId, "gain");
    auto* lane = original.findLane (gainLaneId);
    REQUIRE (lane != nullptr);
    lane->setPoint ({ 0.0, 0.5f });
    lane->setPoint ({ 8.0, 2.5f });

    const auto json = app::projectToJson (original);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());

    REQUIRE (! loaded.mixer[0].effects.empty());
    const auto& reloadedLim = loaded.mixer[0].effects.back();
    CHECK (reloadedLim.type == "limiter");
    CHECK (reloadedLim.params.at ("ceiling") == Catch::Approx (-1.2f));
    CHECK (reloadedLim.params.at ("gain") == Catch::Approx (0.5f));
    CHECK (reloadedLim.params.at ("release") == Catch::Approx (135.0f));

    const auto* reloadedLane = loaded.findLaneFor (model::AutomationTarget::effectParam, 0, reloadedLim.id, "gain");
    REQUIRE (reloadedLane != nullptr);
    REQUIRE (reloadedLane->points.size() == 2);
    CHECK (reloadedLane->points[0].value == Catch::Approx (0.5f));
    CHECK (reloadedLane->points[1].value == Catch::Approx (2.5f));

    // Legacy project containing a manual limiter without preset metadata must keep loading identically.
    const juce::String legacyJson = R"({"format":"music-studio-song","version":2,"nextId":"10","bpm":120,
        "mixer":[{"name":"Master","effects":[{"type":"limiter","params":{"ceiling":-0.7,"gain":3.0,"release":85}}]}]})";
    model::Project legacyLoaded;
    REQUIRE (app::projectFromJson (legacyJson, legacyLoaded).ok());
    REQUIRE (legacyLoaded.mixer[0].effects.size() == 1);
    const auto& legacyLim = legacyLoaded.mixer[0].effects[0];
    CHECK (legacyLim.type == "limiter");
    CHECK (legacyLim.params.at ("ceiling") == Catch::Approx (-0.7f));
    CHECK (legacyLim.params.at ("gain") == Catch::Approx (3.0f));
    CHECK (legacyLim.params.at ("release") == Catch::Approx (85.0f));
}

TEST_CASE ("P3-D02 + P3-F02: TakeGroup locks, exclusions and alternate comps survive save/reopen while legacy files load cleanly",
           "[songfile][takes][p3-d02][p3-f02]")
{
    model::Project original;
    const auto track = original.addTrack ("Vocal", model::TrackKind::audio);
    auto makeClip = [] (double start, double len, const char* file)
    {
        model::Clip c;
        c.kind = model::ClipKind::audio;
        c.startBeat = start;
        c.lengthBeats = len;
        c.audioFile = file;
        return c;
    };
    model::Take t1 { model::invalidId, "Take 1", { makeClip (0.0, 8.0, "/tmp/v1.wav") } };
    model::Take t2 { model::invalidId, "Take 2", { makeClip (0.0, 8.0, "/tmp/v2.wav") } };
    const auto gid = model::addTakes (original, track, 0.0, 8.0, { t1, t2 });
    auto* grp = model::findTakeGroup (original, track, gid);
    REQUIRE (grp != nullptr);
    const auto id1 = grp->takes[0].id;
    const auto id2 = grp->takes[1].id;
    REQUIRE (model::toggleCompLock (original, track, gid, 0.0, 4.0));
    REQUIRE (model::setTakeExcluded (original, track, gid, id2, true));
    REQUIRE (model::applyCompChoice (original, track, gid, 4.0, 8.0, id1, true, "Before assistant"));

    const auto json = app::projectToJson (original);
    model::Project reloaded;
    REQUIRE (app::projectFromJson (json, reloaded).ok());
    REQUIRE (reloaded.tracks.size() == 1);
    REQUIRE (reloaded.tracks[0].takeGroups.size() == 1);
    const auto& rg = reloaded.tracks[0].takeGroups[0];
    REQUIRE (rg.takes.size() == 2);
    REQUIRE (rg.lockedRanges.size() == 1);
    CHECK (rg.lockedRanges[0].fromBeat == Catch::Approx (0.0));
    CHECK (rg.lockedRanges[0].toBeat == Catch::Approx (4.0));
    REQUIRE (rg.excludedTakes.size() == 1);
    CHECK (rg.excludedTakes[0] == rg.takes[1].id);
    REQUIRE (rg.alternateComps.size() == 1);
    CHECK (rg.alternateComps[0].name == "Before assistant");
    CHECK (model::activeCompTakeAt (rg, 4.0, 8.0) == rg.takes[0].id);
}

TEST_CASE ("BL-1 sendLevel automation lanes and clips round-trip through mssong JSON", "[bl-1][songfile][automation]")
{
    model::Project original;
    original.tracks.clear();
    original.mixer.resize (4); // 0=Master, 1=Lead, 2=Verb, 3=Delay
    original.mixer[1].name = "Lead";
    original.mixer[2].name = "Verb";
    original.mixer[3].name = "Delay";
    REQUIRE (model::routing::addSend (original, 1, 2, 0.0f, false));
    REQUIRE (model::routing::addSend (original, 1, 3, 0.25f, true));

    const auto laneA = original.addAutomationLane (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 2);
    const auto laneB = original.addAutomationLane (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 3);
    REQUIRE (laneA != model::invalidId);
    REQUIRE (laneB != model::invalidId);

    auto* a = original.findLane (laneA);
    a->mode = model::AutomationMode::touch;
    a->trim = -3.0f;
    a->setPoint ({ 0.0, 0.0f, 0.25f });
    a->setPoint ({ 4.0, 1.0f, 0.0f });

    auto* b = original.findLane (laneB);
    b->enabled = false;
    b->setPoint ({ 0.0, 0.25f, 0.0f });
    b->setPoint ({ 8.0, 1.5f, 0.0f });

    // Also test an AutomationClip targeting sendLevel.
    model::AutomationLane clipCtrl;
    clipCtrl.target = model::AutomationTarget::sendLevel;
    clipCtrl.channel = 1;
    clipCtrl.sendTarget = 2;
    const auto curveId = model::autoclips::create (original, clipCtrl, "Verb throw", 4.0,
                                                   { { 0.0, 0.0f, 0.0f }, { 4.0, 1.0f, 0.0f } });
    REQUIRE (curveId != model::invalidId);
    const auto autoTrack = model::autoclips::trackNamed (original, "Automation");
    REQUIRE (model::autoclips::place (original, autoTrack, curveId, 8.0) != model::invalidId);

    const auto json = app::projectToJson (original);
    CHECK (json.contains ("\"sendLevel\""));
    CHECK (json.contains ("\"sendTarget\""));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.automation.size() == 2);

    const auto* loadedA = loaded.findLaneFor (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 2);
    const auto* loadedB = loaded.findLaneFor (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 3);
    REQUIRE (loadedA != nullptr);
    REQUIRE (loadedB != nullptr);
    CHECK (loadedA->mode == model::AutomationMode::touch);
    CHECK (loadedA->trim == Catch::Approx (-3.0f));
    REQUIRE (loadedA->points.size() == 2);
    CHECK (loadedA->points[0].value == Catch::Approx (0.0f));
    CHECK (loadedA->points[0].curve == Catch::Approx (0.25f));
    CHECK (loadedA->points[1].value == Catch::Approx (1.0f));
    CHECK_FALSE (loadedB->enabled);
    REQUIRE (loadedB->points.size() == 2);
    CHECK (loadedB->points[1].value == Catch::Approx (1.5f));

    const auto* loadedCurve = loaded.findAutomationClip (curveId);
    REQUIRE (loadedCurve != nullptr);
    CHECK (loadedCurve->target == model::AutomationTarget::sendLevel);
    CHECK (loadedCurve->channel == 1);
    CHECK (loadedCurve->sendTarget == 2);

    // A stale sendLevel lane whose send does not exist is dropped cleanly on load.
    auto stripped = original;
    stripped.mixer[1].sends.erase (stripped.mixer[1].sends.begin()); // remove send to bus 2 without pruning
    model::Project cleaned;
    REQUIRE (app::projectFromJson (app::projectToJson (stripped), cleaned).ok());
    CHECK (cleaned.findLaneFor (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 2) == nullptr);
    CHECK (cleaned.findLaneFor (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 3) != nullptr);
}

TEST_CASE ("BL-3 Mix Snapshots round-trip through mssong JSON and omit key when empty", "[bl-3][songfile][snapshots]")
{
    model::Project empty;
    CHECK_FALSE (app::projectToJson (empty).contains ("\"mixSnapshots\""));

    model::Project original;
    original.tracks.clear();
    original.mixer.resize (3); // 0=Master, 1=Vox, 2=Verb
    original.mixer[0].volume = 0.9f;
    original.mixer[1].name = "Vox";
    original.mixer[1].volume = 0.72f;
    original.mixer[1].pan = -0.25f;
    original.mixer[1].mono = true;
    original.mixer[1].effectsOn = false;
    original.mixer[1].eq.lowGain = 3.0f;
    original.mixer[1].eq.highFreq = 10000.0f;
    original.mixer[1].eq.highGain = -2.0f;
    original.mixer[1].invertPolarity = true;
    original.mixer[1].separation = -0.3f;
    original.mixer[1].swapSides = true;
    original.mixer[1].delayMs = 6.0f;
    REQUIRE (model::routing::addSend (original, 1, 2, 0.45f, true));
    original.mixer[1].sends[0].muted = true;
    const auto fx = original.addEffect (1, "compressor");
    REQUIRE (fx != model::invalidId);
    original.findEffect (fx)->bypassed = true;

    const auto snapA = model::captureMixSnapshot (original, "Mix A");
    REQUIRE (snapA != model::invalidId);

    // Mutate after capture, then capture Mix B
    original.mixer[1].volume = 0.3f;
    original.mixer[1].pan = 0.5f;
    original.mixer[1].sends[0].level = 1.0f;
    original.mixer[1].sends[0].muted = false;
    original.findEffect (fx)->bypassed = false;
    const auto snapB = model::captureMixSnapshot (original, "Mix B");
    REQUIRE (snapB != model::invalidId);

    const auto json = app::projectToJson (original);
    CHECK (json.contains ("\"mixSnapshots\""));
    CHECK (json.contains ("\"Mix A\""));
    CHECK (json.contains ("\"Mix B\""));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixSnapshots.size() == 2);
    CHECK (loaded.peekNextId() > std::max (snapA, snapB));

    const auto* loadedA = loaded.findMixSnapshot (snapA);
    const auto* loadedB = loaded.findMixSnapshot (snapB);
    REQUIRE (loadedA != nullptr);
    REQUIRE (loadedB != nullptr);
    CHECK (loadedA->name == "Mix A");
    CHECK (loadedB->name == "Mix B");

    // Recalling loaded Mix A restores every captured mixer setting accurately.
    REQUIRE (model::applyMixSnapshot (loaded, snapA));
    CHECK (loaded.mixer[0].volume == Catch::Approx (0.9f));
    CHECK (loaded.mixer[1].volume == Catch::Approx (0.72f));
    CHECK (loaded.mixer[1].pan == Catch::Approx (-0.25f));
    CHECK (loaded.mixer[1].mono);
    CHECK_FALSE (loaded.mixer[1].effectsOn);
    CHECK (loaded.mixer[1].eq.lowGain == Catch::Approx (3.0f));
    CHECK (loaded.mixer[1].eq.highGain == Catch::Approx (-2.0f));
    CHECK (loaded.mixer[1].invertPolarity);
    CHECK (loaded.mixer[1].separation == Catch::Approx (-0.3f));
    CHECK (loaded.mixer[1].swapSides);
    CHECK (loaded.mixer[1].delayMs == Catch::Approx (6.0f));
    REQUIRE (loaded.mixer[1].sends.size() == 1);
    CHECK (loaded.mixer[1].sends[0].level == Catch::Approx (0.45f));
    CHECK (loaded.mixer[1].sends[0].preFader);
    CHECK (loaded.mixer[1].sends[0].muted);
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects[0].bypassed);
}

TEST_CASE ("Mr MUComp parameters, sidechain, windowScale, bypass, undo snapshot and automation round-trip through mssong JSON", "[songfile][mucomp]")
{
    model::Project original;
    original.tracks.clear();
    original.mixer.resize (3); // 0=Master, 1=Lead, 2=Kick
    original.mixer[1].name = "Lead";
    original.mixer[2].name = "Kick";

    const auto fxId = original.addEffect (1, "mrMuComp");
    REQUIRE (fxId != model::invalidId);
    auto* fx = original.findEffect (fxId);
    REQUIRE (fx != nullptr);

    // Capture pre-edit snapshot for undo/redo check
    model::Project beforeEdit = original;

    fx->params["input_gain"]    = 4.5f;
    fx->params["threshold"]     = 6.25f;
    fx->params["time_constant"] = 4.0f;
    fx->params["sc_filter"]     = 140.0f;
    fx->params["dc_bias"]       = 7.5f;
    fx->params["output_gain"]   = 2.0f;
    fx->params["ext_sc"]        = 1.0f;
    fx->params["mix"]           = 0.65f;
    fx->bypassed    = true;
    fx->sidechain   = 2;
    fx->windowScale = 1.35f;

    const auto laneId = original.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "threshold");
    REQUIRE (laneId != model::invalidId);
    auto* lane = original.findLane (laneId);
    REQUIRE (lane != nullptr);
    lane->setPoint ({ 0.0, 2.0f, 0.0f });
    lane->setPoint ({ 4.0, 8.0f, 0.0f });

    // Undo/redo model state symmetry
    model::Project afterEdit = original;
    CHECK (*beforeEdit.findEffect (fxId) != *afterEdit.findEffect (fxId));
    model::Project undone = beforeEdit;
    CHECK (undone.findEffect (fxId)->params.empty());
    CHECK (undone.findEffect (fxId)->sidechain == -1);
    model::Project redone = afterEdit;
    CHECK (*redone.findEffect (fxId) == *original.findEffect (fxId));

    const auto json = app::projectToJson (original);
    CHECK (json.contains ("\"mrMuComp\""));
    CHECK (json.contains ("\"input_gain\""));
    CHECK (json.contains ("\"time_constant\""));
    CHECK (json.contains ("\"sc_filter\""));
    CHECK (json.contains ("\"dc_bias\""));
    CHECK (json.contains ("\"ext_sc\""));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixer.size() >= 3);
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    const auto& loadedFx = loaded.mixer[1].effects[0];
    CHECK (loadedFx.type == "mrMuComp");
    CHECK (loadedFx.bypassed);
    CHECK (loadedFx.sidechain == 2);
    CHECK (loadedFx.windowScale == Catch::Approx (1.35f).margin (1.0e-4f));
    CHECK (loadedFx.params.at ("input_gain")    == Catch::Approx (4.5f));
    CHECK (loadedFx.params.at ("threshold")     == Catch::Approx (6.25f));
    CHECK (loadedFx.params.at ("time_constant") == Catch::Approx (4.0f));
    CHECK (loadedFx.params.at ("sc_filter")     == Catch::Approx (140.0f));
    CHECK (loadedFx.params.at ("dc_bias")       == Catch::Approx (7.5f));
    CHECK (loadedFx.params.at ("output_gain")   == Catch::Approx (2.0f));
    CHECK (loadedFx.params.at ("ext_sc")        == Catch::Approx (1.0f));
    CHECK (loadedFx.params.at ("mix")           == Catch::Approx (0.65f));

    const auto* loadedLane = loaded.findLaneFor (model::AutomationTarget::effectParam, 1, loadedFx.id, "threshold");
    REQUIRE (loadedLane != nullptr);
    REQUIRE (loadedLane->points.size() == 2);
    CHECK (loadedLane->points[0].value == Catch::Approx (2.0f));
    CHECK (loadedLane->points[1].value == Catch::Approx (8.0f));
}

TEST_CASE ("Mr Di-ODECrush saves, reloads, tracks undo history, and round-trips factory presets", "[songfile][diodecrush]")
{
    model::Project original;
    original.mixer.resize (2);
    original.mixer[1].name = "Drum Bus";

    const model::Project beforeAdd = original;
    const auto fxId = original.addEffect (1, "mrDiodeCrush");
    REQUIRE (fxId != model::invalidId);
    auto* fx = original.findEffect (fxId);
    REQUIRE (fx != nullptr);

    // Undo history detects adding Mr Di-ODECrush
    CHECK (model::history::describe (beforeAdd, original) != "No change");

    // Apply factory preset "Parallel Smash" and verify all 8 factory presets resolve
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrDiodeCrush);
    REQUIRE (presets.size() == 8);
    const auto* parallelSmash = dsp::findBuiltInPreset ("mrDiodeCrushParallelSmash");
    REQUIRE (parallelSmash != nullptr);
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDiodeCrush);
    const auto vals = dsp::valuesFor (dsp::EffectType::mrDiodeCrush, *parallelSmash);
    REQUIRE (vals.size() == specs.size());
    for (size_t i = 0; i < specs.size(); ++i)
        fx->params[specs[i].id] = vals[i];

    const model::Project presetSnapshot = original;

    // Tweak parameters + windowScale and verify Undo restores presetSnapshot cleanly
    fx->params["threshold"]   = -24.5f;
    fx->params["makeup_gain"] = 9.5f;
    fx->params["sc_filter"]   = 115.0f;
    fx->params["power"]       = 0.0f;
    fx->windowScale           = 1.25f;
    CHECK (model::history::describe (presetSnapshot, original) != "No change");

    // Save -> reload JSON round-trip preserves every Mr Di-ODECrush parameter and scale
    const auto json = app::projectToJson (original);
    CHECK (json.contains ("\"mrDiodeCrush\""));

    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    const auto& restored = loaded.mixer[1].effects[0];
    CHECK (restored.type == "mrDiodeCrush");
    CHECK (restored.windowScale == Catch::Approx (1.25f).margin (0.001f));
    CHECK (restored.params.at ("ratio") == Catch::Approx (4.0f));
    CHECK (restored.params.at ("threshold") == Catch::Approx (-24.5f));
    CHECK (restored.params.at ("attack") == Catch::Approx (0.0f));
    CHECK (restored.params.at ("release") == Catch::Approx (0.0f));
    CHECK (restored.params.at ("sc_filter") == Catch::Approx (115.0f));
    CHECK (restored.params.at ("makeup_gain") == Catch::Approx (9.5f));
    CHECK (restored.params.at ("mix") == Catch::Approx (0.35f));
    CHECK (restored.params.at ("power") == Catch::Approx (0.0f));

    // Undo rollback restores prior preset values exactly
    loaded = presetSnapshot;
    CHECK (loaded.mixer[1].effects[0].params.at ("threshold") == Catch::Approx (-32.0f));
    CHECK (loaded.mixer[1].effects[0].params.at ("makeup_gain") == Catch::Approx (12.0f));
    CHECK (loaded.mixer[1].effects[0].params.at ("power") == Catch::Approx (1.0f));
}

TEST_CASE ("Mr Compero saves and reloads all 23 parameters, windowScale, sidechain, bypass, malformed JSON safety, and JSON preset parity", "[songfile][compero]")
{
    SECTION ("All 23 parameters, windowScale, sidechain, and bypassed round-trip losslessly")
    {
        auto original = model::Project::createDemo();
        const auto fxId = original.addEffect (2, "mrCompero");
        REQUIRE (fxId != model::invalidId);
        auto* fx = original.findEffect (fxId);
        REQUIRE (fx != nullptr);

        fx->windowScale = 1.35f;
        fx->sidechain = 1;
        fx->bypassed = true;

        const std::map<std::string, float> expectedParams {
            { "s1_threshold",  -9.5f },
            { "s1_ratio",       6.5f },
            { "s1_attack",      3.2f },
            { "s1_release",     0.18f },
            { "s1_hpf",       125.0f },
            { "s1_makeup",      4.5f },
            { "s1_vca",         1.0f },
            { "s1_fet",         1.0f },
            { "s1_opto",        0.0f },
            { "s2_threshold",  -6.0f },
            { "s2_ratio",       3.5f },
            { "s2_attack",     14.0f },
            { "s2_release",     0.55f },
            { "s2_hpf",        90.0f },
            { "s2_makeup",      2.25f },
            { "s2_vca",         0.0f },
            { "s2_fet",         1.0f },
            { "s2_opto",        1.0f },
            { "s2_ext",         1.0f },
            { "input_gain",     6.5f },
            { "mix",            0.45f },
            { "oversample_4x",  1.0f },
            { "power",          0.0f }
        };
        REQUIRE (expectedParams.size() == dsp::paramSpecs (dsp::EffectType::mrCompero).size());
        fx->params = expectedParams;

        const auto json = app::projectToJson (original);
        CHECK (json.contains ("\"mrCompero\""));
        CHECK (json.contains ("\"windowScale\""));

        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer[2].effects.size() == 1);
        const auto& got = loaded.mixer[2].effects.front();
        CHECK (got.type == "mrCompero");
        CHECK (got.windowScale == Catch::Approx (1.35f).margin (1.0e-5f));
        CHECK (got.sidechain == 1);
        CHECK (got.bypassed);
        REQUIRE (got.params.size() == 23);
        for (const auto& [k, v] : expectedParams)
        {
            INFO ("param " << k);
            REQUIRE (got.params.count (k) == 1);
            CHECK (got.params.at (k) == Catch::Approx (v).margin (1.0e-5f));
        }
    }

    SECTION ("Malformed and out-of-range JSON values clamp safely without crashes or non-finite audio")
    {
        const juce::String crafted = R"({
            "format": "music-studio-song",
            "version": 1,
            "nextId": "100",
            "bpm": 120.0,
            "mixer": [
                { "name": "Master", "volume": 1.0, "pan": 0.0, "effects": [] },
                { "name": "Vocal", "volume": 0.8, "pan": 0.0, "effects": [
                    {
                        "type": "mrCompero",
                        "bypassed": false,
                        "windowScale": 99.0,
                        "sidechain": -42,
                        "params": {
                            "s1_threshold": -9999.0,
                            "s1_ratio": 500.0,
                            "s1_attack": -50.0,
                            "s1_release": 999.0,
                            "s1_hpf": 50000.0,
                            "s1_makeup": 999.0,
                            "s1_vca": "bad-string",
                            "s1_fet": null,
                            "s1_opto": [1, 2, 3],
                            "s2_threshold": 1234.0,
                            "s2_ratio": -5.0,
                            "s2_attack": 9999.0,
                            "s2_release": -10.0,
                            "s2_hpf": -100.0,
                            "s2_makeup": -999.0,
                            "s2_vca": 42.0,
                            "s2_fet": -7.0,
                            "s2_opto": 1.0,
                            "s2_ext": 9.0,
                            "input_gain": -999.0,
                            "mix": 99.0,
                            "oversample_4x": 42.0,
                            "power": -5.0
                        }
                    },
                    {
                        "type": "mrCompero",
                        "windowScale": 0.05,
                        "params": {}
                    },
                    {
                        "type": "mrCompero",
                        "windowScale": -3.0,
                        "params": {}
                    }
                ] }
            ]
        })";

        model::Project loaded;
        REQUIRE (app::projectFromJson (crafted, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 3);

        // windowScale clamped strictly to [0.5, 2.0] when positive, ignored (0.0f) when non-positive.
        CHECK (loaded.mixer[1].effects[0].windowScale == Catch::Approx (2.0f));
        CHECK (loaded.mixer[1].effects[1].windowScale == Catch::Approx (0.5f));
        CHECK (loaded.mixer[1].effects[2].windowScale == Catch::Approx (0.0f));

        // Non-numeric JSON entries are ignored rather than crashing.
        const auto& e0 = loaded.mixer[1].effects[0];
        CHECK (e0.params.count ("s1_vca") == 0);
        CHECK (e0.params.count ("s1_fet") == 0);
        CHECK (e0.params.count ("s1_opto") == 0);

        // Feeding every loaded param into the DSP instance clamps strictly to [spec.min, spec.max] and stays finite.
        auto fx = dsp::createEffect (dsp::EffectType::mrCompero);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        for (const auto& [k, v] : e0.params)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrCompero, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const float clamped = fx->param (static_cast<int> (i));
            INFO ("clamped param " << specs[i].id << " = " << clamped);
            CHECK (std::isfinite (clamped));
            CHECK (clamped >= specs[i].min);
            CHECK (clamped <= specs[i].max);
        }

        std::vector<float> l (256, 0.25f), r (256, -0.25f);
        fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (std::isfinite (l[i]));
            CHECK (std::isfinite (r[i]));
        }
    }

    SECTION ("resources/presets/mr_compero_presets.json has exact 1:1 parity with BuiltInPresets")
    {
        const auto jsonFile = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory()
                                  .getChildFile ("resources").getChildFile ("presets").getChildFile ("mr_compero_presets.json");
        REQUIRE (jsonFile.existsAsFile());

        juce::var parsed;
        const auto parseResult = juce::JSON::parse (jsonFile.loadFileAsString(), parsed);
        INFO (parseResult.getErrorMessage().toStdString());
        REQUIRE (parseResult.wasOk());
        CHECK (parsed["effect"].toString() == "mrCompero");
        CHECK (parsed["displayName"].toString() == "Mr Compero");
        CHECK (static_cast<bool> (parsed["readOnly"]) == true);

        const auto* arr = parsed["presets"].getArray();
        REQUIRE (arr != nullptr);
        const auto& codeBank = dsp::builtInPresets (dsp::EffectType::mrCompero);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        REQUIRE (codeBank.size() == 20);
        REQUIRE (arr->size() == static_cast<int> (codeBank.size()));

        for (size_t i = 0; i < codeBank.size(); ++i)
        {
            const auto& jp = (*arr)[static_cast<int> (i)];
            const auto& cp = codeBank[i];
            INFO ("Preset index " << i << ": " << cp.id);
            CHECK (jp["id"].toString().toStdString() == cp.id);
            CHECK (jp["name"].toString().toStdString() == cp.name);
            CHECK (jp["group"].toString().toStdString() == cp.group);
            CHECK (jp["description"].toString().toStdString() == cp.description);
            CHECK (cp.description.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (static_cast<bool> (jp["readOnly"]) == true);

            const auto* jparams = jp["params"].getDynamicObject();
            REQUIRE (jparams != nullptr);
            CHECK (jparams->getProperties().size() == static_cast<int> (specs.size()));
            REQUIRE (cp.params.size() == specs.size());
            const auto resolved = dsp::valuesFor (dsp::EffectType::mrCompero, cp);
            REQUIRE (resolved.size() == specs.size());
            for (size_t pi = 0; pi < specs.size(); ++pi)
            {
                const auto& spec = specs[pi];
                REQUIRE (jparams->hasProperty (spec.id));
                const float jv = static_cast<float> (static_cast<double> (jparams->getProperty (spec.id)));
                const float cv = resolved[pi];
                CHECK (jv >= spec.min);
                CHECK (jv <= spec.max);
                CHECK (jv == Catch::Approx (cv).margin (1.0e-6f));
            }
        }
    }
}

TEST_CASE ("Mr OSS saves and reloads all 14 parameters, windowScale, sidechain, aliases, malformed JSON safety, and JSON preset parity", "[songfile][oss]")
{
    SECTION ("All 14 parameters, windowScale, sidechain, and bypassed round-trip losslessly")
    {
        auto original = model::Project::createDemo();
        const auto fxId = original.addEffect (2, "mrOss");
        REQUIRE (fxId != model::invalidId);
        auto* fx = original.findEffect (fxId);
        REQUIRE (fx != nullptr);

        fx->windowScale = 1.4f;
        fx->sidechain = 1;
        fx->bypassed = true;

        const std::map<std::string, float> expectedParams {
            { "input_db",       34.5f },
            { "output_db",       2.25f },
            { "ratio",           2.0f },
            { "attack_ms",       0.35f },
            { "release_ms",    125.0f },
            { "mix_pct",         0.72f },
            { "sc_hpf_hz",     135.0f },
            { "sc_mid_freq_hz", 3400.0f },
            { "sc_mid_gain_db",  3.25f },
            { "sc_hf_db",       -7.5f },
            { "ext_sc",          1.0f },
            { "interstage",      0.0f },
            { "power",           0.0f },
            { "oversample_4x",   1.0f }
        };
        REQUIRE (expectedParams.size() == dsp::paramSpecs (dsp::EffectType::mrOss).size());
        fx->params = expectedParams;

        const auto json = app::projectToJson (original);
        CHECK (json.contains ("\"mrOss\""));
        CHECK (json.contains ("\"windowScale\""));

        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer[2].effects.size() == 1);
        const auto& got = loaded.mixer[2].effects.front();
        CHECK (got.type == "mrOss");
        CHECK (got.windowScale == Catch::Approx (1.4f).margin (1.0e-5f));
        CHECK (got.sidechain == 1);
        CHECK (got.bypassed);
        REQUIRE (got.params.size() == 14);
        for (const auto& [k, v] : expectedParams)
        {
            INFO ("param " << k);
            REQUIRE (got.params.count (k) == 1);
            CHECK (got.params.at (k) == Catch::Approx (v).margin (1.0e-5f));
        }
    }

    SECTION ("Alias types mr_oss and native:mr_oss deserialize cleanly and resolve to EffectType::mrOss")
    {
        const juce::String aliasJson = R"({
            "format": "music-studio-song",
            "version": 1,
            "nextId": "100",
            "bpm": 120.0,
            "mixer": [
                { "name": "Master", "volume": 1.0, "pan": 0.0, "effects": [] },
                { "name": "Vocal", "volume": 0.8, "pan": 0.0, "effects": [
                    { "type": "mr_oss", "windowScale": 1.25, "sidechain": 0, "params": { "input_db": 26.0, "ratio": 1.0 } },
                    { "type": "native:mr_oss", "windowScale": 0.75, "params": { "input_db": 32.0, "sc_hf_db": -6.0 } }
                ] }
            ]
        })";

        model::Project loaded;
        REQUIRE (app::projectFromJson (aliasJson, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 2);

        const auto& a0 = loaded.mixer[1].effects[0];
        const auto& a1 = loaded.mixer[1].effects[1];
        CHECK (dsp::effectTypeFromString (a0.type) == dsp::EffectType::mrOss);
        CHECK (dsp::effectTypeFromString (a1.type) == dsp::EffectType::mrOss);
        CHECK (a0.windowScale == Catch::Approx (1.25f));
        CHECK (a1.windowScale == Catch::Approx (0.75f));
        CHECK (a0.params.at ("input_db") == Catch::Approx (26.0f));
        CHECK (a1.params.at ("sc_hf_db") == Catch::Approx (-6.0f));
    }

    SECTION ("Malformed and out-of-range JSON values clamp safely without crashes or non-finite audio")
    {
        const juce::String crafted = R"({
            "format": "music-studio-song",
            "version": 1,
            "nextId": "100",
            "bpm": 120.0,
            "mixer": [
                { "name": "Master", "volume": 1.0, "pan": 0.0, "effects": [] },
                { "name": "Vocal", "volume": 0.8, "pan": 0.0, "effects": [
                    {
                        "type": "mrOss",
                        "bypassed": false,
                        "windowScale": 42.0,
                        "sidechain": -99,
                        "params": {
                            "input_db": 999.0,
                            "output_db": -999.0,
                            "ratio": 99.0,
                            "attack_ms": -10.0,
                            "release_ms": 99999.0,
                            "mix_pct": 5.0,
                            "sc_hpf_hz": -50.0,
                            "sc_mid_freq_hz": 99999.0,
                            "sc_mid_gain_db": 100.0,
                            "sc_hf_db": -500.0,
                            "ext_sc": "invalid",
                            "interstage": null,
                            "power": [1, 2],
                            "oversample_4x": 99.0
                        }
                    },
                    {
                        "type": "mrOss",
                        "windowScale": 0.1,
                        "params": {}
                    },
                    {
                        "type": "mrOss",
                        "windowScale": -2.0,
                        "params": {}
                    }
                ] }
            ]
        })";

        model::Project loaded;
        REQUIRE (app::projectFromJson (crafted, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 3);

        CHECK (loaded.mixer[1].effects[0].windowScale == Catch::Approx (2.0f));
        CHECK (loaded.mixer[1].effects[1].windowScale == Catch::Approx (0.5f));
        CHECK (loaded.mixer[1].effects[2].windowScale == Catch::Approx (0.0f));

        const auto& e0 = loaded.mixer[1].effects[0];
        CHECK (e0.params.count ("ext_sc") == 0);
        CHECK (e0.params.count ("interstage") == 0);
        CHECK (e0.params.count ("power") == 0);

        auto fx = dsp::createEffect (dsp::EffectType::mrOss);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        for (const auto& [k, v] : e0.params)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrOss, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const float clamped = fx->param (static_cast<int> (i));
            INFO ("clamped param " << specs[i].id << " = " << clamped);
            CHECK (std::isfinite (clamped));
            CHECK (clamped >= specs[i].min);
            CHECK (clamped <= specs[i].max);
        }

        std::vector<float> l (256, 0.25f), r (256, -0.25f);
        fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (std::isfinite (l[i]));
            CHECK (std::isfinite (r[i]));
        }
    }

    SECTION ("resources/presets/mr_oss_presets.json has exact 1:1 parity with BuiltInPresets")
    {
        const auto jsonFile = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory()
                                  .getChildFile ("resources").getChildFile ("presets").getChildFile ("mr_oss_presets.json");
        REQUIRE (jsonFile.existsAsFile());

        juce::var parsed;
        const auto parseResult = juce::JSON::parse (jsonFile.loadFileAsString(), parsed);
        INFO (parseResult.getErrorMessage().toStdString());
        REQUIRE (parseResult.wasOk());
        CHECK (parsed["format"].toString() == "mr-music-studio-factory-presets");
        CHECK (static_cast<int> (parsed["version"]) == 1);
        CHECK (parsed["effect"].toString() == "mrOss");
        CHECK (parsed["pluginId"].toString() == "native:mr_oss");
        CHECK (parsed["displayName"].toString() == "Mr OSS");
        CHECK (static_cast<bool> (parsed["readOnly"]) == true);

        const auto* arr = parsed["presets"].getArray();
        REQUIRE (arr != nullptr);
        const auto& codeBank = dsp::builtInPresets (dsp::EffectType::mrOss);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        REQUIRE (codeBank.size() == 22);
        REQUIRE (arr->size() == static_cast<int> (codeBank.size()));

        for (size_t i = 0; i < codeBank.size(); ++i)
        {
            const auto& jp = (*arr)[static_cast<int> (i)];
            const auto& cp = codeBank[i];
            INFO ("Preset index " << i << ": " << cp.id);
            CHECK (jp["id"].toString().toStdString() == cp.id);
            CHECK (jp["name"].toString().toStdString() == cp.name);
            CHECK (jp["group"].toString().toStdString() == cp.group);
            CHECK (jp["description"].toString().toStdString() == cp.description);
            CHECK (cp.name.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (cp.description.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (cp.description.find ("\xe2\x80\x93") == std::string::npos);
            CHECK (static_cast<bool> (jp["readOnly"]) == true);

            const auto* jparams = jp["params"].getDynamicObject();
            REQUIRE (jparams != nullptr);
            CHECK (jparams->getProperties().size() == static_cast<int> (specs.size()));
            REQUIRE (cp.params.size() == specs.size());
            const auto resolved = dsp::valuesFor (dsp::EffectType::mrOss, cp);
            REQUIRE (resolved.size() == specs.size());
            for (size_t pi = 0; pi < specs.size(); ++pi)
            {
                const auto& spec = specs[pi];
                REQUIRE (jparams->hasProperty (spec.id));
                const float jv = static_cast<float> (static_cast<double> (jparams->getProperty (spec.id)));
                const float cv = resolved[pi];
                CHECK (jv >= spec.min);
                CHECK (jv <= spec.max);
                CHECK (jv == Catch::Approx (cv).margin (1.0e-6f));
            }
        }
    }
}

TEST_CASE ("Mr Britie settings survive a song save and load; hostile effect parameters are bounded", "[songfile][britie]")
{
    // Aliases resolve to the same effect.
    CHECK (dsp::effectTypeFromString ("mrBritie") == dsp::EffectType::mrBritie);
    CHECK (dsp::effectTypeFromString ("mr_britie") == dsp::EffectType::mrBritie);
    CHECK (dsp::effectTypeFromString ("native:mr_britie") == dsp::EffectType::mrBritie);
    CHECK (std::string (dsp::toString (dsp::EffectType::mrBritie)) == "mrBritie");

    const auto specs = dsp::paramSpecs (dsp::EffectType::mrBritie);
    REQUIRE (specs.size() == 34);

    SECTION ("34 parameters, windowScale and sidechain round-trip")
    {
        auto original = model::Project::createDemo();
        REQUIRE (original.mixer.size() >= 3);
        const auto id = original.addEffect (1, "mrBritie");
        REQUIRE (id != model::invalidId);
        auto& fx = *original.findEffect (id);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            float v = specs[i].min + (specs[i].max - specs[i].min) * 0.37f;
            if (specs[i].toggle || specs[i].choices != nullptr)
                v = std::round (v);
            fx.params[specs[i].id] = std::clamp (v, specs[i].min, specs[i].max);
        }
        fx.windowScale = 1.5f;
        fx.sidechain = 2;

        model::Project loaded;
        REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
        // Effect ids are reissued on load, so find it by position (it was the last one added to channel 1).
        REQUIRE (loaded.mixer.size() > 1);
        REQUIRE (! loaded.mixer[1].effects.empty());
        const auto* lfx = &loaded.mixer[1].effects.back();
        CHECK (lfx->type == "mrBritie");
        CHECK (lfx->windowScale == Approx (1.5f));
        CHECK (lfx->sidechain == 2);
        REQUIRE (lfx->params.size() == 34);
        for (const auto& spec : specs)
        {
            INFO (spec.id);
            REQUIRE (lfx->params.count (spec.id) == 1);
            CHECK (lfx->params.at (spec.id) == Approx (fx.params.at (spec.id)).margin (1.0e-4));
        }
    }

    SECTION ("SC-02: non-finite, huge and surplus parameters are dropped or capped")
    {
        juce::String keys;
        for (int i = 0; i < 1200; ++i)
            keys += "\"bogus" + juce::String (i) + "\":" + juce::String (i) + ",";
        const juce::String json = "{\"format\":\"music-studio-song\",\"version\":3,\"nextId\":\"10\",\"bpm\":100,"
            "\"mixer\":[{\"name\":\"Master\"},{\"name\":\"Ch\",\"effects\":[{\"type\":\"mrBritie\",\"params\":{"
            "\"pre_output\":1e308,\"ch_gain\":-1e308,\"ch_trim\":1e999,\"dyn_gain\":3.5,\"dyn_mix\":\"x\",\"ch_mid_gain\":1e30,"
            + keys + "\"ch_low_gain\":2.0}}]}]}";
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        const auto& p = loaded.mixer[1].effects[0].params;
        CHECK (p.count ("pre_output") == 0);
        CHECK (p.count ("ch_gain") == 0);
        CHECK (p.count ("dyn_mix") == 0);
        CHECK (p.at ("dyn_gain") == Approx (3.5f));
        CHECK (p.size() <= 1024);
        for (const auto& [k, v] : p)
        {
            CHECK (std::isfinite (v));
            CHECK (std::fabs (v) <= 1.0e30f);
        }
        // The 1024-key cap (twice dsp::maxParams) keeps the first keys in file order, so the late known key is dropped.
        CHECK (p.count ("ch_low_gain") == 0);
    }

    SECTION ("Older songs without Mr Britie load unchanged")
    {
        const juce::String legacy = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,
            "mixer":[{"name":"Master"},{"name":"Ch","effects":[{"type":"compressor","windowScale":1.25,"params":{"threshold":-18.5,"ratio":4}},
                                                               {"type":"mrOss","params":{"input_db":12}}]}]})";
        model::Project loaded;
        REQUIRE (app::projectFromJson (legacy, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        CHECK (loaded.mixer[1].effects[0].type == "compressor");
        CHECK (loaded.mixer[1].effects[0].windowScale == Approx (1.25f));
        CHECK (loaded.mixer[1].effects[0].params.at ("threshold") == Approx (-18.5f));
        CHECK (loaded.mixer[1].effects[0].params.at ("ratio") == Approx (4.0f));
        CHECK (loaded.mixer[1].effects[1].params.at ("input_db") == Approx (12.0f));
    }
}


TEST_CASE ("Mr Machinist settings survive a song save and load; hostile parameters are bounded; Mr Tape is unchanged", "[songfile][machinist]")
{
    CHECK (dsp::effectTypeFromString ("mrMachinist") == dsp::EffectType::mrMachinist);
    CHECK (dsp::effectTypeFromString ("mr_machinist") == dsp::EffectType::mrMachinist);
    CHECK (dsp::effectTypeFromString ("native:mr_machinist") == dsp::EffectType::mrMachinist);
    CHECK (std::string (dsp::toString (dsp::EffectType::mrMachinist)) == "mrMachinist");

    const auto specs = dsp::paramSpecs (dsp::EffectType::mrMachinist);
    REQUIRE (specs.size() == 7);

    SECTION ("7 parameters, bypass and window size round-trip next to a legacy Mr Tape")
    {
        auto original = model::Project::createDemo();
        REQUIRE (original.mixer.size() >= 3);
        const auto tapeId = original.addEffect (1, "mrTape");
        const auto id = original.addEffect (1, "mrMachinist");
        REQUIRE (tapeId != model::invalidId);
        REQUIRE (id != model::invalidId);

        auto& tape = *original.findEffect (tapeId);
        tape.params["speed"] = 0.0f;
        tape.params["driveDb"] = 9.0f;
        tape.params["noiseOn"] = 1.0f;
        tape.params["mix"] = 0.75f;
        tape.params["outputDb"] = -1.5f;

        auto& fx = *original.findEffect (id);
        const std::vector<std::pair<const char*, float>> values {
            { "inputDb", -7.5f }, { "drive", 6.25f }, { "outputDb", 3.5f }, { "ips", 0.0f },
            { "wowFlutter", 0.375f }, { "noise", 43.0f }, { "bias", -0.4f } };
        for (const auto& [key, v] : values)
            fx.params[key] = v;
        fx.bypassed = true;
        fx.windowScale = 1.5f;

        model::Project loaded;
        REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
        REQUIRE (loaded.mixer.size() > 1);
        REQUIRE (loaded.mixer[1].effects.size() >= 2);
        const auto& lt = loaded.mixer[1].effects[loaded.mixer[1].effects.size() - 2];
        const auto& lm = loaded.mixer[1].effects.back();

        CHECK (lm.type == "mrMachinist");
        CHECK (lm.bypassed);
        CHECK (lm.windowScale == Approx (1.5f));
        REQUIRE (lm.params.size() == 7);
        for (const auto& [key, v] : values)
        {
            INFO (key);
            REQUIRE (lm.params.count (key) == 1);
            CHECK (lm.params.at (key) == Approx (v).margin (1.0e-4));
        }

        CHECK (lt.type == "mrTape");
        CHECK_FALSE (lt.bypassed);
        CHECK (lt.params.at ("speed") == Approx (0.0f));
        CHECK (lt.params.at ("driveDb") == Approx (9.0f));
        CHECK (lt.params.at ("noiseOn") == Approx (1.0f));
        CHECK (lt.params.at ("mix") == Approx (0.75f));
        CHECK (lt.params.at ("outputDb") == Approx (-1.5f));
    }

    SECTION ("non-finite and huge values are dropped; out-of-range values are clamped when the effect runs")
    {
        const juce::String json = "{\"format\":\"music-studio-song\",\"version\":3,\"nextId\":\"10\",\"bpm\":100,"
            "\"mixer\":[{\"name\":\"Master\"},{\"name\":\"Ch\",\"effects\":[{\"type\":\"mrMachinist\",\"params\":{"
            "\"inputDb\":1e308,\"drive\":-1e308,\"outputDb\":1e999,\"ips\":\"x\",\"wowFlutter\":7.5,\"noise\":500,\"bias\":-9.0}}]}]}";
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        const auto& p = loaded.mixer[1].effects[0].params;
        CHECK (p.count ("inputDb") == 0);
        CHECK (p.count ("drive") == 0);
        CHECK (p.count ("outputDb") == 0);
        CHECK (p.count ("ips") == 0);
        for (const auto& [k, v] : p)
            CHECK (std::isfinite (v));

        // Whatever survives the file is bounded by the effect itself.
        auto fx = dsp::createEffect (dsp::EffectType::mrMachinist);
        REQUIRE (fx != nullptr);
        for (const auto& [k, v] : p)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrMachinist, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrMachinist, "wowFlutter")) == 1.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrMachinist, "noise")) == 81.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrMachinist, "bias")) == -1.0f);
    }

    SECTION ("older songs with only Mr Tape load unchanged")
    {
        const juce::String legacy = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,
            "mixer":[{"name":"Master"},{"name":"Ch","effects":[{"type":"mrTape","params":{"speed":2,"driveDb":11.5,"wowFlutter":0.25,"noiseOn":1,"mix":0.5,"outputDb":-2}}]}]})";
        model::Project loaded;
        REQUIRE (app::projectFromJson (legacy, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        const auto& e = loaded.mixer[1].effects[0];
        CHECK (e.type == "mrTape");
        CHECK (e.params.size() == 6);
        CHECK (e.params.at ("speed") == Approx (2.0f));
        CHECK (e.params.at ("driveDb") == Approx (11.5f));
        CHECK (e.params.at ("wowFlutter") == Approx (0.25f));
        CHECK (e.params.at ("noiseOn") == Approx (1.0f));
        CHECK (e.params.at ("mix") == Approx (0.5f));
        CHECK (e.params.at ("outputDb") == Approx (-2.0f));
    }
}


TEST_CASE ("Mr Boss saves and reloads all 6 parameters, bypass and window scale, bounds hostile values, and matches its JSON preset file", "[songfile][boss]")
{
    CHECK (dsp::effectTypeFromString ("mrBoss") == dsp::EffectType::mrBoss);
    CHECK (dsp::effectTypeFromString ("mr_boss") == dsp::EffectType::mrBoss);
    CHECK (dsp::effectTypeFromString ("native:mr_boss") == dsp::EffectType::mrBoss);
    CHECK (std::string (dsp::toString (dsp::EffectType::mrBoss)) == "mrBoss");

    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
    REQUIRE (specs.size() == 6);

    SECTION ("6 parameters, host bypass and window scale round-trip next to a neighbouring effect")
    {
        auto original = model::Project::createDemo();
        REQUIRE (original.mixer.size() >= 3);
        const auto tapeId = original.addEffect (1, "mrTape");
        const auto id = original.addEffect (1, "mrBoss");
        REQUIRE (tapeId != model::invalidId);
        REQUIRE (id != model::invalidId);

        auto& fx = *original.findEffect (id);
        const std::map<std::string, float> values {
            { "type", 4.0f }, { "drive", 0.625f }, { "mix", 0.375f }, { "out_db", -7.5f }, { "oversample_4x", 0.0f }, { "active", 0.0f } };
        for (const auto& [key, v] : values)
            fx.params[key] = v;
        fx.bypassed = true;       // the host bypass switch is separate from the ACTIVE parameter
        fx.windowScale = 1.5f;    // the editor's remembered size (guiScale)

        const auto json = app::projectToJson (original);
        CHECK (json.contains ("\"mrBoss\""));

        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() > 1);
        REQUIRE (loaded.mixer[1].effects.size() >= 2);
        const auto& lt = loaded.mixer[1].effects[loaded.mixer[1].effects.size() - 2];
        const auto& lb = loaded.mixer[1].effects.back();

        CHECK (lb.type == "mrBoss");
        CHECK (lb.bypassed);
        CHECK (lb.windowScale == Approx (1.5f));
        REQUIRE (lb.params.size() == 6);
        for (const auto& [key, v] : values)
        {
            INFO (key);
            REQUIRE (lb.params.count (key) == 1);
            CHECK (lb.params.at (key) == Approx (v).margin (1.0e-5));
        }
        CHECK (lt.type == "mrTape");
        CHECK_FALSE (lt.bypassed);
    }

    SECTION ("alias type names deserialize to the same effect")
    {
        const juce::String aliasJson = R"({
            "format": "music-studio-song", "version": 3, "nextId": "100", "bpm": 120.0,
            "mixer": [
                { "name": "Master", "volume": 1.0, "pan": 0.0, "effects": [] },
                { "name": "Vocal", "volume": 0.8, "pan": 0.0, "effects": [
                    { "type": "mr_boss", "windowScale": 1.25, "params": { "type": 0, "drive": 0.5 } },
                    { "type": "native:mr_boss", "windowScale": 0.75, "params": { "out_db": -3.0 } } ] } ] })";
        model::Project loaded;
        REQUIRE (app::projectFromJson (aliasJson, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        CHECK (dsp::effectTypeFromString (loaded.mixer[1].effects[0].type) == dsp::EffectType::mrBoss);
        CHECK (dsp::effectTypeFromString (loaded.mixer[1].effects[1].type) == dsp::EffectType::mrBoss);
        CHECK (loaded.mixer[1].effects[0].windowScale == Approx (1.25f));
        CHECK (loaded.mixer[1].effects[1].windowScale == Approx (0.75f));
        CHECK (loaded.mixer[1].effects[0].params.at ("drive") == Approx (0.5f));
        CHECK (loaded.mixer[1].effects[1].params.at ("out_db") == Approx (-3.0f));
    }

    SECTION ("every factory preset survives a save and reload unchanged")
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrBoss);
        REQUIRE (bank.size() == 23);
        auto original = model::Project::createDemo();
        size_t placed = 0;
        for (const auto& preset : bank)
        {
            const auto id = original.addEffect (1 + static_cast<int> (placed++ / 6), "mrBoss");
            REQUIRE (id != model::invalidId);
            const auto values = dsp::valuesFor (dsp::EffectType::mrBoss, preset);
            for (size_t i = 0; i < specs.size(); ++i)
                original.findEffect (id)->params[specs[i].id] = values[i];
        }
        model::Project loaded;
        REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
        REQUIRE (loaded.mixer.size() >= 4);
        REQUIRE (loaded.mixer[1].effects.size() >= 6);
        for (size_t k = 0; k < bank.size(); ++k)
        {
            INFO (bank[k].id);
            const auto values = dsp::valuesFor (dsp::EffectType::mrBoss, bank[k]);
            const auto& got = loaded.mixer[1 + k / 6].effects[k % 6];
            CHECK (got.type == "mrBoss");
            REQUIRE (got.params.size() == 6);
            for (size_t i = 0; i < specs.size(); ++i)
                CHECK (got.params.at (specs[i].id) == Approx (values[i]).margin (1.0e-5));
        }
    }

    SECTION ("non-finite and huge values are dropped; out-of-range values are clamped when the effect runs")
    {
        const juce::String json = "{\"format\":\"music-studio-song\",\"version\":3,\"nextId\":\"10\",\"bpm\":100,"
            "\"mixer\":[{\"name\":\"Master\"},{\"name\":\"Ch\",\"effects\":[{\"type\":\"mrBoss\",\"windowScale\":42.0,\"params\":{"
            "\"type\":99,\"drive\":1e308,\"mix\":-7.0,\"out_db\":-500,\"oversample_4x\":\"x\",\"active\":3.0}}]}]}";
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        const auto& e = loaded.mixer[1].effects[0];
        CHECK (e.windowScale == Approx (2.0f));   // the editor scale is bounded to 50 .. 200 percent
        CHECK (e.params.count ("drive") == 0);
        CHECK (e.params.count ("oversample_4x") == 0);
        for (const auto& [k, v] : e.params)
            CHECK (std::isfinite (v));

        // Whatever survives the file is bounded by the effect itself, and the effect still renders finite audio.
        auto fx = dsp::createEffect (dsp::EffectType::mrBoss);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (const auto& [k, v] : e.params)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrBoss, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrBoss, "type")) == 5.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrBoss, "mix")) == 0.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrBoss, "out_db")) == -15.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrBoss, "active")) == 1.0f);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            CHECK (fx->param (static_cast<int> (i)) >= specs[i].min);
            CHECK (fx->param (static_cast<int> (i)) <= specs[i].max);
        }
        fx->reset();
        std::vector<float> l (1024, 0.3f), r (1024, -0.3f);
        fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (std::isfinite (l[i]));
            CHECK (std::isfinite (r[i]));
        }
    }

    SECTION ("older songs without Mr Boss load unchanged")
    {
        const juce::String legacy = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,
            "mixer":[{"name":"Master"},{"name":"Ch","effects":[{"type":"mrTape","params":{"speed":2,"driveDb":11.5,"mix":0.5}}]}]})";
        model::Project loaded;
        REQUIRE (app::projectFromJson (legacy, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        CHECK (loaded.mixer[1].effects[0].type == "mrTape");
        CHECK (loaded.mixer[1].effects[0].params.at ("speed") == Approx (2.0f));
    }

    SECTION ("resources/presets/mr_boss_presets.json has exact 23-for-23 parity with BuiltInPresets")
    {
        const auto jsonFile = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory()
                                  .getChildFile ("resources").getChildFile ("presets").getChildFile ("mr_boss_presets.json");
        REQUIRE (jsonFile.existsAsFile());

        juce::var parsed;
        const auto parseResult = juce::JSON::parse (jsonFile.loadFileAsString(), parsed);
        INFO (parseResult.getErrorMessage().toStdString());
        REQUIRE (parseResult.wasOk());
        CHECK (parsed["format"].toString() == "mr-music-studio-factory-presets");
        CHECK (static_cast<int> (parsed["version"]) == 1);
        CHECK (parsed["effect"].toString() == "mrBoss");
        CHECK (parsed["pluginId"].toString() == "native:mr_boss");
        CHECK (parsed["displayName"].toString() == "Mr Boss");
        CHECK (static_cast<bool> (parsed["readOnly"]) == true);

        const auto* arr = parsed["presets"].getArray();
        REQUIRE (arr != nullptr);
        const auto& codeBank = dsp::builtInPresets (dsp::EffectType::mrBoss);
        REQUIRE (codeBank.size() == 23);
        REQUIRE (arr->size() == static_cast<int> (codeBank.size()));

        std::set<std::string> seen;
        for (size_t i = 0; i < codeBank.size(); ++i)
        {
            const auto& jp = (*arr)[static_cast<int> (i)];
            const auto& cp = codeBank[i];
            INFO ("Preset index " << i << ": " << cp.id);
            CHECK (jp["id"].toString().toStdString() == cp.id);
            CHECK (jp["name"].toString().toStdString() == cp.name);
            CHECK (jp["group"].toString().toStdString() == cp.group);
            CHECK (jp["description"].toString().toStdString() == cp.description);
            CHECK (seen.insert (cp.id).second);
            CHECK (cp.name.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (cp.description.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (cp.description.find ("\xe2\x80\x93") == std::string::npos);
            CHECK (static_cast<bool> (jp["readOnly"]) == true);

            const auto* jparams = jp["params"].getDynamicObject();
            REQUIRE (jparams != nullptr);
            CHECK (jparams->getProperties().size() == static_cast<int> (specs.size()));
            REQUIRE (cp.params.size() == specs.size());
            const auto resolved = dsp::valuesFor (dsp::EffectType::mrBoss, cp);
            REQUIRE (resolved.size() == specs.size());
            for (size_t pi = 0; pi < specs.size(); ++pi)
            {
                const auto& spec = specs[pi];
                REQUIRE (jparams->hasProperty (spec.id));
                const float jv = static_cast<float> (static_cast<double> (jparams->getProperty (spec.id)));
                CHECK (jv >= spec.min);
                CHECK (jv <= spec.max);
                CHECK (jv == Approx (resolved[pi]).margin (1.0e-6f));
            }
        }
    }
}


TEST_CASE ("Mr Fab-pi saves and reloads globals, bands, state and window scale, bounds hostile values, and matches its JSON preset file", "[songfile][fabpi]")
{
    CHECK (dsp::effectTypeFromString ("mrFabPi") == dsp::EffectType::mrFabPi);
    CHECK (dsp::effectTypeFromString ("mr_fab_pi") == dsp::EffectType::mrFabPi);
    CHECK (dsp::effectTypeFromString ("native:mr_fab_pi") == dsp::EffectType::mrFabPi);
    CHECK (std::string (dsp::toString (dsp::EffectType::mrFabPi)) == "mrFabPi");

    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrFabPi);
    REQUIRE (specs.size() == 454);
    auto bandId = [] (int band, const char* suffix)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "b%02d_%s", band + 1, suffix);
        return std::string (buf);
    };

    SECTION ("globals, three bands, state, host bypass and window scale round-trip next to a neighbouring effect")
    {
        auto original = model::Project::createDemo();
        REQUIRE (original.mixer.size() >= 3);
        const auto tapeId = original.addEffect (1, "mrTape");
        const auto id = original.addEffect (1, "mrFabPi");
        REQUIRE (tapeId != model::invalidId);
        REQUIRE (id != model::invalidId);

        std::map<std::string, float> values {
            { "processingMode", 2.0f }, { "linearResolution", 3.0f }, { "characterMode", 2.0f }, { "outputGainDb", -2.5f },
            { "outputPan", 0.25f }, { "outputPanMode", 1.0f }, { "gainScale", 0.75f }, { "autoGain", 1.0f }, { "phaseInvert", 1.0f },
            { "active", 0.0f }, { "displayRange", 3.0f }, { "gainQInteraction", 1.0f }, { "soloBand", 5.0f }, { "soloLevelDb", -3.0f },
            { "analyzerRes", 3.0f }, { "analyzerTilt", 6.0f }, { "pianoVisible", 1.0f }, { "channelLayout", 4.0f } };
        // Band 1: dynamic bell on the Mid; band 6: spectral shelf with an external key; band 24: brickwall low cut.
        values[bandId (0, "enabled")] = 1.0f;   values[bandId (0, "shape")] = 0.0f;   values[bandId (0, "freq")] = 2750.5f;
        values[bandId (0, "gain")] = -4.25f;    values[bandId (0, "q")] = 3.5f;       values[bandId (0, "slope")] = 18.5f;
        values[bandId (0, "place")] = 3.0f;     values[bandId (0, "dynRange")] = -9.0f; values[bandId (0, "dynThresh")] = -33.0f;
        values[bandId (0, "dynAttack")] = 0.25f; values[bandId (0, "dynRelease")] = 0.75f; values[bandId (0, "dynTrigger")] = 1.0f;
        values[bandId (0, "dynScLow")] = 120.0f; values[bandId (0, "dynScHigh")] = 4500.0f;
        values[bandId (5, "enabled")] = 1.0f;   values[bandId (5, "shape")] = 3.0f;   values[bandId (5, "freq")] = 8000.0f;
        values[bandId (5, "gain")] = 2.5f;      values[bandId (5, "dynExtSc")] = 1.0f; values[bandId (5, "spectral")] = 1.0f;
        values[bandId (5, "specDensity")] = 0.8f; values[bandId (5, "specTilt")] = 0.0f; values[bandId (5, "dynRange")] = -6.0f;
        values[bandId (23, "enabled")] = 2.0f;  values[bandId (23, "shape")] = 2.0f;  values[bandId (23, "freq")] = 30.0f;
        values[bandId (23, "slope")] = 97.0f;   values[bandId (23, "place")] = 11.0f;

        auto& fx = *original.findEffect (id);
        for (const auto& [key, v] : values)
            fx.params[key] = v;
        fx.bypassed = true;       // the host bypass switch is separate from the Active parameter
        fx.windowScale = 1.5f;    // the editor's remembered size

        // The non-parameter state (EQ Match reference and MIDI Learn mappings) travels in pluginState.
        auto live = dsp::createEffect (dsp::EffectType::mrFabPi);
        std::array<float, dsp::mrFabPi::spectrumPoints> ref {};
        for (int i = 0; i < dsp::mrFabPi::spectrumPoints; ++i)
            ref[static_cast<size_t> (i)] = -70.0f + 25.0f * std::sin (0.05f * static_cast<float> (i));
        dsp::mrFabPi::setReferenceSpectrum (*live, ref.data(), dsp::mrFabPi::spectrumPoints);
        dsp::mrFabPi::setMidiLearnState (*live, "cc74=b01_freq;cc75=b01_gain");
        fx.pluginState = live->saveState();
        REQUIRE_FALSE (fx.pluginState.empty());

        const auto json = app::projectToJson (original);
        CHECK (json.contains ("\"mrFabPi\""));

        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() > 1);
        REQUIRE (loaded.mixer[1].effects.size() >= 2);
        const auto& lt = loaded.mixer[1].effects[loaded.mixer[1].effects.size() - 2];
        const auto& lb = loaded.mixer[1].effects.back();

        CHECK (lb.type == "mrFabPi");
        CHECK (lb.bypassed);
        CHECK (lb.windowScale == Approx (1.5f));
        REQUIRE (lb.params.size() == values.size());
        for (const auto& [key, v] : values)
        {
            INFO (key);
            REQUIRE (lb.params.count (key) == 1);
            CHECK (lb.params.at (key) == Approx (v).margin (1.0e-5));
        }
        CHECK (lt.type == "mrTape");
        CHECK_FALSE (lt.bypassed);
        CHECK (lb.pluginState.str() == fx.pluginState.str());

        // The state loads back into a fresh effect.
        auto restored = dsp::createEffect (dsp::EffectType::mrFabPi);
        restored->loadState (lb.pluginState.str());
        std::array<float, dsp::mrFabPi::spectrumPoints> got {};
        REQUIRE (dsp::mrFabPi::getReferenceSpectrum (*restored, got.data(), dsp::mrFabPi::spectrumPoints));
        for (size_t i = 0; i < got.size(); ++i)
            CHECK (got[i] == Approx (ref[i]).margin (0.1));
        CHECK (dsp::mrFabPi::midiLearnState (*restored) == "cc74=b01_freq;cc75=b01_gain");

        // Applying the loaded values to a live effect gives the same band curve as applying the originals.
        auto a = dsp::createEffect (dsp::EffectType::mrFabPi);
        auto b = dsp::createEffect (dsp::EffectType::mrFabPi);
        for (const auto& [key, v] : values)
            a->setParam (dsp::paramIndex (dsp::EffectType::mrFabPi, key), v);
        for (const auto& [key, v] : lb.params)
            b->setParam (dsp::paramIndex (dsp::EffectType::mrFabPi, key), v);
        for (const double f : { 50.0, 500.0, 2750.0, 9000.0 })
            CHECK (dsp::mrFabPi::evaluateMagnitudeDb (*a, f, 48000.0) == Approx (dsp::mrFabPi::evaluateMagnitudeDb (*b, f, 48000.0)).margin (1.0e-9));
    }

    SECTION ("alias type names deserialize to the same effect")
    {
        const juce::String aliasJson = R"({
            "format": "music-studio-song", "version": 3, "nextId": "100", "bpm": 120.0,
            "mixer": [
                { "name": "Master", "volume": 1.0, "pan": 0.0, "effects": [] },
                { "name": "Bus", "volume": 0.8, "pan": 0.0, "effects": [
                    { "type": "mr_fab_pi", "windowScale": 1.25, "params": { "processingMode": 0, "b01_enabled": 1, "b01_gain": 3.5 } },
                    { "type": "native:mr_fab_pi", "windowScale": 0.75, "params": { "outputGainDb": -3.0 } } ] } ] })";
        model::Project loaded;
        REQUIRE (app::projectFromJson (aliasJson, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        CHECK (dsp::effectTypeFromString (loaded.mixer[1].effects[0].type) == dsp::EffectType::mrFabPi);
        CHECK (dsp::effectTypeFromString (loaded.mixer[1].effects[1].type) == dsp::EffectType::mrFabPi);
        CHECK (loaded.mixer[1].effects[0].windowScale == Approx (1.25f));
        CHECK (loaded.mixer[1].effects[1].windowScale == Approx (0.75f));
        CHECK (loaded.mixer[1].effects[0].params.at ("b01_gain") == Approx (3.5f));
        CHECK (loaded.mixer[1].effects[1].params.at ("outputGainDb") == Approx (-3.0f));
    }

    SECTION ("every factory preset survives a save and reload unchanged")
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrFabPi);
        REQUIRE (bank.size() == 24);
        auto original = model::Project::createDemo();
        if (original.mixer.size() < 6)
            original.mixer.resize (6);
        size_t placed = 0;
        for (const auto& preset : bank)
        {
            const auto id = original.addEffect (1 + static_cast<int> (placed++ / 6), "mrFabPi");
            REQUIRE (id != model::invalidId);
            const auto values = dsp::valuesFor (dsp::EffectType::mrFabPi, preset);
            for (size_t i = 0; i < specs.size(); ++i)
                original.findEffect (id)->params[specs[i].id] = values[i];
        }
        model::Project loaded;
        REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
        REQUIRE (loaded.mixer.size() >= 5);
        for (size_t k = 0; k < bank.size(); ++k)
        {
            INFO (bank[k].id);
            const auto values = dsp::valuesFor (dsp::EffectType::mrFabPi, bank[k]);
            REQUIRE (loaded.mixer[1 + k / 6].effects.size() >= k % 6 + 1);
            const auto& got = loaded.mixer[1 + k / 6].effects[k % 6];
            CHECK (got.type == "mrFabPi");
            // The song file keeps what differs from the default; anything it leaves out is the default.
            REQUIRE (got.params.size() <= specs.size());
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const auto it = got.params.find (specs[i].id);
                const float saved = it != got.params.end() ? it->second : specs[i].defaultValue;
                CHECK (saved == Approx (values[i]).margin (1.0e-5));
            }
        }
    }

    SECTION ("non-finite and huge values are dropped; out-of-range values are clamped when the effect runs; bad state is dropped")
    {
        const juce::String json = "{\"format\":\"music-studio-song\",\"version\":3,\"nextId\":\"10\",\"bpm\":100,"
            "\"mixer\":[{\"name\":\"Master\"},{\"name\":\"Ch\",\"effects\":["
            "{\"type\":\"mrFabPi\",\"windowScale\":42.0,\"pluginState\":\"caf\\u00e9 reference\",\"params\":{"
            "\"processingMode\":99,\"outputGainDb\":-500,\"b01_freq\":1e308,\"b01_gain\":\"x\",\"b02_q\":-7.0,\"b02_slope\":123.0,\"active\":3.0,\"gainScale\":9.0}},"
            "{\"type\":\"mrFabPi\",\"windowScale\":0.01,\"pluginState\":\"mr-fab-pi plain ASCII state\",\"params\":{}}]}]}";
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        const auto& e = loaded.mixer[1].effects[0];
        CHECK (e.windowScale == Approx (2.0f));   // the editor scale is bounded to 50 .. 200 percent
        CHECK (loaded.mixer[1].effects[1].windowScale == Approx (0.5f));
        CHECK (e.params.count ("b01_freq") == 0);
        CHECK (e.params.count ("b01_gain") == 0);
        CHECK (e.pluginState.empty());                                   // non-ASCII state is refused
        CHECK (loaded.mixer[1].effects[1].pluginState == "mr-fab-pi plain ASCII state");
        for (const auto& [k, v] : e.params)
            CHECK (std::isfinite (v));

        auto fx = dsp::createEffect (dsp::EffectType::mrFabPi);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (const auto& [k, v] : e.params)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrFabPi, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrFabPi, "processingMode")) == 2.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrFabPi, "outputGainDb")) == -96.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrFabPi, "b02_q")) == Approx (0.025f));
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrFabPi, "b02_slope")) == 97.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrFabPi, "active")) == 1.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrFabPi, "gainScale")) == 2.0f);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            CHECK (fx->param (static_cast<int> (i)) >= specs[i].min);
            CHECK (fx->param (static_cast<int> (i)) <= specs[i].max);
        }
        fx->loadState (loaded.mixer[1].effects[1].pluginState.str());   // unrecognised state is ignored without harm
        fx->reset();
        std::vector<float> l (2048, 0.3f), r (2048, -0.3f);
        fx->process (l.data(), r.data(), 2048, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (std::isfinite (l[i]));
            CHECK (std::isfinite (r[i]));
        }
    }

    SECTION ("older songs without Mr Fab-pi load unchanged")
    {
        const juce::String legacy = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,
            "mixer":[{"name":"Master"},{"name":"Ch","effects":[{"type":"mrTape","params":{"speed":2,"driveDb":11.5,"mix":0.5}}]}]})";
        model::Project loaded;
        REQUIRE (app::projectFromJson (legacy, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        CHECK (loaded.mixer[1].effects[0].type == "mrTape");
        CHECK (loaded.mixer[1].effects[0].params.at ("speed") == Approx (2.0f));
    }

    SECTION ("resources/presets/mr_fab_pi_presets.json has exact 24-for-24 parity with BuiltInPresets")
    {
        const auto jsonFile = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory()
                                  .getChildFile ("resources").getChildFile ("presets").getChildFile ("mr_fab_pi_presets.json");
        REQUIRE (jsonFile.existsAsFile());

        juce::var parsed;
        const auto parseResult = juce::JSON::parse (jsonFile.loadFileAsString(), parsed);
        INFO (parseResult.getErrorMessage().toStdString());
        REQUIRE (parseResult.wasOk());
        CHECK (parsed["format"].toString() == "mr-music-studio-factory-presets");
        CHECK (static_cast<int> (parsed["version"]) == 1);
        CHECK (parsed["effect"].toString() == "mrFabPi");
        CHECK (parsed["pluginId"].toString() == "native:mr_fab_pi");
        CHECK (parsed["displayName"].toString() == "Mr. Fab-pi");
        CHECK (static_cast<bool> (parsed["readOnly"]) == true);

        const auto* arr = parsed["presets"].getArray();
        REQUIRE (arr != nullptr);
        const auto& codeBank = dsp::builtInPresets (dsp::EffectType::mrFabPi);
        REQUIRE (codeBank.size() == 24);
        REQUIRE (arr->size() == static_cast<int> (codeBank.size()));

        std::set<std::string> seen;
        for (size_t i = 0; i < codeBank.size(); ++i)
        {
            const auto& jp = (*arr)[static_cast<int> (i)];
            const auto& cp = codeBank[i];
            INFO ("Preset index " << i << ": " << cp.id);
            CHECK (jp["id"].toString().toStdString() == cp.id);
            CHECK (jp["name"].toString().toStdString() == cp.name);
            CHECK (jp["group"].toString().toStdString() == cp.group);
            CHECK (jp["description"].toString().toStdString() == cp.description);
            CHECK (seen.insert (cp.id).second);
            CHECK (cp.name.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (cp.description.find ("\xe2\x80\x94") == std::string::npos);
            CHECK (cp.description.find ("\xe2\x80\x93") == std::string::npos);
            CHECK (static_cast<bool> (jp["readOnly"]) == true);

            const auto* jparams = jp["params"].getDynamicObject();
            REQUIRE (jparams != nullptr);
            CHECK (jparams->getProperties().size() == static_cast<int> (cp.params.size()));   // the same parameters are named on both sides
            const auto resolved = dsp::valuesFor (dsp::EffectType::mrFabPi, cp);
            REQUIRE (resolved.size() == specs.size());
            for (size_t pi = 0; pi < specs.size(); ++pi)
            {
                const auto& spec = specs[pi];
                if (jparams->hasProperty (spec.id))
                {
                    const float jv = static_cast<float> (static_cast<double> (jparams->getProperty (spec.id)));
                    CHECK (jv >= spec.min);
                    CHECK (jv <= spec.max);
                    CHECK (jv == Approx (resolved[pi]).margin (1.0e-6f));
                }
                else
                    CHECK (resolved[pi] == Approx (spec.defaultValue));   // not named: the default
            }
            for (const auto& named : cp.params)
                CHECK (jparams->hasProperty (named.first.c_str()));
        }
    }
}

TEST_CASE ("Mr Soother saves and reloads globals, bands, state and window scale, bounds hostile values, and matches its JSON preset file", "[songfile][soother]")
{
    CHECK (dsp::effectTypeFromString ("mrSoother") == dsp::EffectType::mrSoother);
    CHECK (dsp::effectTypeFromString ("mr_soother") == dsp::EffectType::mrSoother);
    CHECK (dsp::effectTypeFromString ("native:mr_soother") == dsp::EffectType::mrSoother);
    CHECK (std::string (dsp::toString (dsp::EffectType::mrSoother)) == "mrSoother");
    CHECK (std::string (dsp::displayName (dsp::EffectType::mrSoother)) == "Mr. Soother");
    CHECK (dsp::supportsSidechain (dsp::EffectType::mrSoother));

    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSoother);
    REQUIRE (specs.size() == 80);
    auto bandId = [] (int band, const char* suffix)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "b%02d_%s", band + 1, suffix);
        return std::string (buf);
    };
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    };

    SECTION ("globals, bands, state, host bypass and window scale round-trip next to a neighbouring effect")
    {
        auto original = model::Project::createDemo();
        REQUIRE (original.mixer.size() >= 3);
        const auto tapeId = original.addEffect (1, "mrTape");
        const auto id = original.addEffect (1, "mrSoother");
        REQUIRE (tapeId != model::invalidId);
        REQUIRE (id != model::invalidId);

        std::map<std::string, float> values {
            { "mode", 1.0f }, { "depth", 72.5f }, { "detail", 81.0f }, { "attackMs", 14.5f }, { "releaseMs", 260.0f },
            { "tiltDetailLo", -12.0f }, { "tiltDetailHi", 15.5f }, { "tiltAttackLo", 1.0f }, { "tiltAttackHi", -0.6f },
            { "tiltReleaseLo", 0.8f }, { "tiltReleaseHi", -0.3f }, { "lowHz", 90.0f }, { "highHz", 12500.0f },
            { "stereoMode", 1.0f }, { "link", 35.0f }, { "focus", -40.0f }, { "keyMode", 1.0f }, { "maxCutDb", 7.5f },
            { "wetTrimDb", 1.5f }, { "mix", 63.0f }, { "outDb", -2.0f }, { "quality", 2.0f }, { "phase", 1.0f }, { "lowLatency", 0.0f } };
        // Band 1: bell; band 3: tilt on the Side; band 8: high cut.
        values[bandId (0, "enabled")] = 1.0f;  values[bandId (0, "shape")] = 0.0f;  values[bandId (0, "freq")] = 2750.5f;
        values[bandId (0, "sens")] = 4.25f;    values[bandId (0, "q")] = 3.5f;      values[bandId (0, "slope")] = 18.0f;
        values[bandId (0, "focus")] = -25.0f;
        values[bandId (2, "enabled")] = 1.0f;  values[bandId (2, "shape")] = 7.0f;  values[bandId (2, "freq")] = 640.0f;
        values[bandId (2, "sens")] = -6.0f;    values[bandId (2, "focus")] = 100.0f;
        values[bandId (7, "enabled")] = 1.0f;  values[bandId (7, "shape")] = 4.0f;  values[bandId (7, "freq")] = 15000.0f;
        values[bandId (7, "slope")] = 48.0f;

        auto& fx = *original.findEffect (id);
        for (const auto& [key, v] : values)
            fx.params[key] = v;
        fx.bypassed = true;       // the host bypass switch is separate from any parameter
        fx.windowScale = 1.75f;   // the editor's remembered size

        auto live = dsp::createEffect (dsp::EffectType::mrSoother);
        fx.pluginState = live->saveState();   // UI and lock state only: printable ASCII
        REQUIRE_FALSE (fx.pluginState.empty());
        CHECK (plainAscii (fx.pluginState.str()));

        const auto json = app::projectToJson (original);
        CHECK (json.contains ("\"mrSoother\""));

        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() > 1);
        REQUIRE (loaded.mixer[1].effects.size() >= 2);
        const auto& lt = loaded.mixer[1].effects[loaded.mixer[1].effects.size() - 2];
        const auto& lb = loaded.mixer[1].effects.back();

        CHECK (lb.type == "mrSoother");
        CHECK (lb.bypassed);
        CHECK (lb.windowScale == Approx (1.75f));
        REQUIRE (lb.params.size() == values.size());
        for (const auto& [key, v] : values)
        {
            INFO (key);
            REQUIRE (lb.params.count (key) == 1);
            CHECK (lb.params.at (key) == Approx (v).margin (1.0e-5));
        }
        CHECK (lt.type == "mrTape");
        CHECK_FALSE (lt.bypassed);
        CHECK (lb.pluginState.str() == fx.pluginState.str());

        // The state loads back into a fresh effect and saves identically.
        auto restored = dsp::createEffect (dsp::EffectType::mrSoother);
        restored->loadState (lb.pluginState.str());
        CHECK (restored->saveState() == fx.pluginState.str());
    }

    SECTION ("alias type names deserialize to the same effect")
    {
        const juce::String aliasJson = R"({
            "format": "music-studio-song", "version": 3, "nextId": "100", "bpm": 120.0,
            "mixer": [
                { "name": "Master", "volume": 1.0, "pan": 0.0, "effects": [] },
                { "name": "Bus", "volume": 0.8, "pan": 0.0, "effects": [
                    { "type": "mr_soother", "windowScale": 1.25, "params": { "depth": 55, "b01_enabled": 1, "b01_sens": 3.5 } },
                    { "type": "native:mr_soother", "windowScale": 0.75, "params": { "outDb": -3.0 } } ] } ] })";
        model::Project loaded;
        REQUIRE (app::projectFromJson (aliasJson, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        CHECK (dsp::effectTypeFromString (loaded.mixer[1].effects[0].type) == dsp::EffectType::mrSoother);
        CHECK (dsp::effectTypeFromString (loaded.mixer[1].effects[1].type) == dsp::EffectType::mrSoother);
        CHECK (loaded.mixer[1].effects[0].windowScale == Approx (1.25f));
        CHECK (loaded.mixer[1].effects[1].windowScale == Approx (0.75f));
        CHECK (loaded.mixer[1].effects[0].params.at ("b01_sens") == Approx (3.5f));
        CHECK (loaded.mixer[1].effects[1].params.at ("outDb") == Approx (-3.0f));
    }

    SECTION ("every one of the 44 factory presets survives a save and reload unchanged")
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrSoother);
        REQUIRE (bank.size() == 44);
        model::Project original;   // empty channels, so the effect order on each channel is exactly the order added
        original.bpm = 120.0;
        original.mixer.resize (9);
        size_t placed = 0;
        for (const auto& preset : bank)
        {
            const auto id = original.addEffect (1 + static_cast<int> (placed++ / 6), "mrSoother");
            REQUIRE (id != model::invalidId);
            const auto values = dsp::valuesFor (dsp::EffectType::mrSoother, preset);
            for (size_t i = 0; i < specs.size(); ++i)
                original.findEffect (id)->params[specs[i].id] = values[i];
            // Each effect also carries its own printable-ASCII state.
            auto live = dsp::createEffect (dsp::EffectType::mrSoother);
            const auto state = live->saveState();
            REQUIRE (plainAscii (state));
            REQUIRE (state.size() <= 65536);
            original.findEffect (id)->pluginState = state;
        }
        model::Project loaded;
        REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
        REQUIRE (loaded.mixer.size() >= 8);
        for (size_t k = 0; k < bank.size(); ++k)
        {
            INFO (bank[k].id);
            const auto values = dsp::valuesFor (dsp::EffectType::mrSoother, bank[k]);
            REQUIRE (loaded.mixer[1 + k / 6].effects.size() >= k % 6 + 1);
            const auto& got = loaded.mixer[1 + k / 6].effects[k % 6];
            CHECK (got.type == "mrSoother");
            CHECK (plainAscii (got.pluginState.str()));
            // The song file keeps what differs from the default; anything it leaves out is the default.
            REQUIRE (got.params.size() <= specs.size());
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const auto it = got.params.find (specs[i].id);
                const float saved = it != got.params.end() ? it->second : specs[i].defaultValue;
                CHECK (saved == Approx (values[i]).margin (1.0e-5));
            }
        }
    }

    SECTION ("non-finite and huge values are dropped; out-of-range values are clamped when the effect runs; bad state is dropped")
    {
        const juce::String json = "{\"format\":\"music-studio-song\",\"version\":3,\"nextId\":\"10\",\"bpm\":100,"
            "\"mixer\":[{\"name\":\"Master\"},{\"name\":\"Ch\",\"effects\":["
            "{\"type\":\"mrSoother\",\"windowScale\":42.0,\"pluginState\":\"caf\\u00e9 state\",\"params\":{"
            "\"quality\":99,\"outDb\":-500,\"b01_freq\":1e308,\"b01_sens\":\"x\",\"b02_q\":-7.0,\"b02_slope\":123.0,\"maxCutDb\":99.0,\"mix\":250.0}},"
            "{\"type\":\"mrSoother\",\"windowScale\":0.01,\"pluginState\":\"not a soother state\",\"params\":{}}]}]}";
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() >= 2);
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        const auto& e = loaded.mixer[1].effects[0];
        CHECK (e.windowScale == Approx (2.0f));   // the editor scale is bounded to 50 .. 200 percent
        CHECK (loaded.mixer[1].effects[1].windowScale == Approx (0.5f));
        CHECK (e.params.count ("b01_freq") == 0);
        CHECK (e.params.count ("b01_sens") == 0);
        CHECK (e.pluginState.empty());   // non-ASCII state is refused
        for (const auto& [k, v] : e.params)
            CHECK (std::isfinite (v));

        auto fx = dsp::createEffect (dsp::EffectType::mrSoother);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (const auto& [k, v] : e.params)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrSoother, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrSoother, "quality")) == 2.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrSoother, "outDb")) == -12.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrSoother, "b02_q")) == Approx (0.3f));
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrSoother, "b02_slope")) == 48.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrSoother, "maxCutDb")) == 12.0f);
        CHECK (fx->param (dsp::paramIndex (dsp::EffectType::mrSoother, "mix")) == 100.0f);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            CHECK (fx->param (static_cast<int> (i)) >= specs[i].min);
            CHECK (fx->param (static_cast<int> (i)) <= specs[i].max);
        }
        const auto before = fx->saveState();
        fx->loadState (loaded.mixer[1].effects[1].pluginState.str());   // unrecognised state is ignored without harm
        CHECK (fx->saveState() == before);
        fx->reset();
        std::vector<float> l (2048, 0.3f), r (2048, -0.3f);
        fx->process (l.data(), r.data(), 2048, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (std::isfinite (l[i]));
            CHECK (std::isfinite (r[i]));
        }
    }

    SECTION ("older songs without Mr Soother load unchanged")
    {
        const juce::String legacy = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":100,
            "mixer":[{"name":"Master"},{"name":"Ch","effects":[{"type":"mrTape","params":{"speed":2,"driveDb":11.5,"mix":0.5}},
            {"type":"studioEq","params":{"resEnabled":1}}]}]})";
        model::Project loaded;
        REQUIRE (app::projectFromJson (legacy, loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 2);
        CHECK (loaded.mixer[1].effects[0].type == "mrTape");
        CHECK (loaded.mixer[1].effects[0].params.at ("speed") == Approx (2.0f));
        CHECK (loaded.mixer[1].effects[1].type == "studioEq");
        CHECK (loaded.mixer[1].effects[1].params.at ("resEnabled") == Approx (1.0f));
    }

    SECTION ("resources/presets/mr_soother_presets.json has exact 44-for-44 parity with BuiltInPresets")
    {
        const auto jsonFile = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory()
                                  .getChildFile ("resources").getChildFile ("presets").getChildFile ("mr_soother_presets.json");
        REQUIRE (jsonFile.existsAsFile());

        juce::var parsed;
        const auto parseResult = juce::JSON::parse (jsonFile.loadFileAsString(), parsed);
        INFO (parseResult.getErrorMessage().toStdString());
        REQUIRE (parseResult.wasOk());
        CHECK (parsed["format"].toString() == "mr-music-studio-factory-presets");
        CHECK (static_cast<int> (parsed["version"]) == 1);
        CHECK (parsed["effect"].toString() == "mrSoother");
        CHECK (parsed["pluginId"].toString() == "native:mr_soother");
        CHECK (parsed["displayName"].toString() == "Mr. Soother");
        CHECK (static_cast<bool> (parsed["readOnly"]) == true);

        const auto* arr = parsed["presets"].getArray();
        REQUIRE (arr != nullptr);
        const auto& codeBank = dsp::builtInPresets (dsp::EffectType::mrSoother);
        REQUIRE (codeBank.size() == 44);
        REQUIRE (arr->size() == static_cast<int> (codeBank.size()));

        std::set<std::string> seen;
        for (size_t i = 0; i < codeBank.size(); ++i)
        {
            const auto& jp = (*arr)[static_cast<int> (i)];
            const auto& cp = codeBank[i];
            INFO ("Preset index " << i << ": " << cp.id);
            CHECK (jp["id"].toString().toStdString() == cp.id);
            CHECK (jp["name"].toString().toStdString() == cp.name);
            CHECK (jp["group"].toString().toStdString() == cp.group);
            CHECK (jp["description"].toString().toStdString() == cp.description);
            CHECK (seen.insert (cp.id).second);
            CHECK (plainAscii (cp.id));
            CHECK (plainAscii (cp.name));
            CHECK (plainAscii (cp.group));
            CHECK (plainAscii (cp.description));
            CHECK (static_cast<bool> (jp["readOnly"]) == true);

            const auto* jparams = jp["params"].getDynamicObject();
            REQUIRE (jparams != nullptr);
            CHECK (jparams->getProperties().size() == static_cast<int> (cp.params.size()));   // the same parameters are named on both sides
            const auto resolved = dsp::valuesFor (dsp::EffectType::mrSoother, cp);
            REQUIRE (resolved.size() == specs.size());
            for (size_t pi = 0; pi < specs.size(); ++pi)
            {
                const auto& spec = specs[pi];
                if (jparams->hasProperty (spec.id))
                {
                    const float jv = static_cast<float> (static_cast<double> (jparams->getProperty (spec.id)));
                    CHECK (jv >= spec.min);
                    CHECK (jv <= spec.max);
                    CHECK (jv == Approx (resolved[pi]).margin (1.0e-6f));
                }
                else
                    CHECK (resolved[pi] == Approx (spec.defaultValue));   // not named: the default
            }
            for (const auto& named : cp.params)
                CHECK (jparams->hasProperty (named.first.c_str()));
        }
    }
}

TEST_CASE ("Retired built-in Mr. Vocal Studio blocks new native creation while preserving legacy songs, chains, automation, sidechain, unknown fields, and coexisting external VST3",
           "[songfile][retired]")
{
    // 1. All three retired native IDs fail new creation and active lookup, without matching display names.
    for (const char* alias : { "mrVocalStudio", "mr_vocal_studio", "native:mr_vocal_studio" })
    {
        CHECK_FALSE (dsp::effectTypeFromString (alias).has_value());
        CHECK (dsp::isRetiredNativeEffectId (alias));
        CHECK (model::isRetiredNativeEffectType (alias));
        CHECK (std::string (model::retiredNativeEffectDisplayName (alias)) == "Mr. Vocal Studio (legacy built-in, unavailable)");
    }
    CHECK_FALSE (model::isRetiredNativeEffectType ("Mr. Vocal Studio"));
    CHECK_FALSE (model::isRetiredNativeEffectType ("plugin"));

    {
        model::Project fresh;
        fresh.mixer.resize (3);
        const auto trId = fresh.addTrack ("Lead Vocal", model::TrackKind::audio);
        const auto clipId = fresh.addAudioClip (trId, "take.wav", 0.0, 4.0);
        for (const char* alias : { "mrVocalStudio", "mr_vocal_studio", "native:mr_vocal_studio" })
        {
            CHECK (fresh.addEffect (1, alias) == model::invalidId);
            CHECK (fresh.addClipEffect (clipId, alias) == model::invalidId);
        }
        CHECK (fresh.mixer[1].effects.empty());

        // External VST3 named "Mr. Vocal Studio" MUST be creatable and NOT treated as retired.
        const auto extId = fresh.addEffect (1, "plugin", "/mock/vst3/Mr. Vocal Studio.vst3");
        REQUIRE (extId != model::invalidId);
        const auto* extFx = fresh.findEffect (extId);
        REQUIRE (extFx != nullptr);
        CHECK (extFx->isPlugin());
        CHECK_FALSE (extFx->isRetiredNative());
    }

    // 2. Legacy .mssong with ALL THREE retired aliases, full 10-slot mixer list, populated params,
    // opaque pluginState, sidechain link, bypass states (true & false), unknown JSON fields,
    // automation lanes, AND a coexisting external VST3 named "Mr. Vocal Studio".
    {
        model::Project base;
        base.bpm = 120.0;
        base.mixer.resize (4);
        base.mixer[1].name = "Lead Vocal";
        base.mixer[2].name = "Key Bus";
        base.mixer[3].name = "External MVS";

        auto jsonText = app::projectToJson (base);
        juce::var root;
        REQUIRE (juce::JSON::parse (jsonText, root).wasOk());
        auto* mixerArr = root["mixer"].getArray();
        REQUIRE (mixerArr != nullptr);
        REQUIRE (mixerArr->size() == 4);

        auto makeFxObj = [] (const char* type, const char* state, bool bypassed, int sidechain,
                             double warmth, const char* extraField, const char* pluginPath = nullptr)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("type", type);
            if (pluginPath != nullptr)
                o->setProperty ("plugin", pluginPath);
            if (state != nullptr)
                o->setProperty ("pluginState", state);
            if (bypassed)
                o->setProperty ("bypassed", true);
            if (sidechain > 0)
                o->setProperty ("sidechain", sidechain);
            o->setProperty ("windowScale", 1.25);
            auto* p = new juce::DynamicObject();
            if (warmth >= 0.0)
                p->setProperty ("macroWarmth", warmth);
            o->setProperty ("params", juce::var (p));
            if (extraField != nullptr)
                o->setProperty ("legacyRackMeta", extraField);
            return juce::var (o);
        };

        // 10 slots on ch 1: neighboring active effects + all 3 retired aliases + coexisting external VST3!
        juce::Array<juce::var> fxList;
        fxList.add (makeFxObj ("eq", nullptr, false, -1, -1.0, nullptr));
        fxList.add (makeFxObj ("mrVocalStudio", "MVS_BLOB_ALIAS_1_OPAQUE", false, 2, 42.5, "rack-v1-meta"));
        fxList.add (makeFxObj ("mrAutoPitch", nullptr, false, -1, -1.0, nullptr));
        fxList.add (makeFxObj ("mr_vocal_studio", "MVS_BLOB_ALIAS_2_BYPASSED", true, 2, 18.0, "rack-v2-meta"));
        fxList.add (makeFxObj ("mrVocalRider", nullptr, false, -1, -1.0, nullptr));
        fxList.add (makeFxObj ("native:mr_vocal_studio", "MVS_BLOB_ALIAS_3_NATIVE", false, 0, 77.0, "rack-v3-meta"));
        fxList.add (makeFxObj ("mrSoother", nullptr, false, -1, -1.0, nullptr));
        fxList.add (makeFxObj ("plugin", "QVJCSVRSQVJZX1ZTVDNfU1RBVEU=", false, -1, -1.0, nullptr, "/mock/vst3/Mr. Vocal Studio.vst3"));
        fxList.add (makeFxObj ("compressor", nullptr, false, -1, -1.0, nullptr));
        fxList.add (makeFxObj ("limiter", nullptr, false, -1, -1.0, nullptr));
        (*mixerArr)[1].getDynamicObject()->setProperty ("effects", fxList);

        // Add automation lanes targeting slot 1 (retired mrVocalStudio) and slot 8 (active compressor).
        juce::Array<juce::var> autoArr;
        auto addLane = [&] (int effectIndex, const char* param, double valA, double valB)
        {
            auto* lo = new juce::DynamicObject();
            lo->setProperty ("target", "effect");
            lo->setProperty ("channel", 1);
            lo->setProperty ("effect", effectIndex);
            lo->setProperty ("param", param);
            lo->setProperty ("enabled", true);
            juce::Array<juce::var> pts;
            pts.add (juce::Array<juce::var> { 0.0, valA });
            pts.add (juce::Array<juce::var> { 4.0, valB });
            lo->setProperty ("points", pts);
            autoArr.add (juce::var (lo));
        };
        addLane (1, "macroWarmth", 20.0, 65.0);
        addLane (8, "threshold", -18.0, -12.0);
        root.getDynamicObject()->setProperty ("automation", autoArr);

        model::Project loaded;
        REQUIRE (app::projectFromJson (juce::JSON::toString (root), loaded).ok());
        REQUIRE (loaded.mixer[1].effects.size() == 10);

        // Verify exact slot order, aliases, bypass flags, sidechain, opaque blobs, unknown fields, and external coexistence.
        CHECK (loaded.mixer[1].effects[0].type == "eq");
        CHECK (loaded.mixer[1].effects[1].type == "mrVocalStudio");
        CHECK (loaded.mixer[1].effects[1].isRetiredNative());
        CHECK_FALSE (loaded.mixer[1].effects[1].bypassed);
        CHECK (loaded.mixer[1].effects[1].sidechain == 2);
        CHECK (loaded.mixer[1].effects[1].pluginState.str() == "MVS_BLOB_ALIAS_1_OPAQUE");
        CHECK (loaded.mixer[1].effects[1].params.at ("macroWarmth") == Approx (42.5f));
        CHECK (loaded.mixer[1].effects[1].unknownFieldsJson.count ("legacyRackMeta") == 1);

        CHECK (loaded.mixer[1].effects[3].type == "mr_vocal_studio");
        CHECK (loaded.mixer[1].effects[3].isRetiredNative());
        CHECK (loaded.mixer[1].effects[3].bypassed);
        CHECK (loaded.mixer[1].effects[3].sidechain == 2);
        CHECK (loaded.mixer[1].effects[3].pluginState.str() == "MVS_BLOB_ALIAS_2_BYPASSED");

        CHECK (loaded.mixer[1].effects[5].type == "native:mr_vocal_studio");
        CHECK (loaded.mixer[1].effects[5].isRetiredNative());
        CHECK_FALSE (loaded.mixer[1].effects[5].bypassed);
        CHECK (loaded.mixer[1].effects[5].pluginState.str() == "MVS_BLOB_ALIAS_3_NATIVE");
        CHECK (loaded.mixer[1].effects[5].params.at ("macroWarmth") == Approx (77.0f));

        // Slot 7: coexisting external VST3 with the same display name is NOT retired and keeps its own state.
        CHECK (loaded.mixer[1].effects[7].isPlugin());
        CHECK_FALSE (loaded.mixer[1].effects[7].isRetiredNative());
        CHECK (loaded.mixer[1].effects[7].pluginPath == "/mock/vst3/Mr. Vocal Studio.vst3");
        CHECK (loaded.mixer[1].effects[7].pluginState.str() == "QVJCSVRSQVJZX1ZTVDNfU1RBVEU=");

        // Automation lanes targeting both the retired placeholder and active following slot stay intact!
        REQUIRE (loaded.automation.size() == 2);
        CHECK (loaded.automation[0].effectId == loaded.mixer[1].effects[1].id);
        CHECK (loaded.automation[0].param == "macroWarmth");
        CHECK (loaded.automation[1].effectId == loaded.mixer[1].effects[8].id);
        CHECK (loaded.automation[1].param == "threshold");
        loaded.pruneAutomation();
        CHECK (loaded.automation.size() == 2);

        // Retired slot inventory reports all 3 retired placeholders (and NOT the external VST3!).
        const auto retiredSlots = loaded.retiredNativeEffectSlots();
        REQUIRE (retiredSlots.size() == 3);
        for (const auto& s : retiredSlots)
            CHECK (s.find ("Mr. Vocal Studio (legacy built-in, unavailable)") != std::string::npos);

        // Save-as and reopen round-trip must be 100% lossless across all 10 slots and automation lanes.
        model::Project reopened;
        REQUIRE (app::projectFromJson (app::projectToJson (loaded), reopened).ok());
        REQUIRE (reopened.mixer[1].effects.size() == 10);
        for (size_t i = 0; i < 10; ++i)
        {
            CHECK (reopened.mixer[1].effects[i].type == loaded.mixer[1].effects[i].type);
            CHECK (reopened.mixer[1].effects[i].pluginPath == loaded.mixer[1].effects[i].pluginPath);
            CHECK (reopened.mixer[1].effects[i].pluginState.str() == loaded.mixer[1].effects[i].pluginState.str());
            CHECK (reopened.mixer[1].effects[i].bypassed == loaded.mixer[1].effects[i].bypassed);
            CHECK (reopened.mixer[1].effects[i].sidechain == loaded.mixer[1].effects[i].sidechain);
            CHECK (reopened.mixer[1].effects[i].params == loaded.mixer[1].effects[i].params);
            CHECK (reopened.mixer[1].effects[i].unknownFieldsJson == loaded.mixer[1].effects[i].unknownFieldsJson);
        }
        REQUIRE (reopened.automation.size() == 2);
        CHECK (reopened.automation[0].effectId == reopened.mixer[1].effects[1].id);
        CHECK (reopened.automation[0].points.size() == 2);
        CHECK (reopened.automation[1].effectId == reopened.mixer[1].effects[8].id);

        // .mschannel save/load round-trip also preserves retired placeholders losslessly.
        const auto chFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("ms-retired-mvs-" + juce::Uuid().toString() + ".mschannel");
        REQUIRE (app::saveChannelState (loaded.mixer[1], chFile).ok());
        model::MixerChannel chBack;
        REQUIRE (app::loadChannelState (chFile, chBack).ok());
        chFile.deleteFile();
        REQUIRE (chBack.effects.size() == 10);
        CHECK (chBack.effects[1].type == "mrVocalStudio");
        CHECK (chBack.effects[1].pluginState.str() == "MVS_BLOB_ALIAS_1_OPAQUE");
        CHECK (chBack.effects[1].unknownFieldsJson.count ("legacyRackMeta") == 1);
        CHECK (chBack.effects[3].type == "mr_vocal_studio");
        CHECK (chBack.effects[3].bypassed);
        CHECK (chBack.effects[5].type == "native:mr_vocal_studio");
        CHECK (chBack.effects[7].isPlugin());
        CHECK (chBack.effects[7].pluginPath == "/mock/vst3/Mr. Vocal Studio.vst3");
    }
}

TEST_CASE ("Mr Lovendor saves and reloads all 8 params, windowScale, malformed clamps, unknown future fields, and preserves legacy songs",
           "[songfile][lovendor]")
{
    CHECK (dsp::effectTypeFromString ("mrLovendor") == dsp::EffectType::mrLovendor);
    CHECK (dsp::effectTypeFromString ("mr_lovendor") == dsp::EffectType::mrLovendor);
    CHECK (dsp::effectTypeFromString ("native:mr_lovendor") == dsp::EffectType::mrLovendor);
    CHECK (std::string (dsp::toString (dsp::EffectType::mrLovendor)) == "mrLovendor");
    CHECK (std::string (dsp::displayName (dsp::EffectType::mrLovendor)) == "Mr Lovendor");
    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::mrLovendor));

    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrLovendor);
    REQUIRE (specs.size() == 8);

    SECTION ("full 8-parameter state, bypass, windowScale, and all 42 factory presets survive save/reload")
    {
        auto original = model::Project::createDemo();
        const auto id = original.addEffect (1, "mrLovendor");
        REQUIRE (id != model::invalidId);
        auto& fx = *original.findEffect (id);
        fx.params["diPower"] = 1.0f;
        fx.params["diLevel"] = 46.0f;
        fx.params["diMix"] = 48.0f;
        fx.params["ndPower"] = 1.0f;
        fx.params["ndFrequency"] = 95.0f;
        fx.params["ndBoost"] = 1.2f;
        fx.params["ndOutput"] = -0.4f;
        fx.params["masterVolume"] = -0.6f;
        fx.bypassed = true;
        fx.windowScale = 1.25f;

        model::Project loaded;
        REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
        REQUIRE (loaded.mixer.size() > 1);
        REQUIRE_FALSE (loaded.mixer[1].effects.empty());
        const auto& back = loaded.mixer[1].effects.back();
        CHECK (back.type == "mrLovendor");
        CHECK (back.bypassed);
        CHECK (back.windowScale == Approx (1.25f));
        CHECK (back.params.at ("diPower") == Approx (1.0f));
        CHECK (back.params.at ("diLevel") == Approx (46.0f));
        CHECK (back.params.at ("diMix") == Approx (48.0f));
        CHECK (back.params.at ("ndPower") == Approx (1.0f));
        CHECK (back.params.at ("ndFrequency") == Approx (95.0f));
        CHECK (back.params.at ("ndBoost") == Approx (1.2f));
        CHECK (back.params.at ("ndOutput") == Approx (-0.4f));
        CHECK (back.params.at ("masterVolume") == Approx (-0.6f));

        // All 42 factory presets survive save and reload identically
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrLovendor);
        REQUIRE (bank.size() == 42);
        model::Project bankProj;
        bankProj.bpm = 120.0;
        bankProj.mixer.resize (10);
        for (size_t i = 0; i < bank.size(); ++i)
        {
            const int ch = 1 + static_cast<int> (i / 6);
            const auto eid = bankProj.addEffect (ch, "mrLovendor");
            REQUIRE (eid != model::invalidId);
            const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, bank[i]);
            for (size_t k = 0; k < specs.size(); ++k)
                bankProj.findEffect (eid)->params[specs[k].id] = vals[k];
        }
        model::Project bankBack;
        REQUIRE (app::projectFromJson (app::projectToJson (bankProj), bankBack).ok());
        for (size_t i = 0; i < bank.size(); ++i)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, bank[i]);
            const auto& got = bankBack.mixer[1 + i / 6].effects[i % 6];
            CHECK (got.type == "mrLovendor");
            for (size_t k = 0; k < specs.size(); ++k)
            {
                const auto it = got.params.find (specs[k].id);
                const float saved = it != got.params.end() ? it->second : specs[k].defaultValue;
                CHECK (saved == Approx (vals[k]).margin (1.0e-5f));
            }
        }
    }

    SECTION ("malformed values, unknown future fields, and legacy songs without Mr Lovendor stay safe")
    {
        const juce::String futureJson = R"({"format":"music-studio-song","version":3,"nextId":"10","bpm":120,
            "mixer":[{"name":"Master"},
                     {"name":"Bass","effects":[{"type":"mrLovendor","windowScale":1.5,"futureFlag":true,
                       "params":{"diPower":1,"diLevel":999.0,"diMix":"bad","ndFrequency":20.0,"ndBoost":50.0,
                                 "masterVolume":-99.0,"futureParam":42.0}}]}]})";
        model::Project loaded;
        REQUIRE (app::projectFromJson (futureJson, loaded).ok());
        REQUIRE (loaded.mixer.size() == 2);
        REQUIRE (loaded.mixer[1].effects.size() == 1);
        const auto& got = loaded.mixer[1].effects.front();
        CHECK (got.type == "mrLovendor");
        CHECK (got.windowScale == Approx (1.5f));

        // Applying loaded params into live DSP clamps every value cleanly to spec bounds
        auto live = dsp::createEffect (dsp::EffectType::mrLovendor);
        REQUIRE (live != nullptr);
        for (const auto& [k, v] : got.params)
            if (const int idx = dsp::paramIndex (dsp::EffectType::mrLovendor, k); idx >= 0)
                live->setParam (idx, v);
        CHECK (live->param (dsp::paramIndex (dsp::EffectType::mrLovendor, "diLevel")) == Approx (100.0f));
        CHECK (live->param (dsp::paramIndex (dsp::EffectType::mrLovendor, "ndFrequency")) == Approx (60.0f));
        CHECK (live->param (dsp::paramIndex (dsp::EffectType::mrLovendor, "ndBoost")) == Approx (10.0f));
        CHECK (live->param (dsp::paramIndex (dsp::EffectType::mrLovendor, "masterVolume")) == Approx (-24.0f));

        // Legacy song without Mr Lovendor retains all pre-existing effects unchanged
        auto legacy = model::Project::createDemo();
        const auto tId = legacy.addEffect (1, "mrTape");
        legacy.findEffect (tId)->params["speed"] = 2.0f;
        const auto mId = legacy.addEffect (1, "mrMachinist");
        legacy.findEffect (mId)->params["drive"] = 4.0f;
        model::Project legacyBack;
        REQUIRE (app::projectFromJson (app::projectToJson (legacy), legacyBack).ok());
        REQUIRE (legacyBack.mixer[1].effects.size() >= 2);
        CHECK (legacyBack.mixer[1].effects[0].type == "mrTape");
        CHECK (legacyBack.mixer[1].effects[0].params.at ("speed") == Approx (2.0f));
        CHECK (legacyBack.mixer[1].effects[1].type == "mrMachinist");
        CHECK (legacyBack.mixer[1].effects[1].params.at ("drive") == Approx (4.0f));
    }
}

TEST_CASE ("v5.1 Routing layout saves signed coords, rack, destinations and visual groups without bumping song version or leaking into channel presets", "[songfile][routing]")
{
    auto p = model::Project::createDemo();
    model::ensureRoutingLayoutKeys (p);

    // Signed negative coordinates + lock + manual pin
    p.mixer[1].routingLayout.placed = true;
    p.mixer[1].routingLayout.x = -142.5f;
    p.mixer[1].routingLayout.y = -88.0f;
    p.mixer[1].routingLayout.manualPin = true;
    p.mixer[1].routingLayout.locked = true;

    // Routing view preferences, camera, rack, movable Master & missing hardware pair 4
    p.routingView.matrixMode = true;
    p.routingView.labelMode = model::RoutingLabelMode::onFocus;
    p.routingView.groupByRole = true;
    p.routingView.maximizedRequested = true;
    p.routingView.hasSavedCamera = true;
    p.routingView.zoom = 0.42f;
    p.routingView.centerX = -60.0f;
    p.routingView.centerY = 125.0f;
    p.routingView.matrixScrollX = 48;
    p.routingView.matrixScrollY = 96;
    p.routingView.rackPlaced = true;
    p.routingView.rackX = 940.0f;
    p.routingView.rackY = -30.0f;
    p.routingView.rackLocked = true;

    auto& masterDst = model::ensureDestinationLayout (p.routingView, 0);
    masterDst.placed = true;
    masterDst.attached = false;
    masterDst.x = 1120.0f;
    masterDst.y = -110.0f;
    masterDst.locked = true;

    auto& pair4Dst = model::ensureDestinationLayout (p.routingView, 4);
    pair4Dst.placed = true;
    pair4Dst.attached = false;
    pair4Dst.x = 1280.0f;
    pair4Dst.y = 210.0f;

    model::RoutingVisualGroup g;
    g.id = "vg_drums";
    g.name = "Drums Cluster";
    g.memberKeys = { p.mixer[1].routingLayout.layoutKey, p.mixer[2].routingLayout.layoutKey };
    g.collapsed = true;
    g.locked = true;
    g.x = -20.0f;
    g.y = 40.0f;
    p.mixer[1].routingLayout.visualGroupId = g.id;
    p.mixer[2].routingLayout.visualGroupId = g.id;
    p.routingView.groups.push_back (g);

    const auto json = app::projectToJson (p);
    CHECK (json.contains ("\"version\": 3"));
    CHECK (json.contains ("\"routingView\""));
    CHECK (json.contains ("\"graphLayout\""));

    model::Project back;
    REQUIRE (app::projectFromJson (json, back).ok());
    CHECK (back.mixer[1].routingLayout.placed);
    CHECK (back.mixer[1].routingLayout.x == Approx (-142.5f));
    CHECK (back.mixer[1].routingLayout.y == Approx (-88.0f));
    CHECK (back.mixer[1].routingLayout.manualPin);
    CHECK (back.mixer[1].routingLayout.locked);

    CHECK (back.routingView.matrixMode);
    CHECK (back.routingView.labelMode == model::RoutingLabelMode::onFocus);
    CHECK (back.routingView.groupByRole);
    CHECK (back.routingView.maximizedRequested);
    CHECK (back.routingView.hasSavedCamera);
    CHECK (back.routingView.zoom == Approx (0.42f));
    CHECK (back.routingView.centerX == Approx (-60.0f));
    CHECK (back.routingView.centerY == Approx (125.0f));
    CHECK (back.routingView.matrixScrollX == 48);
    CHECK (back.routingView.matrixScrollY == 96);
    CHECK (back.routingView.rackPlaced);
    CHECK (back.routingView.rackX == Approx (940.0f));
    CHECK (back.routingView.rackY == Approx (-30.0f));
    CHECK (back.routingView.rackLocked);

    const auto* mBack = model::findDestinationLayout (back.routingView, 0);
    REQUIRE (mBack != nullptr);
    CHECK_FALSE (mBack->attached);
    CHECK (mBack->locked);
    CHECK (mBack->x == Approx (1120.0f));
    CHECK (mBack->y == Approx (-110.0f));

    // Missing hardware pair 4 metadata survives round-trip safely
    const auto* p4Back = model::findDestinationLayout (back.routingView, 4);
    REQUIRE (p4Back != nullptr);
    CHECK (p4Back->x == Approx (1280.0f));
    CHECK (p4Back->y == Approx (210.0f));

    REQUIRE (back.routingView.groups.size() == 1);
    CHECK (back.routingView.groups[0].name == "Drums Cluster");
    CHECK (back.routingView.groups[0].collapsed);
    CHECK (back.routingView.groups[0].locked);
    CHECK (back.routingView.groups[0].memberKeys.size() == 2);

    // Malformed / future routingView data falls back safely without failing song load (SAVE-04)
    auto futureJson = app::projectToJson (model::Project::createDemo());
    futureJson = futureJson.replaceFirstOccurrenceOf ("{", "{\"routingView\": {\"version\": 99, \"zoom\": \"bad\"},");
    model::Project safeLoaded;
    REQUIRE (app::projectFromJson (futureJson, safeLoaded).ok());
    CHECK (safeLoaded.routingView.isDefault());

    // Channel presets (.mschannel) must NEVER include graphLayout (SAVE-03)
    const auto tmpPreset = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile ("ms_routing_save03_test.mschannel");
    REQUIRE (app::saveChannelState (p.mixer[1], tmpPreset).ok());
    const auto presetJson = tmpPreset.loadFileAsString();
    tmpPreset.deleteFile();
    CHECK_FALSE (presetJson.contains ("graphLayout"));
    CHECK_FALSE (presetJson.contains ("\"graph\""));
}

TEST_CASE ("Automation length and segment shapes survive a save and load (ADR-0222)", "[songfile][automation][lanelength]")
{
    model::Project original;
    original.mixer.resize (3);
    const auto id = original.addAutomationLane (model::AutomationTarget::volume, 1);
    auto* lane = original.findLane (id);
    lane->points = { { 0.0, 0.2f, 0.0f, model::AutomationShape::hold }, { 4.0, 0.8f, 0.5f, model::AutomationShape::wave }, { 8.0, 0.1f } };
    model::setLaneSpan (*lane, 2.0, 7.0);
    const auto follows = original.addAutomationLane (model::AutomationTarget::pan, 1);
    original.findLane (follows)->points = { { 0.0, 0.0f } };
    const auto track = original.addTrack ("Automation", model::TrackKind::audio);
    const auto curve = model::autoclips::create (original, original.findLane (id)->mode == model::AutomationMode::read ? *original.findLane (id) : model::AutomationLane {}, "Steps", 4.0,
                                                 { { 0.0, 0.0f, -0.3f, model::AutomationShape::stairs }, { 4.0, 1.0f } });
    REQUIRE (model::autoclips::place (original, track, curve, 0.0) != model::invalidId);

    model::Project loaded;
    const auto json = app::projectToJson (original);
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.automation.size() == 2);
    CHECK (loaded.automation[0].startBeat == 2.0);
    CHECK (loaded.automation[0].lengthBeats == 5.0);
    CHECK (loaded.automation[0].points == original.findLane (id)->points);
    CHECK (loaded.automation[1].followsSong());
    REQUIRE (loaded.automationClips.size() == 1);
    CHECK (loaded.automationClips[0].points == original.automationClips[0].points);
}
