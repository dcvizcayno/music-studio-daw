#include "ms/assistant/SongTools.h"
#include "MixTools.h"

#include <ms/model/Routing.h>
#include <ms/model/Analysis.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Recording.h>
#include <ms/model/Harmony.h>
#include <ms/model/Lyrics.h>
#include <ms/model/Scales.h>

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrVocalStudio.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace ms::assistant
{
    using juce::var;
    using model::Id;

    namespace
    {
        // ---------------------------------------------------------------- JSON helpers
        var obj() { return var (new juce::DynamicObject()); }

        var& put (var& o, const juce::Identifier& key, const var& v)
        {
            o.getDynamicObject()->setProperty (key, v);
            return o;
        }

        var idVar (Id id) { return var (static_cast<juce::int64> (id)); }
        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        float gainToDb (float g) { return g <= 0.00001f ? -100.0f : juce::Decibels::gainToDecibels (g); }
        float dbToGain (double db) { return db <= -99.0 ? 0.0f : juce::Decibels::decibelsToGain (static_cast<float> (db)); }
        double round2 (double v) { return std::round (v * 100.0) / 100.0; }

        bool isNumber (const var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }

        /** Reads arguments with validation. The first problem is kept and reported to the model. */
        class Args
        {
        public:
            explicit Args (const var& input) : in (input) {}

            [[nodiscard]] bool has (const char* key) const { return in.getDynamicObject() != nullptr && in.hasProperty (key) && ! in[key].isVoid(); }
            [[nodiscard]] const var& raw (const char* key) const { static const var none; return has (key) ? in[key] : none; }
            [[nodiscard]] const var& all() const noexcept { return in; }

            std::optional<double> number (const char* key, double lo, double hi, bool required = false)
            {
                if (! has (key))
                {
                    if (required) fail (juce::String ("missing required field '") + key + "'");
                    return std::nullopt;
                }
                const auto& v = in[key];
                if (! isNumber (v))
                {
                    fail (juce::String ("'") + key + "' must be a number");
                    return std::nullopt;
                }
                const auto d = static_cast<double> (v);
                if (! std::isfinite (d) || d < lo || d > hi)
                {
                    fail (juce::String ("'") + key + "' must be between " + juce::String (lo) + " and " + juce::String (hi));
                    return std::nullopt;
                }
                return d;
            }

            std::optional<int> integer (const char* key, int lo, int hi, bool required = false)
            {
                const auto d = number (key, lo, hi, required);
                if (! d) return std::nullopt;
                if (std::floor (*d) != *d)
                {
                    fail (juce::String ("'") + key + "' must be a whole number");
                    return std::nullopt;
                }
                return static_cast<int> (*d);
            }

            std::optional<Id> id (const char* key, bool required = true)
            {
                if (! has (key))
                {
                    if (required) fail (juce::String ("missing required field '") + key + "'");
                    return std::nullopt;
                }
                const auto& v = in[key];
                const auto value = isNumber (v) ? static_cast<juce::int64> (v) : v.toString().getLargeIntValue();
                if (value <= 0)
                {
                    fail (juce::String ("'") + key + "' is not a valid id");
                    return std::nullopt;
                }
                return static_cast<Id> (value);
            }

            std::optional<juce::String> text (const char* key, int maxLength, bool required = false)
            {
                if (! has (key))
                {
                    if (required) fail (juce::String ("missing required field '") + key + "'");
                    return std::nullopt;
                }
                const auto s = in[key].toString().trim();
                if (s.isEmpty() || s.length() > maxLength)
                {
                    fail (juce::String ("'") + key + "' must be 1 to " + juce::String (maxLength) + " characters");
                    return std::nullopt;
                }
                return s;
            }

            std::optional<bool> boolean (const char* key)
            {
                if (! has (key)) return std::nullopt;
                const auto& v = in[key];
                if (! v.isBool())
                {
                    fail (juce::String ("'") + key + "' must be true or false");
                    return std::nullopt;
                }
                return static_cast<bool> (v);
            }

            void fail (const juce::String& e) { if (error.isEmpty()) error = e; }
            [[nodiscard]] bool ok() const { return error.isEmpty(); }

            juce::String error;

        private:
            const var& in;
        };

        // ---------------------------------------------------------------- schema helpers
        var prop (const char* type, const char* description)
        {
            auto p = obj();
            put (p, "type", type);
            put (p, "description", description);
            return p;
        }

        var enumProp (const juce::StringArray& values, const char* description)
        {
            auto p = prop ("string", description);
            juce::Array<var> list;
            for (const auto& v : values) list.add (v);
            put (p, "enum", list);
            return p;
        }

        var schema (std::initializer_list<std::pair<const char*, var>> props, std::initializer_list<const char*> required = {})
        {
            auto s = obj();
            put (s, "type", "object");
            auto ps = obj();
            for (const auto& [k, v] : props) put (ps, k, v);
            put (s, "properties", ps);
            juce::Array<var> req;
            for (auto* r : required) req.add (r);
            put (s, "required", req);
            put (s, "additionalProperties", false);
            return s;
        }

        // ---------------------------------------------------------------- song helpers
        const juce::StringArray drumTypes { "kick", "snare", "hat", "openHat", "clap", "tom" };
        const juce::StringArray synthPresets = []
        {
            juce::StringArray ids;
            for (const auto& preset : model::synth::presets())
                ids.add (preset.id);
            return ids;
        }();
        constexpr int maxPatternBars = 8;
        constexpr int maxNotesPerCall = 512;
        constexpr int maxClipsPerCall = 64;
        constexpr double maxSongBars = 512.0;

        int stepsPerBar (const model::Project& p)
        {
            return std::max (1, static_cast<int> (std::lround (p.beatsPerBar() / model::beatsPerStep)));
        }

        double barToBeat (const model::Project& p, double bar1Based) { return (bar1Based - 1.0) * p.beatsPerBar(); }
        double beatToBar (const model::Project& p, double beat) { return round2 (beat / p.beatsPerBar() + 1.0); }

        bool validMixerChannel (const model::Project& p, int ch) { return ch >= 0 && ch < static_cast<int> (p.mixer.size()); }

        var describeEffect (const model::Effect& e)
        {
            auto o = obj();
            put (o, "effect_id", idVar (e.id));
            put (o, "type", utf8 (e.type));
            if (e.isPlugin())
                put (o, "plugin", juce::File (utf8 (e.pluginPath)).getFileNameWithoutExtension());
            else if (const auto type = dsp::effectTypeFromString (e.type))
            {
                auto params = obj();
                for (const auto& spec : dsp::paramSpecs (*type))
                {
                    const auto it = e.params.find (spec.id);
                    put (params, spec.id, round2 (it != e.params.end() ? it->second : spec.defaultValue));
                }
                put (o, "params", params);
            }
            if (e.bypassed) put (o, "bypassed", true);
            if (e.sidechain > 0) put (o, "sidechain_channel", e.sidechain);
            return o;
        }

        /** "eq: lowCut (Hz 20..1000, default 20), ..." for the add_effect description. */
        juce::String effectCatalogue()
        {
            juce::StringArray lines;
            for (const auto t : dsp::allEffectTypes)
            {
                juce::StringArray params;
                for (const auto& sp : dsp::paramSpecs (t))
                {
                    // Mr. Fab-pi has 24 identical band blocks (b01_* .. b24_*): list the first, summarise the rest.
                    const juce::String id (sp.id);
                    if (t == dsp::EffectType::mrFabPi && id.length() > 4 && id[0] == 'b' && id[3] == '_' && id.substring (1, 3) != "01")
                        continue;
                    // Mr. Soother has 8 identical band blocks (b01_* .. b08_*): list the first, summarise the rest.
                    if (t == dsp::EffectType::mrSoother && id.length() > 4 && id[0] == 'b' && id[3] == '_' && id.substring (1, 3) != "01")
                        continue;
                    // Mr. Vocal Studio has 12 percentage macros (macroWarmth..macroMix): summarise them compactly.
                    if (t == dsp::EffectType::mrVocalStudio && id.startsWith ("macro") && id != "macroWarmth" && id != "macroMix")
                        continue;
                    params.add (juce::String (sp.id) + " (" + (juce::String (sp.unit).isEmpty() ? juce::String() : juce::String (sp.unit) + " ")
                                + juce::String (sp.min) + ".." + juce::String (sp.max) + ", default " + juce::String (sp.defaultValue)
                                + (sp.choices != nullptr ? ", index of " + juce::String (sp.choices) : juce::String()) + ")");
                }
                if (t == dsp::EffectType::mrFabPi)
                    params.add ("b02_*..b24_* (same 18 per-band parameters as b01_* for bands 2..24)");
                if (t == dsp::EffectType::mrSoother)
                    params.add ("b02_*..b08_* (same 7 per-band parameters as b01_* for bands 2..8)");
                if (t == dsp::EffectType::mrVocalStudio)
                    params.add ("macroPresence/Air/Comp/DeEsser/Drive/Tune/Width/Space/Punch/Motion (% 0..100, default 0)");
                lines.add (juce::String (dsp::toString (t)) + ": " + dsp::describe (t) + " Params: " + params.joinIntoString (", ") + ".");
            }
            return lines.joinIntoString ("\n");
        }

        /** Validates and applies a params object to a built-in effect. Returns an error or empty. */
        juce::String applyParams (model::Effect& e, const var& params, juce::StringArray& changes)
        {
            if (params.isVoid())
                return {};
            auto* object = params.getDynamicObject();
            if (object == nullptr)
                return "'params' must be an object of parameter id to number";
            const auto type = dsp::effectTypeFromString (e.type);
            if (! type)
                return "plugin effects have no parameters here; open the plugin window instead";
            std::map<std::string, float> next = e.params;
            for (const auto& prop : object->getProperties())
            {
                const auto id = prop.name.toString();
                const auto index = dsp::paramIndex (*type, id.toStdString());
                if (index < 0)
                    return "'" + id + "' is not a parameter of " + utf8 (e.type);
                const auto& spec = dsp::paramSpecs (*type)[static_cast<size_t> (index)];
                if (! isNumber (prop.value))
                    return "'" + id + "' must be a number";
                const auto v = static_cast<double> (prop.value);
                if (! std::isfinite (v) || v < spec.min || v > spec.max)
                    return "'" + id + "' must be between " + juce::String (spec.min) + " and " + juce::String (spec.max);
                next[id.toStdString()] = static_cast<float> (v);
                changes.add (id + " " + juce::String (v, 2));
            }
            e.params = std::move (next);
            return {};
        }

        juce::String channelLabel (const model::Project& p, int ch)
        {
            return ch == 0 ? juce::String ("master") : "'" + utf8 (p.mixer[static_cast<size_t> (ch)].name) + "'";
        }

        juce::String instrumentLabel (const model::Instrument& i) { return "'" + utf8 (i.name) + "'"; }

        var describeInstrument (const model::Instrument& i)
        {
            auto o = obj();
            put (o, "id", idVar (i.id));
            put (o, "name", utf8 (i.name));
            put (o, "type", i.kind == model::InstrumentKind::soundfont ? juce::String (i.bank == model::gm::drumBank ? "gm_drums" : "gm")
                                                                        : juce::String (model::toString (i.kind)));
            if (i.kind == model::InstrumentKind::synth) put (o, "preset", utf8 (i.preset));
            if (i.kind == model::InstrumentKind::plugin) put (o, "plugin", juce::File (utf8 (i.pluginPath)).getFileNameWithoutExtension());
            if (i.kind == model::InstrumentKind::plugin && i.midiChannel != 1) put (o, "midi_channel", i.midiChannel);
            if (i.kind == model::InstrumentKind::soundfont)
            {
                if (i.bank == model::gm::drumBank)
                    put (o, "kit", juce::String (model::gm::kitName (i.program)));
                else
                {
                    put (o, "sound", juce::String (std::string (model::gm::programName (i.program))));
                    put (o, "gm_program", i.program + 1);
                }
            }
            put (o, "volume_db", round2 (gainToDb (i.volume)));
            put (o, "pan", round2 (i.pan));
            put (o, "muted", i.muted);
            put (o, "mixer_channel", i.mixerChannel);
            return o;
        }

        var describePatternSummary (const model::Project& p, const model::Pattern& pat)
        {
            auto o = obj();
            put (o, "id", idVar (pat.id));
            put (o, "name", utf8 (pat.name));
            put (o, "length_bars", round2 (pat.lengthBeats() / p.beatsPerBar()));
            juce::Array<var> used;
            for (const auto& [instId, lane] : pat.steps)
                if (std::any_of (lane.begin(), lane.end(), [] (auto v) { return v > 0; }))
                    used.addIfNotAlreadyThere (idVar (instId));
            for (const auto& [instId, notes] : pat.notes)
                if (! notes.empty())
                    used.addIfNotAlreadyThere (idVar (instId));
            put (o, "instrument_ids", used);
            return o;
        }

        void updateClipLengths (model::Project& p, const model::Pattern& pat)
        {
            for (auto& t : p.tracks)
                for (auto& c : t.clips)
                    if (c.kind == model::ClipKind::pattern && c.patternId == pat.id)
                        c.lengthBeats = pat.lengthBeats();
        }

        /** The notes of one instrument in a pattern that match the optional filters. */
        struct NoteFilter
        {
            std::optional<int> key;
            std::optional<double> from, to;      // start beat range, [from, to)
            std::optional<int> index;            // position in get_pattern's list, 0-based

            bool matches (const model::Note& n, int i) const
            {
                return (! key || n.key == *key) && (! from || n.startBeat >= *from - 1.0e-6)
                    && (! to || n.startBeat < *to - 1.0e-6) && (! index || i == *index);
            }
        };

        std::optional<NoteFilter> noteFilter (Args& a)
        {
            NoteFilter f;
            if (a.has ("key"))
            {
                const auto k = parseKey (a.raw ("key"));
                if (k < 0) { a.fail ("'key' must be a note name such as C4 or a MIDI number"); return std::nullopt; }
                f.key = k;
            }
            f.from = a.number ("from_beat", 0.0, 4096.0);
            f.to = a.number ("to_beat", 0.0, 4096.0);
            f.index = a.integer ("index", 0, 100000);
            if (! a.ok()) return std::nullopt;
            return f;
        }

        // ---------------------------------------------------------------- tools
        using Handler = ToolResult (*) (model::Project&, Args&);

        ToolResult getSong (model::Project& p, Args&)
        {
            return ToolResult::success (SongTools::describeSong (p), {});
        }

        ToolResult getPattern (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* pat = p.findPattern (*pid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));

            auto o = describePatternSummary (p, *pat);
            put (o, "length_steps", pat->lengthSteps);
            auto lanes = obj();
            for (const auto& [instId, lane] : pat->steps)
            {
                juce::Array<var> on;
                for (size_t s = 0; s < lane.size(); ++s)
                    if (lane[s] > 0) on.add (static_cast<int> (s));
                if (! on.isEmpty()) put (lanes, juce::String (static_cast<juce::int64> (instId)), on);
            }
            put (o, "steps_by_instrument", lanes);

            const auto only = a.id ("instrument_id", false);
            const auto filter = noteFilter (a);
            if (! a.ok() || ! filter) return ToolResult::failure (a.error);
            auto noteLanes = obj();
            for (const auto& [instId, notes] : pat->notes)
            {
                if (only && instId != *only)
                    continue;
                juce::Array<var> list;
                int index = 0;
                for (const auto& n : notes)
                {
                    if (! filter->matches (n, index++))
                        continue;
                    auto nn = obj();
                    put (nn, "index", index - 1);
                    put (nn, "key", keyName (n.key));
                    put (nn, "start_beat", round2 (n.startBeat));
                    put (nn, "length_beats", round2 (n.lengthBeats));
                    put (nn, "velocity", static_cast<int> (std::lround (n.velocity * 127.0f)));
                    list.add (nn);
                }
                if (! list.isEmpty()) put (noteLanes, juce::String (static_cast<juce::int64> (instId)), list);
            }
            put (o, "notes_by_instrument", noteLanes);
            return ToolResult::success (o, {});
        }

        ToolResult setSong (model::Project& p, Args& a)
        {
            const auto bpm = a.number ("bpm", 20.0, 400.0);
            std::optional<std::pair<int, int>> sig;
            if (a.has ("time_signature"))
            {
                const auto t = a.raw ("time_signature").toString();
                const auto num = t.upToFirstOccurrenceOf ("/", false, false).getIntValue();
                const auto den = t.fromFirstOccurrenceOf ("/", false, false).getIntValue();
                if (num >= 1 && num <= 16 && (den == 2 || den == 4 || den == 8 || den == 16))
                    sig = std::make_pair (num, den);
                else
                    a.fail ("'time_signature' must look like 4/4, 3/4, 6/8 (1..16 over 2, 4, 8 or 16)");
            }
            const auto loopOn = a.boolean ("loop_enabled");
            const auto loopStart = a.number ("loop_start_bar", 1.0, maxSongBars);
            const auto loopEnd = a.number ("loop_end_bar", 1.0, maxSongBars + 1.0);
            if (! a.ok()) return ToolResult::failure (a.error);

            // Tempo changes (ADR-0033): replaces the whole map; an empty array removes every change.
            std::optional<std::vector<model::TempoPoint>> tempoChanges;
            if (const auto raw = a.raw ("tempo_changes"); ! raw.isVoid())
            {
                const auto* arr = raw.getArray();
                if (arr == nullptr) return ToolResult::failure ("'tempo_changes' must be an array of {bar, bpm}");
                if (arr->size() > static_cast<int> (model::Project::maxTempoPoints)) return ToolResult::failure ("at most 256 tempo changes");
                std::vector<model::TempoPoint> next;
                for (const auto& pv : *arr)
                {
                    if (! isNumber (pv["bar"]) || ! isNumber (pv["bpm"])) return ToolResult::failure ("each tempo change needs a number 'bar' and 'bpm'");
                    const auto bar = static_cast<double> (pv["bar"]);
                    const auto tempoBpm = static_cast<double> (pv["bpm"]);
                    if (! std::isfinite (bar) || bar <= 1.0 || bar > maxSongBars + 1.0) return ToolResult::failure ("tempo changes go after bar 1 (use bpm for the starting tempo)");
                    if (! std::isfinite (tempoBpm) || tempoBpm < 20.0 || tempoBpm > 400.0) return ToolResult::failure ("tempo change bpm must be 20..400");
                    next.push_back ({ bar, round2 (tempoBpm) });
                }
                tempoChanges = std::move (next);
            }

            juce::StringArray changes;
            if (bpm) { p.setTempo (round2 (*bpm)); changes.add ("tempo " + juce::String (p.bpm) + " BPM"); }
            if (sig)
            {
                p.timeSigNumerator = sig->first;
                p.timeSigDenominator = sig->second;
                changes.add ("time signature " + juce::String (sig->first) + "/" + juce::String (sig->second));
            }
            if (loopStart || loopEnd)
            {
                const auto s = loopStart ? barToBeat (p, *loopStart) : p.loopStartBeat;
                const auto e = loopEnd ? barToBeat (p, *loopEnd) : p.loopEndBeat;
                if (e <= s) return ToolResult::failure ("loop_end_bar must be after loop_start_bar");
                p.loopStartBeat = s;
                p.loopEndBeat = e;
                changes.add ("loop bars " + juce::String (beatToBar (p, s)) + " to " + juce::String (beatToBar (p, e)));
            }
            if (loopOn) { p.loopEnabled = *loopOn; changes.add (*loopOn ? "loop on" : "loop off"); }
            if (tempoChanges)
            {
                p.keepAudioSeconds ([&]   // audio clips keep their seconds (ADR-0033)
                {
                    p.tempoPoints.clear();
                    for (const auto& tc : *tempoChanges)   // bars convert after any time signature change above
                        p.setTempoPoint (barToBeat (p, tc.beat), tc.bpm);
                });
                changes.add (p.tempoPoints.empty() ? juce::String ("no tempo changes") : juce::String (p.tempoPoints.size()) + " tempo changes");
            }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change: give bpm, time_signature, tempo_changes or loop fields");

            p.changed();
            return ToolResult::success (var ("ok"), "Song: " + changes.joinIntoString (", "));
        }

        /** A GM program from "Alto Sax", "strings" or "66" (1-based). */
        std::optional<int> gmProgramFrom (const juce::String& text)
        {
            const auto trimmed = text.trim();
            if (trimmed.containsOnly ("0123456789") && trimmed.isNotEmpty())
            {
                const auto n = trimmed.getIntValue();
                return n >= 1 && n <= 128 ? std::optional (n - 1) : std::nullopt;
            }
            return model::gm::findProgram (trimmed.toStdString());
        }

        std::optional<int> gmKitFrom (const juce::String& text)
        {
            const auto wanted = text.trim().toLowerCase();
            for (const auto& kit : model::gm::kits())
            {
                const auto name = juce::String (std::string (kit.name)).toLowerCase();
                if (name == wanted || name.upToFirstOccurrenceOf (" kit", false, false) == wanted)
                    return kit.program;
            }
            return std::nullopt;
        }

        juce::StringArray gmKitNames()
        {
            juce::StringArray names;
            for (const auto& kit : model::gm::kits())
                names.add (juce::String (std::string (kit.name)));
            return names;
        }

        ToolResult addInstrument (model::Project& p, Args& a)
        {
            const auto name = a.text ("name", 40, true);
            const auto type = a.text ("type", 16, true);
            const auto preset = a.text ("preset", 16);
            const auto sound = a.text ("sound", 60);
            const auto kitText = a.text ("kit", 30);
            if (! a.ok()) return ToolResult::failure (a.error);

            if (*type == "gm" || *type == "gm_drums")
            {
                const bool drums = *type == "gm_drums";
                std::optional<int> program = 0;
                if (drums && kitText)
                    program = gmKitFrom (*kitText);
                else if (! drums && sound)
                    program = gmProgramFrom (*sound);
                if (! program)
                    return ToolResult::failure (drums ? "'kit' must be one of " + gmKitNames().joinIntoString (", ")
                                                      : "unknown General MIDI sound '" + sound.value_or ("") + "': give a GM name such as Acoustic Grand Piano or Alto Sax, or its number 1..128");
                const auto id = p.addInstrument (name->toStdString(), model::InstrumentKind::soundfont);
                auto* inst = p.findInstrument (id);
                inst->bank = drums ? model::gm::drumBank : 0;
                inst->program = *program;
                p.changed();
                return ToolResult::success (describeInstrument (*inst), "Added instrument " + instrumentLabel (*inst) + " ("
                                                                           + juce::String (model::gm::soundName (inst->bank, inst->program)) + ")");
            }

            const auto kind = type == "synth" ? std::optional (model::InstrumentKind::synth)
                                              : (drumTypes.contains (*type) ? model::instrumentKindFromString (type->toStdString()) : std::nullopt);
            if (! kind) return ToolResult::failure ("'type' must be synth or one of " + drumTypes.joinIntoString (", "));
            if (preset && (*kind != model::InstrumentKind::synth || ! synthPresets.contains (*preset)))
                return ToolResult::failure ("'preset' applies to synth only and must be one of " + synthPresets.joinIntoString (", "));

            const auto id = p.addInstrument (name->toStdString(), *kind);
            auto* inst = p.findInstrument (id);
            if (preset) inst->preset = preset->toStdString();
            else if (*kind == model::InstrumentKind::synth) inst->preset = "keys";
            p.changed();

            return ToolResult::success (describeInstrument (*inst), "Added instrument " + instrumentLabel (*inst)
                                                                       + " (" + *type + (preset ? ", " + *preset : juce::String()) + ")");
        }

        ToolResult setInstrument (model::Project& p, Args& a)
        {
            const auto iid = a.id ("instrument_id");
            const auto name = a.text ("name", 40);
            const auto preset = a.text ("preset", 16);
            const auto vol = a.number ("volume_db", -100.0, 2.0);
            const auto pan = a.number ("pan", -1.0, 1.0);
            const auto muted = a.boolean ("muted");
            const auto ch = a.integer ("mixer_channel", 0, model::Project::maxMixerChannels - 1);
            const auto sound = a.text ("sound", 60);
            const auto kitText = a.text ("kit", 30);
            const auto midiChannel = a.integer ("midi_channel", 1, 16);
            if (! a.ok()) return ToolResult::failure (a.error);

            auto* inst = p.findInstrument (*iid);
            if (inst == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*iid)));
            std::optional<int> newProgram;
            if (sound || kitText)
            {
                if (inst->kind != model::InstrumentKind::soundfont)
                    return ToolResult::failure ("'sound' and 'kit' apply to General MIDI instruments (type gm or gm_drums) only");
                if (inst->bank == model::gm::drumBank)
                    newProgram = kitText ? gmKitFrom (*kitText) : std::nullopt;
                else
                    newProgram = sound ? gmProgramFrom (*sound) : std::nullopt;
                if (! newProgram)
                    return ToolResult::failure (inst->bank == model::gm::drumBank ? "give 'kit', one of " + gmKitNames().joinIntoString (", ")
                                                                                  : "give 'sound': a GM name such as Acoustic Grand Piano, or its number 1..128");
            }
            if (preset && (inst->kind != model::InstrumentKind::synth || ! synthPresets.contains (*preset)))
                return ToolResult::failure ("'preset' applies to synth instruments only and must be one of " + synthPresets.joinIntoString (", "));
            if (ch && ! validMixerChannel (p, *ch))
                return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist; the song has 0.." + juce::String (static_cast<int> (p.mixer.size()) - 1));

            juce::StringArray changes;
            if (name) { inst->name = name->toStdString(); changes.add ("renamed"); }
            if (preset) { inst->preset = preset->toStdString(); inst->synth.reset(); changes.add ("preset " + *preset); }
            if (newProgram)
            {
                inst->program = *newProgram;
                changes.add ("sound " + juce::String (model::gm::soundName (inst->bank, inst->program)));
            }
            if (vol) { inst->volume = dbToGain (*vol); changes.add ("volume " + juce::String (*vol, 1) + " dB"); }
            if (pan) { inst->pan = static_cast<float> (*pan); changes.add ("pan " + juce::String (*pan, 2)); }
            if (muted) { inst->muted = *muted; changes.add (*muted ? "muted" : "unmuted"); }
            if (ch) { inst->mixerChannel = *ch; changes.add ("to mixer " + juce::String (*ch)); }
            if (midiChannel) { inst->midiChannel = *midiChannel; changes.add ("MIDI channel " + juce::String (*midiChannel)); }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");

            p.changed();
            return ToolResult::success (describeInstrument (*inst), "Instrument " + instrumentLabel (*inst) + ": " + changes.joinIntoString (", "));
        }

        ToolResult removeInstrument (model::Project& p, Args& a)
        {
            const auto iid = a.id ("instrument_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* inst = p.findInstrument (*iid);
            if (inst == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*iid)));
            const auto label = instrumentLabel (*inst);
            const auto channelGone = model::routing::removeInstrument (p, *iid);   // and its channel when nothing else uses it
            return ToolResult::success (var ("ok"), "Removed instrument " + label + (channelGone ? " and its mixer channel" : ""));
        }

        ToolResult addPattern (model::Project& p, Args& a)
        {
            const auto name = a.text ("name", 40, true);
            const auto bars = a.integer ("length_bars", 1, maxPatternBars);
            if (! a.ok()) return ToolResult::failure (a.error);

            const auto id = p.addPattern (name->toStdString());
            auto* pat = p.findPattern (id);
            pat->lengthSteps = stepsPerBar (p) * bars.value_or (1);
            p.changed();
            return ToolResult::success (describePatternSummary (p, *pat), "Added pattern '" + *name + "'");
        }

        ToolResult setPattern (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto name = a.text ("name", 40);
            const auto bars = a.integer ("length_bars", 1, maxPatternBars);
            if (! a.ok()) return ToolResult::failure (a.error);
            auto* pat = p.findPattern (*pid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));

            juce::StringArray changes;
            if (name) { pat->name = name->toStdString(); changes.add ("renamed"); }
            if (bars)
            {
                pat->lengthSteps = stepsPerBar (p) * *bars;
                for (auto& [instId, lane] : pat->steps)
                    lane.resize (static_cast<size_t> (pat->lengthSteps), 0);
                updateClipLengths (p, *pat);
                changes.add (juce::String (*bars) + (*bars == 1 ? " bar" : " bars"));
            }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            p.changed();
            return ToolResult::success (describePatternSummary (p, *pat), "Pattern '" + utf8 (pat->name) + "': " + changes.joinIntoString (", "));
        }

        ToolResult setSteps (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto iid = a.id ("instrument_id");
            const auto velocity = a.integer ("velocity", 1, 127);
            const auto keep = a.boolean ("keep_existing");
            if (! a.has ("steps") || ! a.raw ("steps").isArray()) a.fail ("'steps' must be an array of step numbers (0-based 16th notes)");
            if (! a.ok()) return ToolResult::failure (a.error);

            auto* pat = p.findPattern (*pid);
            const auto* inst = p.findInstrument (*iid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));
            if (inst == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*iid)));

            std::vector<int> steps;
            for (const auto& s : *a.raw ("steps").getArray())
            {
                if (! isNumber (s)) return ToolResult::failure ("every entry in 'steps' must be a number");
                const auto n = static_cast<int> (s);
                if (n < 0 || n >= pat->lengthSteps)
                    return ToolResult::failure ("step " + juce::String (n) + " is outside the pattern (0.." + juce::String (pat->lengthSteps - 1) + ")");
                steps.push_back (n);
            }

            auto& lane = pat->steps[*iid];
            lane.resize (static_cast<size_t> (pat->lengthSteps), 0);
            if (! keep.value_or (false))
                std::fill (lane.begin(), lane.end(), std::uint8_t { 0 });
            const auto v = static_cast<std::uint8_t> (velocity.value_or (100));
            for (auto s : steps)
                lane[static_cast<size_t> (s)] = v;

            p.changed();
            return ToolResult::success (var (static_cast<int> (steps.size())),
                                        "Pattern '" + utf8 (pat->name) + "': " + juce::String (static_cast<int> (steps.size()))
                                            + " steps for " + instrumentLabel (*inst));
        }

        ToolResult addNotes (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto iid = a.id ("instrument_id");
            const auto replace = a.boolean ("replace_existing");
            if (! a.has ("notes") || ! a.raw ("notes").isArray()) a.fail ("'notes' must be an array of {key, start_beat, length_beats, velocity}");
            if (! a.ok()) return ToolResult::failure (a.error);

            auto* pat = p.findPattern (*pid);
            const auto* inst = p.findInstrument (*iid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));
            if (inst == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*iid)));

            const auto& list = *a.raw ("notes").getArray();
            if (list.size() > maxNotesPerCall) return ToolResult::failure ("at most " + juce::String (maxNotesPerCall) + " notes per call");

            std::vector<model::Note> notes;
            const auto patternBeats = pat->lengthBeats();
            for (int i = 0; i < list.size(); ++i)
            {
                Args n (list.getReference (i));
                const auto key = parseKey (n.raw ("key"));
                const auto start = n.number ("start_beat", 0.0, patternBeats - 0.001, true);
                const auto len = n.number ("length_beats", 0.0625, patternBeats, true);
                const auto vel = n.integer ("velocity", 1, 127);
                if (key < 0) n.fail ("'key' must be a note name like C4, F#3, Bb2 or a MIDI number 0..127");
                if (! n.ok()) return ToolResult::failure ("note " + juce::String (i) + ": " + n.error + " (pattern is " + juce::String (patternBeats) + " beats long)");

                model::Note note;
                note.key = key;
                note.startBeat = *start;
                note.lengthBeats = std::min (*len, patternBeats - *start);
                note.velocity = static_cast<float> (vel.value_or (100)) / 127.0f;
                notes.push_back (note);
            }

            if (replace.value_or (false))
                pat->notes[*iid].clear();
            for (auto& note : notes)
            {
                note.id = p.newId();
                pat->notes[*iid].push_back (note);
            }
            p.changed();
            return ToolResult::success (var (static_cast<int> (notes.size())),
                                        "Pattern '" + utf8 (pat->name) + "': " + juce::String (static_cast<int> (notes.size()))
                                            + " notes for " + instrumentLabel (*inst));
        }

        ToolResult clearPattern (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto iid = a.id ("instrument_id", false);
            if (! a.ok()) return ToolResult::failure (a.error);
            auto* pat = p.findPattern (*pid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));

            if (iid)
            {
                pat->steps.erase (*iid);
                pat->notes.erase (*iid);
                pat->controls.erase (*iid);
            }
            else
            {
                pat->steps.clear();
                pat->notes.clear();
                pat->controls.clear();
            }
            p.changed();
            return ToolResult::success (var ("ok"), "Cleared pattern '" + utf8 (pat->name) + "'" + (iid ? " for one instrument" : ""));
        }

        ToolResult addTrack (model::Project& p, Args& a)
        {
            const auto name = a.text ("name", 40, true);
            const auto ch = a.integer ("mixer_channel", 0, model::Project::maxMixerChannels - 1);
            const auto kindText = a.text ("kind", 10);
            const auto folder = a.id ("folder_id", false);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (ch && ! validMixerChannel (p, *ch)) return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist");
            const auto kind = model::trackKindFromName (kindText ? kindText->toStdString() : std::string ("audio"), model::TrackKind::audio);
            if (kindText && juce::String (model::trackKindName (kind)) != *kindText)
                return ToolResult::failure ("kind must be audio, midi, bus or folder");
            if (kind == model::TrackKind::bus && (! ch || *ch == 0))
                return ToolResult::failure ("a bus track needs mixer_channel: the bus channel it stands for");

            const auto id = p.addTrack (name->toStdString(), kind);
            auto* t = p.findTrack (id);
            if (ch) t->mixerChannel = *ch;
            else (void) model::routing::giveTrackChannel (p, id);   // an audio track gets its own channel (ADR-0056)
            if (folder && ! p.setTrackFolder (id, *folder))
                return ToolResult::failure ("folder_id is not a folder track");
            p.changed();
            auto o = obj();
            put (o, "id", idVar (id));
            return ToolResult::success (o, "Added track '" + *name + "'");
        }

        ToolResult setTrack (model::Project& p, Args& a)
        {
            const auto tid = a.id ("track_id");
            const auto name = a.text ("name", 40);
            const auto muted = a.boolean ("muted");
            const auto solo = a.boolean ("solo");
            const auto position = a.integer ("position", 1, 1000);
            const auto ch = a.integer ("mixer_channel", 0, model::Project::maxMixerChannels - 1);
            const auto armed = a.boolean ("armed");
            const auto inputText = a.text ("input", 20);
            const auto monitorText = a.text ("monitor", 10);
            if (! a.ok()) return ToolResult::failure (a.error);
            auto* t = p.findTrack (*tid);
            if (t == nullptr) return ToolResult::failure ("no track with id " + juce::String (static_cast<juce::int64> (*tid)));
            if (ch && ! validMixerChannel (p, *ch)) return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist");
            model::TrackInput input;
            if (inputText && ! model::TrackInput::parse (inputText->toStdString(), input))
                return ToolResult::failure ("'input' must be a stereo pair such as \"1+2\", one input such as \"3\", or \"none\" (see list_inputs)");
            if (monitorText && *monitorText != "off" && *monitorText != "auto" && *monitorText != "always")
                return ToolResult::failure ("'monitor' must be off, auto or always");
            if ((armed || inputText || monitorText) && ! t->holdsClips())
                return ToolResult::failure ("only audio and MIDI tracks record");

            juce::StringArray changes;
            if (armed)
            {
                if (*armed)   // one armed track at a time, as in the arrangement
                    for (auto& other : p.tracks)
                        other.armed = false;
                t = p.findTrack (*tid);
                t->armed = *armed;
                changes.add (*armed ? "armed" : "disarmed");
            }
            if (inputText) { t->input = input; changes.add ("input " + juce::String (input.name())); }
            if (monitorText)
            {
                t->monitor = *monitorText == "always" ? model::InputMonitor::always
                           : *monitorText == "auto"   ? model::InputMonitor::armed : model::InputMonitor::off;
                changes.add ("monitoring " + *monitorText);
            }
            if (name) { model::routing::renameTrack (p, t->id, name->toStdString()); changes.add ("renamed"); }
            if (muted) { t->muted = *muted; changes.add (*muted ? "muted" : "unmuted"); }
            if (solo) { t->solo = *solo; changes.add (*solo ? "soloed" : "unsoloed"); }
            if (ch) { t->mixerChannel = *ch; changes.add ("to mixer " + juce::String (*ch)); }
            const auto trackName = utf8 (t->name);  // t may move below
            if (position)
            {
                const auto target = std::min (*position, static_cast<int> (p.tracks.size()));
                if (p.trackIndex (*tid) + 1 != target)
                {
                    p.moveTrack (*tid, target - 1);
                    changes.add ("moved to position " + juce::String (target));
                }
            }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            p.changed();
            return ToolResult::success (var ("ok"), "Track '" + trackName + "': " + changes.joinIntoString (", "));
        }

        ToolResult removeTrack (model::Project& p, Args& a)
        {
            const auto tid = a.id ("track_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* t = p.findTrack (*tid);
            if (t == nullptr) return ToolResult::failure ("no track with id " + juce::String (static_cast<juce::int64> (*tid)));
            const auto name = utf8 (t->name);
            const auto clips = static_cast<int> (t->clips.size());
            const auto removed = model::routing::removeTrack (p, *tid);   // with the instruments and channels only it used
            if (! removed.removed)
                return ToolResult::failure ("the track could not be removed");
            p.changed();
            juce::String text = "Removed track '" + name + "'" + (clips > 0 ? " and its " + juce::String (clips) + " clip(s)" : juce::String());
            if (! removed.instruments.empty())
                text << ", " << static_cast<int> (removed.instruments.size()) << " instrument(s) only it played";
            if (removed.channels > 0)
                text << ", " << removed.channels << " unused mixer channel(s)";
            return ToolResult::success (var ("ok"), text);
        }

        ToolResult removeNotes (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto iid = a.id ("instrument_id");
            const auto filter = noteFilter (a);
            if (! a.ok() || ! filter) return ToolResult::failure (a.error);
            auto* pat = p.findPattern (*pid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));
            if (! filter->key && ! filter->from && ! filter->to && ! filter->index)
                return ToolResult::failure ("give key, from_beat/to_beat or index; to remove every note use clear_pattern");
            auto it = pat->notes.find (*iid);
            if (it == pat->notes.end()) return ToolResult::failure ("that instrument has no notes in this pattern");

            auto& notes = it->second;
            int removed = 0, i = 0;
            notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const model::Note& n)
            {
                const auto hit = filter->matches (n, i++);
                removed += hit ? 1 : 0;
                return hit;
            }), notes.end());
            if (removed == 0) return ToolResult::failure ("no note matches; read the notes with get_pattern first");
            p.changed();
            auto o = obj();
            put (o, "removed", removed);
            put (o, "remaining", static_cast<int> (notes.size()));
            return ToolResult::success (o, "Removed " + juce::String (removed) + (removed == 1 ? " note" : " notes")
                                               + " from '" + utf8 (pat->name) + "'");
        }

        ToolResult moveNotes (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto from = a.id ("instrument_id");
            const auto to = a.id ("to_instrument_id");
            const auto filter = noteFilter (a);
            if (! a.ok() || ! filter) return ToolResult::failure (a.error);
            auto* pat = p.findPattern (*pid);
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));
            const auto* target = p.findInstrument (*to);
            if (target == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*to)));
            if (*from == *to) return ToolResult::failure ("the notes already belong to that instrument");
            auto it = pat->notes.find (*from);
            if (it == pat->notes.end()) return ToolResult::failure ("that instrument has no notes in this pattern");

            std::vector<model::Note> keep, moved;
            int i = 0;
            for (const auto& n : it->second)
                (filter->matches (n, i++) ? moved : keep).push_back (n);
            if (moved.empty()) return ToolResult::failure ("no note matches");
            it->second = std::move (keep);
            auto& dest = pat->notes[*to];
            dest.insert (dest.end(), moved.begin(), moved.end());
            std::sort (dest.begin(), dest.end(), [] (const model::Note& x, const model::Note& y) { return x.startBeat < y.startBeat; });
            p.changed();
            return ToolResult::success (var ("ok"), "Moved " + juce::String (static_cast<int> (moved.size())) + " note(s) to " + instrumentLabel (*target));
        }

        ToolResult placePattern (model::Project& p, Args& a)
        {
            const auto tid = a.id ("track_id");
            const auto pid = a.id ("pattern_id");
            const auto startBar = a.number ("start_bar", 1.0, maxSongBars, true);
            const auto repeat = a.integer ("repeat", 1, maxClipsPerCall);
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* t = p.findTrack (*tid);
            const auto* pat = p.findPattern (*pid);
            if (t == nullptr) return ToolResult::failure ("no track with id " + juce::String (static_cast<juce::int64> (*tid)));
            if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));

            const auto count = repeat.value_or (1);
            const auto len = pat->lengthBeats();
            juce::Array<var> ids;
            for (int i = 0; i < count; ++i)
                ids.add (idVar (p.addPatternClip (*tid, *pid, barToBeat (p, *startBar) + i * len)));

            return ToolResult::success (ids, "Placed '" + utf8 (pat->name) + "' on '" + utf8 (t->name) + "' at bar "
                                                 + juce::String (*startBar) + (count > 1 ? " x" + juce::String (count) : juce::String()));
        }

        ToolResult removeClips (model::Project& p, Args& a)
        {
            const auto tid = a.id ("track_id");
            const auto from = a.number ("from_bar", 1.0, maxSongBars + 1.0);
            const auto to = a.number ("to_bar", 1.0, maxSongBars + 1.0);
            if (! a.ok()) return ToolResult::failure (a.error);
            auto* t = p.findTrack (*tid);
            if (t == nullptr) return ToolResult::failure ("no track with id " + juce::String (static_cast<juce::int64> (*tid)));

            const auto s = from ? barToBeat (p, *from) : 0.0;
            const auto e = to ? barToBeat (p, *to) : 1.0e9;
            if (e <= s) return ToolResult::failure ("to_bar must be after from_bar");

            const auto before = t->clips.size();
            t->clips.erase (std::remove_if (t->clips.begin(), t->clips.end(),
                                            [s, e] (const model::Clip& c) { return c.startBeat >= s && c.startBeat < e; }),
                            t->clips.end());
            const auto removed = static_cast<int> (before - t->clips.size());
            p.changed();
            return ToolResult::success (var (removed), "Removed " + juce::String (removed) + " clips from '" + utf8 (t->name) + "'");
        }

        ToolResult splitClips (model::Project& p, Args& a)
        {
            const auto tid = a.id ("track_id");
            const auto at = a.number ("at_bar", 1.0, maxSongBars + 1.0, true);
            if (! a.ok()) return ToolResult::failure (a.error);
            auto* t = p.findTrack (*tid);
            if (t == nullptr) return ToolResult::failure ("no track with id " + juce::String (static_cast<juce::int64> (*tid)));
            const auto name = utf8 (t->name);
            const auto split = p.splitTrackAt (*tid, barToBeat (p, *at));
            if (split == 0) return ToolResult::failure ("no clip on '" + name + "' crosses bar " + juce::String (*at));
            return ToolResult::success (var (split), "Split " + juce::String (split) + " clip(s) on '" + name + "' at bar " + juce::String (*at));
        }

        ToolResult quantize (model::Project& p, Args& a)
        {
            const auto pid = a.id ("pattern_id");
            const auto iid = a.id ("instrument_id");
            const auto grid = a.text ("grid", 8, true);
            const auto strength = a.number ("strength_percent", 0.0, 100.0);
            const auto lengths = a.boolean ("lengths");
            if (! a.ok()) return ToolResult::failure (a.error);
            static const std::map<juce::String, double> grids { { "1/4", 1.0 }, { "1/8", 0.5 }, { "1/16", 0.25 }, { "1/32", 0.125 },
                                                                { "1/8T", 1.0 / 3.0 }, { "1/16T", 1.0 / 6.0 } };
            const auto g = grids.find (*grid);
            if (g == grids.end()) return ToolResult::failure ("grid must be one of 1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T");
            if (p.findPattern (*pid) == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*pid)));
            const auto moved = model::quantizeNotes (p, *pid, *iid, g->second, static_cast<float> (strength.value_or (100.0) / 100.0),
                                                     {}, lengths.value_or (false));
            return ToolResult::success (var (moved), "Quantized " + juce::String (moved) + " note(s) to " + *grid);
        }

        ToolResult editAudioClips (model::Project& p, Args& a)
        {
            const auto tid = a.id ("track_id");
            const auto from = a.number ("from_bar", 1.0, maxSongBars + 1.0);
            const auto to = a.number ("to_bar", 1.0, maxSongBars + 1.0);
            const auto gainDb = a.number ("gain_db", -48.0, 12.0);
            const auto fadeIn = a.number ("fade_in_beats", 0.0, 64.0);
            const auto fadeOut = a.number ("fade_out_beats", 0.0, 64.0);
            const auto fadeShape = a.text ("fade_shape", 16);
            const auto loop = a.boolean ("loop");
            const auto crossfade = a.boolean ("crossfade");
            const auto sourceBpm = a.number ("source_bpm", 0.0, 999.0);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (sourceBpm && *sourceBpm > 0.0 && *sourceBpm < 20.0)
                return ToolResult::failure ("source_bpm must be 20 to 999, or 0 to turn tempo matching off");
            if (fadeShape && ! juce::StringArray { "linear", "fast", "slow", "s-curve" }.contains (*fadeShape))
                return ToolResult::failure ("fade_shape must be linear, fast, slow or s-curve");
            auto* t = p.findTrack (*tid);
            if (t == nullptr) return ToolResult::failure ("no track with id " + juce::String (static_cast<juce::int64> (*tid)));
            if (! gainDb && ! fadeIn && ! fadeOut && ! fadeShape && ! loop && ! crossfade && ! sourceBpm)
                return ToolResult::failure ("nothing to change: give gain_db, fade_in_beats, fade_out_beats, fade_shape, loop, crossfade or source_bpm");
            const auto s = from ? barToBeat (p, *from) : 0.0;
            const auto e = to ? barToBeat (p, *to) : 1.0e9;
            if (e <= s) return ToolResult::failure ("to_bar must be after from_bar");

            int edited = 0;
            for (auto& c : t->clips)
            {
                if (c.kind != model::ClipKind::audio || c.startBeat < s || c.startBeat >= e)
                    continue;
                if (gainDb) c.gain = static_cast<float> (std::pow (10.0, *gainDb / 20.0));
                if (fadeIn) c.fadeInBeats = *fadeIn;
                if (fadeOut) c.fadeOutBeats = *fadeOut;
                if (fadeShape) c.fadeInShape = c.fadeOutShape = model::fadeShapeFromName (fadeShape->toStdString());
                if (loop) c.loop = *loop;
                if (crossfade) c.crossfade = *crossfade;
                if (sourceBpm)
                {
                    if (*sourceBpm > 0.0)
                        model::enableTempoMatch (c, *sourceBpm);   // the app stretches it to the song tempo
                    else
                        model::disableTempoMatch (c);
                }
                c.clampFades();
                ++edited;
            }
            if (edited == 0) return ToolResult::failure ("no audio clips on '" + utf8 (t->name) + "' start in that range");
            p.changed();
            return ToolResult::success (var (edited), "Edited " + juce::String (edited) + " audio clip(s) on '" + utf8 (t->name) + "'");
        }

        ToolResult setMixerChannel (model::Project& p, Args& a)
        {
            const auto ch = a.integer ("channel", 0, model::Project::maxMixerChannels - 1, true);
            const auto name = a.text ("name", 40);
            const auto vol = a.number ("volume_db", -100.0, 2.0);
            const auto pan = a.number ("pan", -1.0, 1.0);
            const auto muted = a.boolean ("muted");
            const auto solo = a.boolean ("solo");
            const auto mono = a.boolean ("mono");
            const auto directOut = a.integer ("direct_out", -1, 4);
            const auto output = a.integer ("output", 0, model::Project::maxMixerChannels - 1);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (! validMixerChannel (p, *ch)) return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist");
            if (*ch == 0 && (solo || name || output)) return ToolResult::failure ("the master channel cannot be renamed, soloed or routed");
            if (output && *output != 0)
            {
                if (! validMixerChannel (p, *output)) return ToolResult::failure ("output channel " + juce::String (*output) + " does not exist");
                auto test = p;
                test.mixer[static_cast<size_t> (*ch)].output = 0;
                if (! test.canRoute (*ch, *output)) return ToolResult::failure ("routing channel " + juce::String (*ch) + " into " + juce::String (*output) + " would create a loop");
            }

            auto& m = p.mixer[static_cast<size_t> (*ch)];
            juce::StringArray changes;
            if (name) { m.name = name->toStdString(); changes.add ("renamed"); }
            if (vol) { m.volume = dbToGain (*vol); changes.add ("volume " + juce::String (*vol, 1) + " dB"); }
            if (pan) { m.pan = static_cast<float> (*pan); changes.add ("pan " + juce::String (*pan, 2)); }
            if (muted) { m.muted = *muted; changes.add (*muted ? "muted" : "unmuted"); }
            if (solo) { m.solo = *solo; changes.add (*solo ? "solo on" : "solo off"); }
            if (mono) { m.mono = *mono; changes.add (*mono ? "mono" : "stereo"); }
            if (output) m.directOut = 0;
            if (directOut && *ch > 0)
            {
                m.directOut = *directOut == 1 ? 0 : *directOut;
                changes.add (*directOut < 0 ? juce::String ("output none") : *directOut <= 1 ? juce::String ("output normal")
                                            : "direct to device outputs " + juce::String (*directOut * 2 - 1) + "/" + juce::String (*directOut * 2));
            }
            if (output) { m.output = *output; changes.add ("output to " + channelLabel (p, *output)); }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            p.changed();
            return ToolResult::success (var ("ok"), "Mixer " + (*ch == 0 ? juce::String ("master") : "'" + utf8 (m.name) + "'") + ": "
                                                         + changes.joinIntoString (", "));
        }

        ToolResult addEffect (model::Project& p, Args& a)
        {
            const auto ch = a.integer ("channel", 0, model::Project::maxMixerChannels - 1, true);
            const auto type = a.text ("type", 20, true);
            const auto key = a.integer ("sidechain_channel", 1, model::Project::maxMixerChannels - 1);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (! validMixerChannel (p, *ch)) return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist");
            const auto fxType = dsp::effectTypeFromString (type->toStdString());
            if (! fxType) return ToolResult::failure ("unknown effect type '" + *type + "'");
            if (static_cast<int> (p.mixer[static_cast<size_t> (*ch)].effects.size()) >= model::MixerChannel::maxEffects)
                return ToolResult::failure ("this channel already has the maximum of " + juce::String (model::MixerChannel::maxEffects) + " effects");
            if (key)
            {
                if (! dsp::supportsSidechain (*fxType)) return ToolResult::failure (*type + " cannot use a sidechain");
                if (! validMixerChannel (p, *key)) return ToolResult::failure ("sidechain channel " + juce::String (*key) + " does not exist");
                if (*ch == 0 || ! p.canRoute (*key, *ch)) return ToolResult::failure ("that sidechain would create a loop");
            }

            model::Effect e;
            e.type = type->toStdString();
            juce::StringArray changes;
            if (const auto problem = applyParams (e, a.raw ("params"), changes); problem.isNotEmpty())
                return ToolResult::failure (problem);
            if (key) e.sidechain = *key;
            e.id = p.newId();
            p.mixer[static_cast<size_t> (*ch)].effects.push_back (e);
            p.changed();
            return ToolResult::success (describeEffect (e), "Added " + juce::String (dsp::displayName (*fxType)) + " on " + channelLabel (p, *ch)
                                                                + (changes.isEmpty() ? juce::String() : " (" + changes.joinIntoString (", ") + ")"));
        }

        ToolResult setEffect (model::Project& p, Args& a)
        {
            const auto id = a.id ("effect_id");
            const auto bypassed = a.boolean ("bypassed");
            const auto key = a.integer ("sidechain_channel", 0, model::Project::maxMixerChannels - 1);
            if (! a.ok()) return ToolResult::failure (a.error);
            int ch = -1;
            auto* e = p.findEffect (*id, &ch);
            if (e == nullptr) return ToolResult::failure ("no effect with id " + juce::String (static_cast<juce::int64> (*id)));

            auto edited = *e;
            juce::StringArray changes;
            if (const auto problem = applyParams (edited, a.raw ("params"), changes); problem.isNotEmpty())
                return ToolResult::failure (problem);
            if (bypassed) { edited.bypassed = *bypassed; changes.add (*bypassed ? "bypassed" : "active"); }
            if (key)
            {
                const auto t = dsp::effectTypeFromString (edited.type);
                if (*key == 0)
                    edited.sidechain = -1;
                else if (! t || ! dsp::supportsSidechain (*t))
                    return ToolResult::failure (utf8 (edited.type) + " cannot use a sidechain");
                else
                {
                    if (! validMixerChannel (p, *key)) return ToolResult::failure ("sidechain channel " + juce::String (*key) + " does not exist");
                    auto test = p;
                    test.findEffect (*id)->sidechain = -1;
                    if (ch == 0 || ! test.canRoute (*key, ch)) return ToolResult::failure ("that sidechain would create a loop");
                    edited.sidechain = *key;
                }
                changes.add (*key == 0 ? juce::String ("no sidechain") : "sidechain from " + channelLabel (p, *key));
            }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            *e = edited;
            p.changed();
            return ToolResult::success (describeEffect (*e), utf8 (e->type) + " on " + channelLabel (p, ch) + ": " + changes.joinIntoString (", "));
        }

        ToolResult removeEffect (model::Project& p, Args& a)
        {
            const auto id = a.id ("effect_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            int ch = -1;
            const auto* e = p.findEffect (*id, &ch);
            if (e == nullptr) return ToolResult::failure ("no effect with id " + juce::String (static_cast<juce::int64> (*id)));
            const auto type = utf8 (e->type);
            auto& list = p.mixer[static_cast<size_t> (ch)].effects;
            list.erase (std::remove_if (list.begin(), list.end(), [&] (const model::Effect& x) { return x.id == *id; }), list.end());
            p.pruneAutomation();   // lanes that drove this effect go with it
            p.changed();
            return ToolResult::success (var ("ok"), "Removed " + type + " from " + channelLabel (p, ch));
        }

        // ---- automation
        juce::String targetName (const model::Project& p, const model::AutomationLane& l)
        {
            if (l.target == model::AutomationTarget::volume) return channelLabel (p, l.channel) + " volume";
            if (l.target == model::AutomationTarget::pan) return channelLabel (p, l.channel) + " pan";
            if (l.target == model::AutomationTarget::sendLevel) return channelLabel (p, l.channel) + " send -> " + channelLabel (p, l.sendTarget);
            auto* e = const_cast<model::Project&> (p).findEffect (l.effectId);
            return channelLabel (p, l.channel) + " " + (e != nullptr ? utf8 (e->type) : juce::String ("effect")) + " " + utf8 (l.param);
        }

        /** Tool values: volume/sendLevel in dB, pan -1..1, an effect parameter in its own units. */
        juce::String toLaneValue (const model::Project& p, const model::AutomationLane& l, double v, float& out)
        {
            if (! std::isfinite (v)) return "values must be numbers";
            switch (l.target)
            {
                case model::AutomationTarget::volume:
                    if (v > 1.9) return "volume values are in dB, at most +1.9";
                    out = v <= -60.0 ? 0.0f : static_cast<float> (std::pow (10.0, v / 20.0));
                    return {};
                case model::AutomationTarget::sendLevel:
                    if (v > model::Send::maxLevelDb) return "send level values are in dB, at most +6.0";
                    out = v <= -60.0 ? 0.0f : static_cast<float> (std::pow (10.0, v / 20.0));
                    return {};
                case model::AutomationTarget::pan:
                    if (v < -1.0 || v > 1.0) return "pan values must be between -1 (left) and 1 (right)";
                    out = static_cast<float> (v);
                    return {};
                case model::AutomationTarget::effectParam:
                {
                    auto* e = const_cast<model::Project&> (p).findEffect (l.effectId);
                    if (e != nullptr && e->isPlugin() && l.param.rfind ("plugin:", 0) == 0)
                    {
                        if (v < 0.0 || v > 1.0) return "plugin parameter values are normalized, from 0 to 1";
                        out = static_cast<float> (v);
                        return {};
                    }
                    const auto type = e != nullptr ? dsp::effectTypeFromString (e->type) : std::nullopt;
                    const auto index = type ? dsp::paramIndex (*type, l.param) : -1;
                    if (index < 0) return "the automated effect no longer exists";
                    const auto& spec = dsp::paramSpecs (*type)[static_cast<size_t> (index)];
                    if (v < spec.min || v > spec.max)
                        return utf8 (l.param) + " values must be between " + juce::String (spec.min) + " and " + juce::String (spec.max);
                    out = static_cast<float> (v);
                    return {};
                }
            }
            return "unknown target";
        }

        double fromLaneValue (const model::AutomationLane& l, float v)
        {
            if (l.target == model::AutomationTarget::volume || l.target == model::AutomationTarget::sendLevel)
                return v <= 0.001f ? -60.0 : round2 (20.0 * std::log10 (static_cast<double> (v)));
            return round2 (v);
        }

        juce::String readPoints (const model::Project& p, model::AutomationLane& l, const var& points)
        {
            const auto* arr = points.getArray();
            if (arr == nullptr || arr->isEmpty()) return "'points' must be a non-empty array of {bar, value}";
            if (arr->size() > 512) return "at most 512 points per call";
            std::vector<model::AutomationPoint> next;
            for (const auto& pv : *arr)
            {
                if (! isNumber (pv["bar"]) || ! isNumber (pv["value"])) return "each point needs a number 'bar' and 'value'";
                const auto bar = static_cast<double> (pv["bar"]);
                if (! std::isfinite (bar) || bar < 1.0 || bar > maxSongBars + 1.0) return "bars run from 1 to " + juce::String (maxSongBars + 1.0);
                float value = 0.0f;
                if (const auto problem = toLaneValue (p, l, static_cast<double> (pv["value"]), value); problem.isNotEmpty())
                    return problem;
                float bend = 0.0f;
                if (pv.hasProperty ("bend"))
                {
                    if (! isNumber (pv["bend"]) || std::abs (static_cast<double> (pv["bend"])) > 1.0) return "'bend' must be a number from -1 to 1";
                    bend = static_cast<float> (static_cast<double> (pv["bend"]));
                }
                next.push_back ({ barToBeat (p, bar), value, bend });
            }
            l.points.clear();
            for (const auto& pt : next)
                l.setPoint (pt);
            return {};
        }

        ToolResult addAutomation (model::Project& p, Args& a)
        {
            const auto ch = a.integer ("channel", 0, model::Project::maxMixerChannels - 1, true);
            const auto target = a.text ("target", 20, true);
            const auto effectId = a.id ("effect_id", false);
            const auto param = a.text ("param", 40);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (! validMixerChannel (p, *ch)) return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist");

            model::AutomationTarget t;
            if (*target == "volume") t = model::AutomationTarget::volume;
            else if (*target == "pan") t = model::AutomationTarget::pan;
            else if (*target == "effect") t = model::AutomationTarget::effectParam;
            else return ToolResult::failure ("target must be volume, pan or effect");
            if (t == model::AutomationTarget::pan && *ch == 0) return ToolResult::failure ("the master has no pan");

            std::string paramId;
            model::Id fx = model::invalidId;
            if (t == model::AutomationTarget::effectParam)
            {
                if (! effectId || ! param) return ToolResult::failure ("effect automation needs effect_id and param");
                int owner = -1;
                const auto* e = p.findEffect (*effectId, &owner);
                if (e == nullptr || owner != *ch) return ToolResult::failure ("no effect with that id on this channel");
                if (e->isPlugin())
                {
                    if (! param->startsWith ("plugin:") || param->length() <= 7)
                        return ToolResult::failure ("a plugin parameter is named 'plugin:<parameter id>', as get_song reports it on a lane the user made");
                }
                else
                {
                    const auto type = dsp::effectTypeFromString (e->type);
                    if (! type || dsp::paramIndex (*type, param->toStdString()) < 0) return ToolResult::failure ("'" + *param + "' is not a parameter of " + utf8 (e->type));
                }
                paramId = param->toStdString();
                fx = *effectId;
            }

            const auto existed = p.findLaneFor (t, *ch, fx, paramId) != nullptr;
            model::AutomationLane lane;   // validate the points before changing the song
            lane.target = t;
            lane.channel = *ch;
            lane.effectId = fx;
            lane.param = paramId;
            if (const auto problem = readPoints (p, lane, a.raw ("points")); problem.isNotEmpty())
                return ToolResult::failure (problem);

            const auto id = p.addAutomationLane (t, *ch, fx, paramId);
            if (id == model::invalidId) return ToolResult::failure ("the song already has the maximum of " + juce::String (static_cast<int> (model::Project::maxAutomationLanes)) + " lanes");
            auto* l = p.findLane (id);
            l->points = lane.points;
            l->enabled = true;
            p.changed();
            auto o = obj();
            put (o, "lane_id", idVar (id));
            return ToolResult::success (o, juce::String (existed ? "Replaced" : "Added") + " automation for " + targetName (p, *l)
                                           + " (" + juce::String (static_cast<int> (l->points.size())) + " points)");
        }

        ToolResult setAutomation (model::Project& p, Args& a)
        {
            const auto id = a.id ("lane_id");
            const auto enabled = a.boolean ("enabled");
            const auto mode = a.text ("mode", 8);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (mode && ! juce::StringArray { "read", "touch", "latch", "write", "off", "trim" }.contains (*mode))
                return ToolResult::failure ("mode must be off, read, touch, latch, write or trim");
            auto* l = p.findLane (*id);
            if (l == nullptr) return ToolResult::failure ("no automation lane with id " + juce::String (static_cast<juce::int64> (*id)));
            juce::StringArray changes;
            if (! a.raw ("points").isVoid())
            {
                auto edited = *l;
                if (const auto problem = readPoints (p, edited, a.raw ("points")); problem.isNotEmpty())
                    return ToolResult::failure (problem);
                l->points = std::move (edited.points);
                changes.add (juce::String (static_cast<int> (l->points.size())) + " points");
            }
            if (enabled) { l->enabled = *enabled; changes.add (*enabled ? "on" : "off"); }
            if (mode) { l->mode = model::automationModeFromName (mode->toStdString()); changes.add ("mode " + *mode); }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            p.changed();
            return ToolResult::success (var ("ok"), "Automation for " + targetName (p, *l) + ": " + changes.joinIntoString (", "));
        }

        ToolResult removeAutomation (model::Project& p, Args& a)
        {
            const auto id = a.id ("lane_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* l = p.findLane (*id);
            if (l == nullptr) return ToolResult::failure ("no automation lane with id " + juce::String (static_cast<juce::int64> (*id)));
            const auto name = targetName (p, *l);
            p.removeAutomationLane (*id);
            return ToolResult::success (var ("ok"), "Removed automation for " + name);
        }

        ToolResult inspectVocalStudio (model::Project& p, Args& a)
        {
            const auto id = a.id ("effect_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            int ch = -1;
            const model::Effect* fx = nullptr;
            for (size_t c = 0; c < p.mixer.size(); ++c)
                for (const auto& e : p.mixer[c].effects)
                    if (e.id == *id) { ch = static_cast<int> (c); fx = &e; }
            if (fx == nullptr)
                return ToolResult::failure ("no effect with id " + juce::String (static_cast<juce::int64> (*id)));
            if (dsp::effectTypeFromString (fx->type) != dsp::EffectType::mrVocalStudio)
                return ToolResult::failure ("effect is not Mr. Vocal Studio");

            dsp::mrVocalStudio::RackState rs = dsp::mrVocalStudio::defaultRackState();
            const std::string blob = fx->pluginState.str();
            if (! blob.empty())
                (void) dsp::mrVocalStudio::decodeState (blob, rs);

            auto root = obj();
            put (root, "effect_id", idVar (fx->id));
            put (root, "channel", ch);
            put (root, "bypassed", fx->bypassed);
            put (root, "active_preset", utf8 (rs.activePresetId));
            put (root, "active_workspace", rs.activeWorkspace);
            put (root, "active_macro_bank", rs.activeMacroBank);
            auto outer = obj();
            for (const auto& sp : dsp::mrVocalStudio::specs())
            {
                const auto it = fx->params.find (sp.id);
                put (outer, sp.id, round2 (it != fx->params.end() ? it->second : sp.defaultValue));
            }
            put (root, "outer_params", outer);
            juce::Array<var> stages;
            for (const auto& c : rs.children)
            {
                auto co = obj();
                put (co, "child_id", utf8 (c.childId));
                put (co, "type", utf8 (c.effectType));
                put (co, "bypassed", c.bypassed);
                put (co, "macro_linked", c.macroLinked);
                put (co, "locked", c.locked);
                stages.add (co);
            }
            put (root, "stages", stages);
            return ToolResult::success (root, "Inspected Mr. Vocal Studio on " + channelLabel (p, ch));
        }

        ToolResult proposeVocalStudioEdit (model::Project& p, Args& a)
        {
            const auto id = a.id ("effect_id");
            const auto childId = a.text ("child_id", 64);
            const auto childBypass = a.boolean ("child_bypass");
            const auto reason = a.text ("reason", 200);
            if (! a.ok()) return ToolResult::failure (a.error);

            int ch = -1;
            model::Effect* fx = nullptr;
            for (size_t c = 0; c < p.mixer.size(); ++c)
                for (auto& e : p.mixer[c].effects)
                    if (e.id == *id) { ch = static_cast<int> (c); fx = &e; }
            if (fx == nullptr)
                return ToolResult::failure ("no effect with id " + juce::String (static_cast<juce::int64> (*id)));
            if (dsp::effectTypeFromString (fx->type) != dsp::EffectType::mrVocalStudio)
                return ToolResult::failure ("effect is not Mr. Vocal Studio");

            juce::StringArray changes;
            if (const auto err = applyParams (*fx, a.raw ("outer_params"), changes); err.isNotEmpty())
                return ToolResult::failure (err);

            if (childId || childBypass || ! a.raw ("child_params").isVoid())
            {
                if (! childId)
                    return ToolResult::failure ("child_id is required when editing a rack stage");
                dsp::mrVocalStudio::RackState rs = dsp::mrVocalStudio::defaultRackState();
                const std::string blob = fx->pluginState.str();
                if (! blob.empty())
                    (void) dsp::mrVocalStudio::decodeState (blob, rs);
                auto it = std::find_if (rs.children.begin(), rs.children.end(),
                                        [&] (const auto& c) { return c.childId == childId->toStdString(); });
                if (it == rs.children.end())
                    return ToolResult::failure ("unknown stage child_id '" + *childId + "'");
                if (it->locked)
                    return ToolResult::failure ("stage '" + *childId + "' is locked by the user");
                if (! dsp::mrVocalStudio::isAllowedChildType (it->effectType))
                    return ToolResult::failure ("disallowed stage type");
                if (childBypass)
                {
                    it->bypassed = *childBypass;
                    changes.add (*childId + (*childBypass ? " bypassed" : " active"));
                }
                if (! a.raw ("child_params").isVoid())
                {
                    auto* cp = a.raw ("child_params").getDynamicObject();
                    if (cp == nullptr)
                        return ToolResult::failure ("child_params must be an object");
                    const auto childEt = dsp::effectTypeFromString (it->effectType);
                    for (const auto& prop : cp->getProperties())
                    {
                        const auto pid = prop.name.toString();
                        if (! isNumber (prop.value))
                            return ToolResult::failure ("'" + pid + "' must be a number");
                        const float val = static_cast<float> (static_cast<double> (prop.value));
                        if (! std::isfinite (val))
                            return ToolResult::failure ("'" + pid + "' must be finite");
                        if (childEt)
                        {
                            const int idx = dsp::paramIndex (*childEt, pid.toStdString());
                            if (idx < 0)
                                return ToolResult::failure ("unknown parameter '" + pid + "' for " + utf8 (it->effectType));
                            const auto& sp = dsp::paramSpecs (*childEt)[static_cast<size_t> (idx)];
                            if (val < sp.min || val > sp.max)
                                return ToolResult::failure ("'" + pid + "' out of range");
                        }
                        it->params[pid.toStdString()] = val;
                        changes.add (*childId + "." + pid + "=" + juce::String (val, 2));
                    }
                }
                fx->pluginState = model::SharedBlob (dsp::mrVocalStudio::encodeState (rs));
            }
            if (changes.isEmpty())
                return ToolResult::failure ("no vocal studio changes specified");
            p.changed();
            auto out = obj();
            put (out, "status", "ok");
            put (out, "changes", changes.joinIntoString (", "));
            if (reason) put (out, "reason", *reason);
            return ToolResult::success (out, "Mr. Vocal Studio on " + channelLabel (p, ch) + ": " + changes.joinIntoString (", "));
        }

        // ---- analysis (ADR-0025)
        ToolResult analyzeNotes (model::Project& p, Args& a)
        {
            const auto instId = a.id ("instrument_id");
            const auto patId = a.id ("pattern_id", false);
            const auto per = a.number ("chord_every_beats", 0.5, 64.0);
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* inst = p.findInstrument (*instId);
            if (inst == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*instId)));

            std::vector<model::Note> notes;
            double length = 0.0, offset = 0.0;
            if (patId)
            {
                const auto* pat = p.findPattern (*patId);
                if (pat == nullptr) return ToolResult::failure ("no pattern with id " + juce::String (static_cast<juce::int64> (*patId)));
                if (const auto it = pat->notes.find (*instId); it != pat->notes.end())
                    notes = it->second;
                length = pat->lengthBeats();
            }
            else
            {
                notes = model::notation::arrangedNotes (p, *instId);
                for (const auto& n : notes)
                    length = std::max (length, n.startBeat + n.lengthBeats);
                offset = 1.0;   // song positions are reported as bars
            }
            if (notes.empty())
                return ToolResult::failure (juce::String::fromUTF8 (inst->name.c_str()) + " has no piano-roll notes there");

            const auto key = model::notation::detectKey (notes);
            auto o = obj();
            put (o, "instrument", juce::String::fromUTF8 (inst->name.c_str()));
            put (o, "notes", static_cast<int> (notes.size()));
            put (o, "key", juce::String::fromUTF8 (model::notation::keyName (key).c_str()));
            int low = 127, high = 0;
            double velocity = 0.0;
            for (const auto& n : notes)
            {
                low = std::min (low, n.key);
                high = std::max (high, n.key);
                velocity += n.velocity;
            }
            put (o, "lowest", juce::String::fromUTF8 (model::analysis::noteName (low, key).c_str()));
            put (o, "highest", juce::String::fromUTF8 (model::analysis::noteName (high, key).c_str()));
            put (o, "average_velocity", round2 (velocity / static_cast<double> (notes.size())));
            put (o, "notes_per_bar", round2 (static_cast<double> (notes.size()) / std::max (1.0, length / p.beatsPerBar())));

            const auto hands = model::analysis::splitHands (notes);
            const auto right = static_cast<int> (std::count (hands.begin(), hands.end(), true));
            put (o, "right_hand_notes", right);
            put (o, "left_hand_notes", static_cast<int> (notes.size()) - right);

            const auto window = per ? *per : p.beatsPerBar();
            const auto chords = model::analysis::chordsOver (notes, length, window);
            juce::Array<var> list;
            std::string last;
            for (size_t w = 0; w < chords.size() && list.size() < 256; ++w)
            {
                const auto name = chords[w].strength >= 0.6 ? model::analysis::chordName (chords[w], key) : std::string();
                if (name == last)
                    continue;
                last = name;
                auto c = obj();
                const auto beat = static_cast<double> (w) * window;
                if (patId) put (c, "beat", round2 (beat));
                else       put (c, "bar", round2 (beat / p.beatsPerBar() + offset));
                put (c, "chord", name.empty() ? var ("none") : var (juce::String::fromUTF8 (name.c_str())));
                list.add (c);
            }
            put (o, "chords", list);
            return ToolResult::success (o, {});
        }

        ToolResult splitHandsTool (model::Project& p, Args& a)
        {
            const auto instId = a.id ("instrument_id");
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto* inst = p.findInstrument (*instId);
            if (inst == nullptr) return ToolResult::failure ("no instrument with id " + juce::String (static_cast<juce::int64> (*instId)));
            const auto name = juce::String::fromUTF8 (inst->name.c_str());
            const auto left = model::analysis::splitIntoHands (p, *instId);
            if (left == model::invalidId)
                return ToolResult::failure (name + " is a drum kit or has no notes for a left hand");
            auto o = obj();
            put (o, "left_hand_instrument_id", static_cast<juce::int64> (left));
            return ToolResult::success (o, "Split " + name + " into right and left hands");
        }

        // ---- looper (ADR-0023): the co-producer arranges pads; recording and launching stay with the user
        ToolResult setLooper (model::Project& p, Args& a)
        {
            const auto bars = a.integer ("record_bars", 0, model::Looper::maxRecordBars);
            const auto launch = a.text ("launch", 8);
            const auto bank = a.integer ("pads_shown", 8, 16);
            const auto hear = a.boolean ("hear_input");
            const auto capture = a.boolean ("capture_performance");
            const auto freeTempo = a.boolean ("first_loop_sets_tempo");
            if (! a.ok()) return ToolResult::failure (a.error);
            juce::StringArray changes;
            if (bars)
            {
                p.looper.recordBars = *bars;
                changes.add (*bars == 0 ? juce::String ("records until pressed again") : "records " + juce::String (*bars) + " bars");
            }
            if (launch)
            {
                const auto q = launch->toLowerCase();
                if (q != "bar" && q != "beat" && q != "off" && q != "loop") return ToolResult::failure ("launch must be bar, beat, loop or off");
                p.looper.quantize = q == "beat" ? model::LaunchQuantize::beat : q == "off" ? model::LaunchQuantize::off
                                  : q == "loop" ? model::LaunchQuantize::loop : model::LaunchQuantize::bar;
                changes.add ("launches on the next " + q);
            }
            if (bank)
            {
                if (*bank != 8 && *bank != 16) return ToolResult::failure ("pads_shown must be 8 or 16");
                p.looper.bankSize = *bank;
                changes.add ("shows " + juce::String (*bank) + " pads");
            }
            if (hear)      { p.looper.hearInput = *hear; changes.add (*hear ? "hears the input" : "input not heard"); }
            if (capture)   { p.looper.capturePerformance = *capture; changes.add (*capture ? "writes performances to tracks" : "keeps performances off the tracks"); }
            if (freeTempo) { p.looper.firstLoopSetsTempo = *freeTempo; changes.add (*freeTempo ? "first loop sets the tempo" : "fixed tempo"); }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            p.changed();
            return ToolResult::success (var ("ok"), "Looper " + changes.joinIntoString (", "));
        }

        // ---------------------------------------------------------------- chords, key and lyrics (ADR-0076)
        juce::String barText (const model::Project& p, double beat) { return juce::String (round2 (beat / p.beatsPerBar() + 1.0)); }

        /** A chord typed as a name ("Am7", "G/B") or a Roman numeral ("vi", "V7/vi") in a key. */
        std::optional<model::ChordSymbol> readChord (const juce::String& t, model::scale::SongKey key)
        {
            const auto s = t.trim().toStdString();
            if (auto c = model::harmony::parseNumeral (s, key)) return c;
            return model::harmony::parseChord (s, key);
        }

        ToolResult getChords (model::Project& p, Args& a)
        {
            const auto from = a.number ("from_bar", 1.0, 100000.0);
            const auto to = a.number ("to_bar", 1.0, 100000.0);
            if (! a.ok()) return ToolResult::failure (a.error);
            namespace h = model::harmony;
            const auto bpb = p.beatsPerBar();
            auto out = obj();
            put (out, "song_key", utf8 (model::scale::songKeyName (h::laneKey (p))) + (model::scale::songKeyOf (p) ? "" : " (no key set)"));
            juce::Array<var> changes;
            for (const auto& k : p.keyChanges)
            {
                auto o = obj();
                put (o, "bar", round2 (k.beat / bpb + 1.0));
                put (o, "key", utf8 (k.key));
                changes.add (o);
            }
            put (out, "key_changes", changes);
            juce::Array<var> list;
            for (const auto& c : p.chords)
            {
                const auto bar = c.beat / bpb + 1.0;
                if ((from && bar < *from - 1.0e-9) || (to && bar >= *to + 1.0 - 1.0e-9))
                    continue;
                const auto key = h::keyAt (p, c.beat);
                const auto n = h::numeral (c, key);
                auto o = obj();
                put (o, "chord_id", idVar (c.id));
                put (o, "bar", round2 (bar));
                put (o, "length_beats", round2 (c.lengthBeats));
                put (o, "name", utf8 (h::chordName (c, key)));
                put (o, "numeral", utf8 (n.text()));
                if (! h::inKey (c, key)) put (o, "outside_key", true);
                list.add (o);
            }
            put (out, "chords", list);
            put (out, "chord_parts", static_cast<int> (p.chordParts.size()));
            return ToolResult::success (out, {});
        }

        ToolResult setChords (model::Project& p, Args& a)
        {
            namespace h = model::harmony;
            const auto bar = a.number ("at_bar", 1.0, 100000.0, true);
            const auto text = a.text ("chords", 800, true);
            const auto beats = a.number ("beats_each", 0.25, 64.0);
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto bpb = p.beatsPerBar();
            const auto length = beats ? *beats : bpb;
            auto at = (*bar - 1.0) * bpb;
            const auto tokens = juce::StringArray::fromTokens (text->replace (",", " ").replace ("|", " "), " ", "");
            std::vector<model::ChordSymbol> chordsToPlace;
            for (const auto& t : tokens)
            {
                if (t.trim().isEmpty()) continue;
                const auto c = readChord (t, h::keyAt (p, at + length * static_cast<double> (chordsToPlace.size())));
                if (! c) return ToolResult::failure ("'" + t + "' is not a chord name or Roman numeral; nothing was changed");
                chordsToPlace.push_back (*c);
            }
            if (chordsToPlace.empty()) return ToolResult::failure ("no chords given");
            if (chordsToPlace.size() > 64) return ToolResult::failure ("at most 64 chords per call");
            juce::StringArray names;
            for (const auto& c : chordsToPlace)
            {
                if (h::placeChord (p, c, at, length) == model::invalidId) return ToolResult::failure ("the chord lane is full");
                names.add (utf8 (h::chordName (c, h::keyAt (p, at))));
                at += length;
            }
            p.chordLaneShown = true;
            const auto rewritten = h::updateParts (p).rewritten;
            p.changed();
            return ToolResult::success (var ("ok"), "Chords from bar " + juce::String (*bar, 2) + ": " + names.joinIntoString (" ")
                                                      + (rewritten > 0 ? " (" + juce::String (rewritten) + " chord parts rewritten)" : juce::String()));
        }

        ToolResult editChord (model::Project& p, Args& a)
        {
            namespace h = model::harmony;
            const auto id = a.id ("chord_id", true);
            const auto chordText = a.text ("chord", 40);
            const auto beats = a.number ("length_beats", 0.25, 1024.0);
            const auto remove = a.boolean ("remove");
            if (! a.ok()) return ToolResult::failure (a.error);
            auto* c = h::findChord (p, *id);
            if (c == nullptr) return ToolResult::failure ("no chord with that id (see get_chords)");
            const auto key = h::keyAt (p, c->beat);
            const auto before = utf8 (h::chordName (*c, key));
            if (remove && *remove)
            {
                h::removeChord (p, *id);
                (void) h::updateParts (p);
                p.changed();
                return ToolResult::success (var ("ok"), "Removed " + before);
            }
            if (! chordText && ! beats) return ToolResult::failure ("nothing to change");
            if (chordText)
            {
                const auto parsed = readChord (*chordText, key);
                if (! parsed) return ToolResult::failure ("'" + *chordText + "' is not a chord name or Roman numeral");
                const auto beat = c->beat, len = c->lengthBeats;
                *c = *parsed;
                c->id = *id;
                c->beat = beat;
                c->lengthBeats = len;
            }
            if (beats) h::setChordTime (p, *id, h::findChord (p, *id)->beat, *beats);
            (void) h::updateParts (p);
            p.changed();
            const auto* now = h::findChord (p, *id);
            return ToolResult::success (var ("ok"), "Changed " + before + " to " + utf8 (h::chordName (*now, key)));
        }

        ToolResult setKey (model::Project& p, Args& a)
        {
            namespace h = model::harmony;
            const auto keyText = a.text ("key", 40, true);
            const auto bar = a.number ("from_bar", 1.0, 100000.0);
            const auto keep = a.text ("keep", 10);
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto key = model::scale::parseSongKey (keyText->toStdString());
            if (! key) return ToolResult::failure ("'" + *keyText + "' is not a key; write it like C, F#m, Bb, D Dorian or A harmonic minor");
            if (keep && *keep != "shape" && *keep != "sound") return ToolResult::failure ("keep must be shape or sound");
            const auto mode = keep && *keep == "sound" ? h::KeepMode::sound : h::KeepMode::shape;
            const auto beat = bar ? (*bar - 1.0) * p.beatsPerBar() : 0.0;
            if (! h::setKeyFrom (p, beat, *key, mode))
                return ToolResult::success (var ("ok"), "The key is already " + utf8 (model::scale::songKeyName (*key)) + " there");
            (void) h::updateParts (p);
            p.changed();
            return ToolResult::success (var ("ok"), (beat <= 0.0 ? juce::String ("Song key ") : "Key from bar " + juce::String (*bar, 2) + ": ")
                                                      + utf8 (model::scale::songKeyName (*key))
                                                      + (mode == h::KeepMode::sound ? " (chords keep their sound)" : " (chords keep their numbers)"));
        }

        ToolResult getLyrics (model::Project& p, Args& a)
        {
            if (! a.ok()) return ToolResult::failure (a.error);
            auto out = obj();
            juce::Array<var> list;
            for (const auto& l : p.lyrics)
            {
                auto o = obj();
                put (o, "line_id", idVar (l.id));
                put (o, "bar", round2 (l.beat / p.beatsPerBar() + 1.0));
                put (o, "length_beats", round2 (l.lengthBeats));
                put (o, "text", utf8 (l.text));
                put (o, "syllables", model::lyrics::syllables (l.text));
                if (const auto* c = model::harmony::chordAt (p, l.beat))
                    put (o, "chord_at_start", utf8 (model::harmony::chordName (*c, model::harmony::keyAt (p, c->beat))));
                list.add (o);
            }
            put (out, "lines", list);
            put (out, "text", utf8 (model::lyrics::lyricsText (p)));
            return ToolResult::success (out, {});
        }

        ToolResult setLyrics (model::Project& p, Args& a)
        {
            const auto id = a.id ("line_id", false);
            const auto bar = a.number ("at_bar", 1.0, 100000.0);
            const auto text = a.text ("text", 8000);
            const auto bars = a.integer ("bars_per_line", 1, 16);
            const auto remove = a.boolean ("remove");
            if (! a.ok()) return ToolResult::failure (a.error);
            namespace ly = model::lyrics;
            if (id)
            {
                auto* l = ly::findLine (p, *id);
                if (l == nullptr) return ToolResult::failure ("no lyric line with that id (see get_lyrics)");
                if (remove && *remove)
                {
                    ly::removeLine (p, *id);
                    p.changed();
                    return ToolResult::success (var ("ok"), "Removed a lyric line");
                }
                if (! text && ! bar) return ToolResult::failure ("nothing to change");
                if (text) ly::setLineText (p, *id, text->toStdString());
                if (bar) ly::setLineTime (p, *id, (*bar - 1.0) * p.beatsPerBar(), ly::findLine (p, *id)->lengthBeats);
                p.changed();
                return ToolResult::success (var ("ok"), "Changed a lyric line");
            }
            if (! bar || ! text) return ToolResult::failure ("at_bar and text are needed to place lyrics");
            const auto n = ly::placeText (p, text->toStdString(), (*bar - 1.0) * p.beatsPerBar(), bars ? *bars : 1);
            if (n > 0) p.lyricsLaneShown = true;
            p.changed();
            return ToolResult::success (var ("ok"), "Placed " + juce::String (n) + " lyric lines from bar " + juce::String (*bar, 2));
        }

        ToolResult setMarker (model::Project& p, Args& a)
        {
            const auto id = a.id ("marker_id", false);
            const auto bar = a.number ("at_bar", 1.0, 10000.0);
            const auto name = a.text ("name", 64);
            const auto remove = a.boolean ("remove");
            if (! a.ok()) return ToolResult::failure (a.error);
            const auto bpb = p.beatsPerBar();

            if (! id)
            {
                if (! bar) return ToolResult::failure ("at_bar is needed for a new marker");
                const auto label = name ? name->toStdString() : "Marker " + std::to_string (p.markers.size() + 1);
                const auto newId = p.addMarker ((*bar - 1.0) * bpb, label);
                if (newId == model::invalidId) return ToolResult::failure ("the song already has the most markers allowed");
                p.changed();
                auto out = obj();
                put (out, "marker_id", static_cast<juce::int64> (newId));
                return ToolResult::success (out, "Added marker \"" + juce::String::fromUTF8 (label.c_str()) + "\" at bar " + juce::String (*bar, 2));
            }

            auto* m = p.findMarker (*id);
            if (m == nullptr) return ToolResult::failure ("no marker with that id");
            const auto label = juce::String::fromUTF8 (m->name.c_str());
            if (remove && *remove)
            {
                p.removeMarker (*id);
                p.changed();
                return ToolResult::success (var ("ok"), "Removed marker \"" + label + "\"");
            }
            if (! bar && ! name) return ToolResult::failure ("nothing to change");
            if (name) m->name = name->toStdString();
            if (bar) p.moveMarker (*id, (*bar - 1.0) * bpb);
            p.changed();
            return ToolResult::success (var ("ok"), "Updated marker \"" + label + "\"");
        }

        ToolResult setLooperPad (model::Project& p, Args& a)
        {
            const auto pad = a.integer ("pad", 1, model::Looper::numPads, true);
            const auto name = a.text ("name", 60);
            const auto level = a.number ("level_db", -60.0, 6.0);
            const auto channel = a.integer ("channel", 0, static_cast<int> (p.mixer.size()) - 1);
            const auto bars = a.number ("length_bars", 0.25, 64.0);
            const auto clear = a.boolean ("clear");
            const auto group = a.text ("group", 4);
            const auto oneShot = a.boolean ("one_shot");
            if (! a.ok()) return ToolResult::failure (a.error);
            auto& slot = p.looper.pads[static_cast<size_t> (*pad - 1)];
            juce::StringArray changes;
            if (clear && *clear) { slot = model::LooperPad {}; changes.add ("cleared"); }
            if (name) { slot.name = name->toStdString(); changes.add ("named " + *name); }
            if (level) { slot.gain = juce::Decibels::decibelsToGain (static_cast<float> (*level), -60.0f); changes.add (juce::String (*level, 1) + " dB"); }
            if (channel) { slot.mixerChannel = *channel; changes.add ("to channel " + juce::String (*channel)); }
            if (group)
            {
                const auto g = group->trim().toUpperCase();
                int index = 0;
                if (g.length() == 1 && juce::String ("ABCD").contains (g))
                    index = juce::String ("ABCD").indexOf (g) + 1;
                else if (g != "NONE" && g.isNotEmpty())
                    return ToolResult::failure ("group must be A, B, C, D or none");
                slot.group = index;
                changes.add (index == 0 ? juce::String ("no group") : "group " + g);
            }
            if (oneShot) { slot.oneShot = *oneShot; changes.add (*oneShot ? "one-shot" : "loops"); }
            if (bars)
            {
                if (slot.audioFile.empty()) return ToolResult::failure ("pad " + juce::String (*pad) + " holds no audio");
                slot.lengthBeats = *bars * p.beatsPerBar();
                changes.add (juce::String (*bars, 2) + " bars long");
            }
            if (changes.isEmpty()) return ToolResult::failure ("nothing to change");
            p.changed();
            return ToolResult::success (var ("ok"), "Looper pad " + juce::String (*pad) + ": " + changes.joinIntoString (", "));
        }

        ToolResult setSend (model::Project& p, Args& a)
        {
            const auto ch = a.integer ("channel", 1, model::Project::maxMixerChannels - 1, true);
            const auto target = a.integer ("target", 1, model::Project::maxMixerChannels - 1, true);
            const auto level = a.number ("level_db", -100.0, model::Send::maxLevelDb);
            const auto pre = a.boolean ("pre_fader");
            const auto remove = a.boolean ("remove");
            const auto muted = a.boolean ("muted");
            const auto invert = a.boolean ("invert");
            if (! a.ok()) return ToolResult::failure (a.error);
            if (! validMixerChannel (p, *ch) || ! validMixerChannel (p, *target)) return ToolResult::failure ("both channels must exist");

            auto& sends = p.mixer[static_cast<size_t> (*ch)].sends;
            const auto it = std::find_if (sends.begin(), sends.end(), [&] (const model::Send& sd) { return sd.target == *target; });
            if (remove.value_or (false))
            {
                if (it == sends.end()) return ToolResult::failure ("there is no send from " + juce::String (*ch) + " to " + juce::String (*target));
                sends.erase (it);
                p.pruneAutomation();
                p.changed();
                return ToolResult::success (var ("ok"), "Removed the send from " + channelLabel (p, *ch) + " to " + channelLabel (p, *target));
            }
            float finalLevel = 0.0f;
            if (it == sends.end())
            {
                if (static_cast<int> (sends.size()) >= model::MixerChannel::maxSends)
                    return ToolResult::failure ("this channel already has the maximum of " + juce::String (model::MixerChannel::maxSends) + " sends");
                if (! p.canRoute (*ch, *target)) return ToolResult::failure ("that send would create a loop");
                sends.push_back ({ *target, dbToGain (level.value_or (-6.0)), pre.value_or (false), muted.value_or (false), invert.value_or (false) });
                finalLevel = sends.back().level;
            }
            else
            {
                if (level) it->level = dbToGain (*level);
                if (pre) it->preFader = *pre;
                if (muted) it->muted = *muted;
                if (invert) it->inverted = *invert;
                finalLevel = it->level;
            }
            p.changed();
            return ToolResult::success (var ("ok"), "Send from " + channelLabel (p, *ch) + " to " + channelLabel (p, *target) + " at "
                                                         + juce::String (gainToDb (finalLevel), 1) + " dB");
        }

        ToolResult addBus (model::Project& p, Args& a)
        {
            const auto name = a.text ("name", 40);
            const auto effect = a.text ("effect", 20);
            if (! a.ok()) return ToolResult::failure (a.error);
            int bus = -1;
            if (effect)
            {
                const auto& kinds = std::vector<std::pair<juce::String, juce::String>> { { "reverb", "Reverb" }, { "delay", "Delay" }, { "chorus", "Chorus" }, { "phaser", "Phaser" } };
                const auto it = std::find_if (kinds.begin(), kinds.end(), [&] (const auto& k) { return k.first == *effect; });
                if (it == kinds.end()) return ToolResult::failure ("effect must be reverb, delay, chorus or phaser");
                bus = model::routing::addEffectsBus (p, it->first.toStdString(), it->second.toStdString());
                if (bus > 0 && name) p.mixer[static_cast<size_t> (bus)].name = name->toStdString();
            }
            else
                bus = model::routing::addBus (p, name ? name->toStdString() : std::string());
            if (bus < 0) return ToolResult::failure ("the mixer is full (" + juce::String (model::Project::maxMixerChannels - 1) + " channels plus the master)");
            p.changed();
            auto o = obj();
            put (o, "channel", bus);
            return ToolResult::success (o, "Added " + channelLabel (p, bus) + " as channel " + juce::String (bus));
        }

        ToolResult routeChannels (model::Project& p, Args& a)
        {
            const auto group = a.boolean ("to_new_group");
            const auto sendTo = a.integer ("send_to", 1, model::Project::maxMixerChannels - 1);
            const auto level = a.number ("level_db", -100.0, model::Send::maxLevelDb);
            const auto raw = a.raw ("channels");
            if (! a.ok()) return ToolResult::failure (a.error);
            std::vector<int> channels;
            if (const auto* arr = raw.getArray())
                for (const auto& v : *arr)
                    if (v.isInt() || v.isInt64() || v.isDouble())
                        channels.push_back (static_cast<int> (v));
            if (channels.empty()) return ToolResult::failure ("'channels' must list channel numbers");
            for (const auto c : channels)
                if (c <= 0 || ! validMixerChannel (p, c)) return ToolResult::failure ("channel " + juce::String (c) + " does not exist (or is the master)");
            if (group.value_or (false) == sendTo.has_value()) return ToolResult::failure ("give either to_new_group or send_to");
            if (group.value_or (false))
            {
                const auto bus = model::routing::routeToNewGroup (p, channels);
                if (bus < 0) return ToolResult::failure ("could not make the group (the mixer is full, or a route would loop)");
                p.changed();
                auto o = obj();
                put (o, "channel", bus);
                return ToolResult::success (o, "Grouped " + juce::String (static_cast<int> (channels.size())) + " channels into " + channelLabel (p, bus));
            }
            if (! validMixerChannel (p, *sendTo)) return ToolResult::failure ("send_to channel does not exist");
            const auto added = model::routing::sendAll (p, channels, *sendTo, dbToGain (level.value_or (-6.0)));
            if (added == 0) return ToolResult::failure ("no send could be added (loops, existing sends or full channels)");
            p.changed();
            return ToolResult::success (var ("ok"), "Added " + juce::String (added) + " sends to " + channelLabel (p, *sendTo));
        }

        ToolResult removeBus (model::Project& p, Args& a)
        {
            const auto ch = a.integer ("channel", 1, model::Project::maxMixerChannels - 1, true);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (! validMixerChannel (p, *ch)) return ToolResult::failure ("that channel does not exist");
            if (model::routing::usersOf (p, *ch) > 0) return ToolResult::failure ("tracks, instruments or looper pads still play through that channel");
            const auto label = channelLabel (p, *ch);
            if (! model::routing::removeChannel (p, *ch)) return ToolResult::failure ("could not remove that channel");
            p.changed();
            return ToolResult::success (var ("ok"), "Removed " + label);
        }

        // ---------------------------------------------------------------- host tools (ADR-0047)
        using HostHandler = ToolResult (*) (model::Project&, Args&, StudioHost&);

        ToolResult done (StudioHost& h, const juce::String& error, const juce::String& summary)
        {
            if (error.isNotEmpty()) return ToolResult::failure (error);
            return ToolResult::success (h.transportState(), summary);
        }

        ToolResult getTransport (model::Project&, Args&, StudioHost& h)
        {
            return ToolResult::success (h.transportState(), {});
        }

        ToolResult transport (model::Project& p, Args& a, StudioHost& h)
        {
            const auto action = a.text ("action", 10, true);
            const auto bar = a.number ("bar", 1.0, maxSongBars);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (*action == "play")   return done (h, h.play(), "Playing");
            if (*action == "stop")   return done (h, h.stop(), "Stopped");
            if (*action == "record") return done (h, h.record(), "Recording on the armed track");
            if (*action == "go_to")
            {
                if (! bar) return ToolResult::failure ("go_to needs 'bar'");
                return done (h, h.goToBeat (barToBeat (p, *bar)), "Moved to bar " + juce::String (*bar));
            }
            return ToolResult::failure ("'action' must be play, stop, record or go_to");
        }

        ToolResult saveSong (model::Project&, Args&, StudioHost& h)
        {
            const auto error = h.save();
            if (error.isNotEmpty()) return ToolResult::failure (error);
            return ToolResult::success (var ("saved"), "Saved the song");
        }

        ToolResult undoTool (model::Project&, Args&, StudioHost& h)
        {
            const auto error = h.undo();
            if (error.isNotEmpty()) return ToolResult::failure (error);
            return ToolResult::success (var ("undone"), "Undid the last change");
        }

        ToolResult redoTool (model::Project&, Args&, StudioHost& h)
        {
            const auto error = h.redo();
            if (error.isNotEmpty()) return ToolResult::failure (error);
            return ToolResult::success (var ("redone"), "Redid the change");
        }

        ToolResult listInputs (model::Project& p, Args&, StudioHost& h)
        {
            const auto names = h.inputs();
            auto o = obj();
            juce::Array<var> list;
            for (size_t k = 0; k < names.size(); ++k)
            {
                auto i = obj();
                put (i, "input", juce::String (model::TrackInput { static_cast<int> (k), 1 }.name().substr (3)));
                put (i, "name", utf8 (names[k]));
                list.add (i);
            }
            put (o, "inputs", list);
            juce::Array<var> pairs;
            for (size_t k = 0; k + 1 < names.size(); k += 2)
                pairs.add (juce::String (model::TrackInput { static_cast<int> (k), 2 }.name().substr (3)));
            put (o, "stereo_pairs", pairs);
            juce::Array<var> used;
            for (const auto& t : p.tracks)
                if (t.holdsClips())
                {
                    auto u = obj();
                    put (u, "track_id", idVar (t.id));
                    put (u, "track", utf8 (t.name));
                    put (u, "input", juce::String (t.input.name()));
                    used.add (u);
                }
            put (o, "tracks", used);
            if (names.empty())
                put (o, "note", "No input device is open. Tracks keep their input setting for when one is.");
            return ToolResult::success (o, {});
        }

        ToolResult liveLevels (model::Project&, Args&, StudioHost& h)
        {
            return ToolResult::success (h.liveLevels(), {});
        }

        // ---------------------------------------------------------------- plugins (ADR-0050)
        std::vector<PluginChoice> pluginsOfKind (StudioHost& h, std::optional<bool> instruments)
        {
            auto all = h.plugins();
            if (instruments)
                all.erase (std::remove_if (all.begin(), all.end(), [&] (const PluginChoice& c) { return c.instrument != *instruments; }), all.end());
            return all;
        }

        ToolResult listPlugins (model::Project&, Args& a, StudioHost& h)
        {
            const auto kind = a.text ("kind", 12);
            const auto search = a.text ("search", 80);
            if (! a.ok()) return ToolResult::failure (a.error);
            std::optional<bool> instruments;
            if (kind && *kind != "all")
            {
                if (*kind != "instrument" && *kind != "effect") return ToolResult::failure ("'kind' must be instrument, effect or all");
                instruments = *kind == "instrument";
            }
            juce::StringArray words;
            if (search) words.addTokens (search->toLowerCase(), " ", "\"");
            words.removeEmptyStrings();

            juce::Array<var> list;
            int matched = 0;
            for (const auto& c : pluginsOfKind (h, instruments))
            {
                const auto hay = (c.name + " " + c.vendor + " " + c.format).toLowerCase();
                if (! std::all_of (words.begin(), words.end(), [&hay] (const juce::String& w) { return hay.contains (w); }))
                    continue;
                if (++matched > 100) continue;
                auto o = obj();
                put (o, "name", c.name);
                if (c.vendor.isNotEmpty()) put (o, "vendor", c.vendor);
                put (o, "format", c.format);
                put (o, "kind", c.instrument ? "instrument" : "effect");
                put (o, "path", c.path);
                list.add (o);
            }
            auto o = obj();
            put (o, "plugins", list);
            if (matched > 100) put (o, "note", juce::String (matched) + " match; showing 100. Narrow with 'search'.");
            if (h.plugins().empty())
                put (o, "note", "No scanned plugins. The user can rescan from the browser's Plugins section; built-in instruments and effects are always available.");
            return ToolResult::success (o, {});
        }

        /** By path, exact name, or a name prefix that fits one plugin (case ignored). */
        std::optional<PluginChoice> resolvePlugin (const std::vector<PluginChoice>& list, const juce::String& wanted, juce::String& error)
        {
            for (const auto& c : list) if (c.path == wanted) return c;
            for (const auto& c : list) if (c.name.equalsIgnoreCase (wanted)) return c;
            std::vector<PluginChoice> prefix;
            for (const auto& c : list) if (c.name.startsWithIgnoreCase (wanted)) prefix.push_back (c);
            if (prefix.size() == 1) return prefix.front();
            if (prefix.empty())
            {
                error = "no scanned plugin is called '" + wanted + "'; list_plugins shows what is installed";
                return std::nullopt;
            }
            juce::StringArray names;
            for (const auto& c : prefix) names.add (c.name + " (" + c.format + ")");
            error = "'" + wanted + "' fits several plugins: " + names.joinIntoString (", ") + ". Give the full name or the path";
            return std::nullopt;
        }

        ToolResult addPlugin (model::Project& p, Args& a, StudioHost& h)
        {
            const auto wanted = a.text ("plugin", 4096, true);
            const auto as = a.text ("as", 12);
            const auto name = a.text ("name", 40);
            const auto ch = a.integer ("channel", 0, model::Project::maxMixerChannels - 1);
            if (! a.ok()) return ToolResult::failure (a.error);
            if (as && *as != "instrument" && *as != "effect") return ToolResult::failure ("'as' must be instrument or effect");

            juce::String error;
            const auto all = h.plugins();
            auto choice = resolvePlugin (all, *wanted, error);
            if (! choice) return ToolResult::failure (error);
            const bool asInstrument = as ? *as == "instrument" : choice->instrument;
            if (asInstrument && ! choice->instrument)
                return ToolResult::failure (choice->name + " is an effect; add it with as \"effect\" on a channel");
            if (! asInstrument && choice->instrument)
                return ToolResult::failure (choice->name + " is an instrument; mixer effect slots take effects only, so add it with as \"instrument\"");

            if (asInstrument)
            {
                const auto label = name.value_or (choice->name.substring (0, 40));
                const auto id = p.addInstrument (label.toStdString(), model::InstrumentKind::plugin, choice->path.toStdString());
                p.changed();
                auto o = describeInstrument (*p.findInstrument (id));
                return ToolResult::success (o, "Added plugin instrument " + instrumentLabel (*p.findInstrument (id)) + " (" + choice->name + ")");
            }

            if (! ch) return ToolResult::failure ("give 'channel', the mixer channel to add the effect to (0 is the master)");
            if (! validMixerChannel (p, *ch)) return ToolResult::failure ("mixer channel " + juce::String (*ch) + " does not exist");
            if (static_cast<int> (p.mixer[static_cast<size_t> (*ch)].effects.size()) >= model::MixerChannel::maxEffects)
                return ToolResult::failure ("this channel already has the maximum of " + juce::String (model::MixerChannel::maxEffects) + " effects");
            const auto id = p.addEffect (*ch, "plugin", choice->path.toStdString());
            if (id == model::invalidId) return ToolResult::failure ("the effect could not be added");
            p.changed();
            auto o = obj();
            put (o, "effect_id", idVar (id));
            put (o, "channel", *ch);
            put (o, "plugin", choice->name);
            return ToolResult::success (o, "Added " + choice->name + " to " + channelLabel (p, *ch));
        }

        template <const char* Name>
        ToolResult forwardAnalysis (model::Project&, Args& a, StudioHost& h)
        {
            return h.analyse (Name, a.all());
        }

        constexpr char analyzeLevelsName[] = "analyze_levels";
        constexpr char analyzeFrequencyName[] = "analyze_frequency";
        constexpr char analyzeStereoName[] = "analyze_stereo";
        constexpr char analyzeTransientsName[] = "analyze_transients";
        constexpr char analyzeMaskingName[] = "analyze_masking";
        constexpr char peakTargetName[] = "measure_peak_target";

        struct HostEntry
        {
            ToolSpec spec;
            HostHandler handler;
        };

        const std::vector<HostEntry>& hostEntries()
        {
            static const std::vector<HostEntry> list = [] {
                auto readOnly = [] (ToolSpec s) { s.editsSong = false; s.needsHost = true; return s; };
                auto acts = [] (ToolSpec s) { s.editsSong = false; s.needsHost = true; return s; };
                auto heavy = [] (ToolSpec s) { s.editsSong = false; s.needsHost = true; s.heavy = true; return s; };
                auto editsHost = [] (ToolSpec s) { s.editsSong = true; s.needsHost = true; return s; };
                return std::vector<HostEntry> {
                    { readOnly ({ "get_transport", "Read the transport: playing, recording, position (bar, beat in bar, seconds), tempo, time signature and loop.",
                                  schema ({}) }), getTransport },
                    { acts ({ "transport", "Play, stop, record (on the armed track; arm one with set_track first) or go to a bar. Returns the transport state.",
                              schema ({ { "action", enumProp ({ "play", "stop", "record", "go_to" }, "What to do. record starts recording, or stops one in progress.") },
                                        { "bar", prop ("number", "For go_to: 1-based bar, fractions allowed (2 = the start of bar 2).") } },
                                      { "action" }) }), transport },
                    { acts ({ "save_song", "Save the song to its file (the user picks a file the first time, in File > Save As).",
                              schema ({}) }), saveSong },
                    { acts ({ "undo", "Undo the most recent change to the song (the user's or yours).", schema ({}) }), undoTool },
                    { acts ({ "redo", "Redo the change undo took back.", schema ({}) }), redoTool },
                    { readOnly ({ "list_inputs", "List the audio device's inputs (by number and name), the stereo pairs, and which input each track records from.",
                                  schema ({}) }), listInputs },
                    { readOnly ({ "list_plugins", "List the installed plugins the app scanned and could load: name, vendor, format, instrument or effect, and path. "
                                                  "Built-in instruments (add_instrument) and effects (add_effect) are always available besides these.",
                                  schema ({ { "kind", enumProp ({ "instrument", "effect", "all" }, "Which plugins. Default all.") },
                                            { "search", prop ("string", "Words that must appear in the name, vendor or format.") } }) }), listPlugins },
                    { editsHost ({ "add_plugin", "Add a scanned plugin: an instrument to the rack (with its own mixer channel), or an effect at the end of a channel's chain. "
                                                 "The plugin loads when the song updates; its window opens from the rack or the mixer.",
                                   schema ({ { "plugin", prop ("string", "The plugin's name (or a unique start of it) or its path, from list_plugins.") },
                                             { "as", enumProp ({ "instrument", "effect" }, "Default: what the plugin is.") },
                                             { "name", prop ("string", "For an instrument: its name in the rack. Default the plugin's name.") },
                                             { "channel", prop ("integer", "For an effect: the mixer channel (0 = master).") } },
                                           { "plugin" }) }), addPlugin },
                    { readOnly ({ "get_live_levels", "The master as it plays right now: momentary, short-term and integrated loudness (LUFS), "
                                                     "true peak and loudness range since the meter was reset. Start playback first for meaningful values.",
                                  schema ({}) }), liveLevels },
                    { heavy ({ "analyze_levels", "Measure levels offline (the song is rendered, playback is untouched): peak and RMS (dBFS), "
                                                 "integrated loudness (LUFS), true peak (dBTP), crest factor and loudness range, for the mix and/or tracks as they sound in the mix.",
                               schema ({ { "track_ids", prop ("array", "Tracks to measure one by one. Leave out for every track with clips (up to 16).") },
                                         { "mix", prop ("boolean", "Also measure the whole mix. Default true.") },
                                         { "from_bar", prop ("number", "1-based bar where the range starts. Default the song start.") },
                                         { "to_bar", prop ("number", "Bar where it ends (exclusive). Default the end of the last clip.") } }) }),
                      forwardAnalysis<analyzeLevelsName> },
                    { heavy ({ "analyze_frequency", "Frequency balance of the mix or one track: level and share of energy in six bands "
                                                    "(sub 20-60 Hz, bass 60-250, low mids 250-500, mids 500-2k, high mids 2k-6k, air 6k-20k).",
                               schema ({ { "track_id", prop ("integer", "A track as it sounds in the mix; leave out for the mix.") },
                                         { "from_bar", prop ("number", "Range start bar.") }, { "to_bar", prop ("number", "Range end bar (exclusive).") } }) }),
                      forwardAnalysis<analyzeFrequencyName> },
                    { heavy ({ "analyze_stereo", "Stereo image of the mix or one track: correlation (1 = mono, 0 = wide, below 0 = phase trouble), "
                                                 "width (side share), left/right balance and how much level a mono sum loses.",
                               schema ({ { "track_id", prop ("integer", "A track; leave out for the mix.") },
                                         { "from_bar", prop ("number", "Range start bar.") }, { "to_bar", prop ("number", "Range end bar (exclusive).") } }) }),
                      forwardAnalysis<analyzeStereoName> },
                    { heavy ({ "analyze_transients", "Find attacks (onsets) in the mix or one track: how many, where (bar and beat), the spacing between them in beats and how regular it is.",
                               schema ({ { "track_id", prop ("integer", "A track; leave out for the mix.") },
                                         { "sensitivity_db", prop ("number", "How sharp a jump counts as an attack, 3..24 dB. Default 9; lower finds softer attacks.") },
                                         { "from_bar", prop ("number", "Range start bar.") }, { "to_bar", prop ("number", "Range end bar (exclusive).") } }) }),
                      forwardAnalysis<analyzeTransientsName> },
                    { heavy ({ "analyze_masking", "How much two tracks compete for the same frequencies at the same time, per octave band (20 Hz-16 kHz), "
                                                  "with an overall score 0..1 and the bands to carve. A muted track is silent here too.",
                               schema ({ { "track_id_a", prop ("integer", "First track.") },
                                         { "track_id_b", prop ("integer", "Second track.") },
                                         { "from_bar", prop ("number", "Range start bar.") }, { "to_bar", prop ("number", "Range end bar (exclusive).") } },
                                       { "track_id_a", "track_id_b" }) }),
                      forwardAnalysis<analyzeMaskingName> },
                    { heavy ({ "measure_peak_target", "Measure a track's peak as it sounds in the mix and work out the change in dB that puts it on a target peak. "
                                                      "Changes nothing: apply the returned 'next' call (adjust_track_level) to make the change.",
                               schema ({ { "track_id", prop ("integer", "Track id.") },
                                         { "peak_dbfs", prop ("number", "Target peak, -60..0 dBFS (for example -6).") },
                                         { "from_bar", prop ("number", "Range start bar.") }, { "to_bar", prop ("number", "Range end bar (exclusive).") } },
                                       { "track_id", "peak_dbfs" }) }),
                      forwardAnalysis<peakTargetName> },
                };
            }();
            return list;
        }

        // ---------------------------------------------------------------- registry
        struct Entry
        {
            ToolSpec spec;
            Handler handler;
        };

        const std::vector<Entry>& entries()
        {
            static const std::vector<Entry> list = [] {
                const auto idProp = [] (const char* what) { return prop ("integer", what); };
                const auto volProp = prop ("number", "Fader level in dB, -100 (silent) to +2. 0 is unity.");
                const auto panProp = prop ("number", "Pan from -1 (left) through 0 (centre) to 1 (right).");

                auto noteItem = schema ({ { "key", prop ("string", "Note name with octave, C4 = middle C (MIDI 60). Examples: C4, F#3, Bb2.") },
                                          { "start_beat", prop ("number", "Start in beats from the pattern start, 0-based. 1 beat = a quarter note.") },
                                          { "length_beats", prop ("number", "Length in beats, at least 0.0625.") },
                                          { "velocity", prop ("integer", "1..127, default 100.") } },
                                        { "key", "start_beat", "length_beats" });
                auto notesProp = prop ("array", "Notes to add.");
                put (notesProp, "items", noteItem);

                auto pointItem = schema ({ { "bar", prop ("number", "1-based bar, fractions allowed: 3.5 is the middle of bar 3.") },
                                           { "value", prop ("number", "Volume in dB (-60 = silent, 0 = unity, max +1.9), pan -1..1, or the effect parameter's own value.") },
                                           { "bend", prop ("number", "Optional -1..1: bend of the segment to the next point. Positive holds this value longer, negative moves early.") } },
                                         { "bar", "value" });
                auto pointsProp = prop ("array", "Breakpoints, any order. Replaces the lane's existing points.");
                put (pointsProp, "items", pointItem);

                auto tempoItem = schema ({ { "bar", prop ("number", "1-based bar after bar 1, fractions allowed: 9.5 is the middle of bar 9.") },
                                           { "bpm", prop ("number", "Tempo from that point on, 20..400.") } },
                                         { "bar", "bpm" });
                auto tempoChangesProp = prop ("array", "Tempo changes after the start. Replaces every existing change; [] removes them all.");
                put (tempoChangesProp, "items", tempoItem);

                auto stepsProp = prop ("array", "0-based step numbers to switch on. One step is a 16th note; a 4/4 bar has steps 0..15.");
                auto intItem = obj();
                put (intItem, "type", "integer");
                put (stepsProp, "items", intItem);

                return std::vector<Entry> {
                    { { "get_song", "Read the whole song: tempo, time signature, loop, instruments, patterns, tracks with their clips (in bars), and mixer channels. Call this first.",
                        schema ({}), false }, getSong },
                    { { "get_pattern", "Read one pattern in detail: which steps are on per instrument and every note (with its index). Optional filters narrow the notes.",
                        schema ({ { "pattern_id", idProp ("Pattern id from get_song.") },
                                  { "instrument_id", idProp ("Only this instrument's notes.") },
                                  { "key", prop ("string", "Only notes at this pitch.") },
                                  { "from_beat", prop ("number", "Only notes starting at or after this beat.") },
                                  { "to_beat", prop ("number", "Only notes starting before this beat.") },
                                  { "index", prop ("integer", "Only the note with this index.") } }, { "pattern_id" }), false }, getPattern },
                    { { "set_song", "Change song settings. Give only the fields to change.",
                        schema ({ { "bpm", prop ("number", "Starting tempo, 20..400.") },
                                  { "tempo_changes", tempoChangesProp },
                                  { "time_signature", prop ("string", "For example 4/4, 3/4, 6/8.") },
                                  { "loop_enabled", prop ("boolean", "Loop playback between the loop bars.") },
                                  { "loop_start_bar", prop ("number", "1-based bar where the loop starts.") },
                                  { "loop_end_bar", prop ("number", "1-based bar where the loop ends (exclusive), e.g. 9 for an 8-bar loop from bar 1.") } }) }, setSong },
                    { { "add_instrument", "Add a built-in instrument to the rack. It gets its own mixer channel. Returns its id.",
                        schema ({ { "name", prop ("string", "Display name, up to 40 characters.") },
                                  { "type", enumProp ({ "gm", "gm_drums", "synth", "kick", "snare", "hat", "openHat", "clap", "tom" },
                                                      "gm is a General MIDI sound (real sampled instruments: piano, strings, guitars, brass, choir and more; set 'sound'); "
                                                      "gm_drums is a sampled drum kit playing the General MIDI drum map (36 kick, 38 snare, 42 closed hat, 46 open hat, 49 crash, 51 ride; set 'kit'); "
                                                      "synth is a simple polyphonic synth; the others are single synthesised drum voices.") },
                                  { "preset", enumProp (synthPresets, "Synth sound. Only for type synth. Default keys.") },
                                  { "sound", prop ("string", "For type gm: a General MIDI program name (e.g. Acoustic Grand Piano, Electric Piano 1, String Ensemble 1, Alto Sax, Pad 2 (warm)), a common word (piano, strings, choir, flute), or the program number 1..128. Default Acoustic Grand Piano.") },
                                  { "kit", enumProp (gmKitNames(), "For type gm_drums. Default Standard kit.") } },
                                { "name", "type" }) }, addInstrument },
                    { { "set_instrument", "Change an instrument: name, synth preset, General MIDI sound or kit, volume, pan, mute, or which mixer channel it plays through. Give only the fields to change.",
                        schema ({ { "instrument_id", idProp ("Instrument id.") },
                                  { "name", prop ("string", "New name.") },
                                  { "preset", enumProp (synthPresets, "Synth sound, synth instruments only.") },
                                  { "sound", prop ("string", "General MIDI sound for a gm instrument: program name, common word or number 1..128.") },
                                  { "kit", enumProp (gmKitNames(), "Drum kit for a gm_drums instrument.") },
                                  { "volume_db", volProp }, { "pan", panProp },
                                  { "muted", prop ("boolean", "Mute the instrument.") },
                                  { "mixer_channel", prop ("integer", "Mixer channel to route to; 0 is master.") },
                                  { "midi_channel", prop ("integer", "1..16: the MIDI channel a plugin instrument receives its notes on.") } },
                                { "instrument_id" }) }, setInstrument },
                    { { "remove_instrument", "Delete an instrument and all its steps and notes in every pattern (its mixer channel goes too when nothing else uses it).",
                        schema ({ { "instrument_id", idProp ("Instrument id.") } }, { "instrument_id" }) }, removeInstrument },
                    { { "add_pattern", "Create an empty pattern. Fill it with set_steps (drums) or add_notes (melodic), then place it on a track. Returns its id.",
                        schema ({ { "name", prop ("string", "Display name.") },
                                  { "length_bars", prop ("integer", "1..8 bars, default 1.") } },
                                { "name" }) }, addPattern },
                    { { "set_pattern", "Rename a pattern or change its length. Clips that use it follow the new length.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "name", prop ("string", "New name.") },
                                  { "length_bars", prop ("integer", "1..8 bars.") } },
                                { "pattern_id" }) }, setPattern },
                    { { "set_steps", "Program a step-sequencer lane for one instrument in one pattern. Replaces that lane unless keep_existing is true. Best for drums.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "instrument_id", idProp ("Instrument id.") },
                                  { "steps", stepsProp },
                                  { "velocity", prop ("integer", "1..127 for every step set, default 100.") },
                                  { "keep_existing", prop ("boolean", "Add to the lane instead of replacing it.") } },
                                { "pattern_id", "instrument_id", "steps" }) }, setSteps },
                    { { "add_notes", "Write piano-roll notes for one instrument in one pattern. Best for bass, chords, melodies.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "instrument_id", idProp ("Instrument id.") },
                                  { "notes", notesProp },
                                  { "replace_existing", prop ("boolean", "Remove this instrument's existing notes in the pattern first.") } },
                                { "pattern_id", "instrument_id", "notes" }) }, addNotes },
                    { { "clear_pattern", "Remove steps and notes from a pattern, for one instrument or for all.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "instrument_id", idProp ("Optional: only clear this instrument.") } },
                                { "pattern_id" }) }, clearPattern },
                    { { "add_track", "Add an arrangement track: audio or midi (hold clips), bus (stands for a bus mixer channel) or folder (groups tracks; its mute and solo reach them). Pattern clips play their own instruments; mixer_channel is used for audio clips (an audio track without one gets its own new channel). Returns its id.",
                        schema ({ { "name", prop ("string", "Display name.") },
                                  { "kind", enumProp ({ "audio", "midi", "bus", "folder" }, "Default audio.") },
                                  { "folder_id", idProp ("Put the track inside this folder track.") },
                                  { "mixer_channel", prop ("integer", "Mixer channel for audio on this track, default 0 (master).") } },
                                { "name" }) }, addTrack },
                    { { "set_track", "Rename, mute, solo, reorder or reroute a track.",
                        schema ({ { "track_id", idProp ("Track id.") },
                                  { "name", prop ("string", "New name.") },
                                  { "muted", prop ("boolean", "Mute the track.") },
                                  { "solo", prop ("boolean", "Solo the track: while any track is soloed, only soloed tracks play.") },
                                  { "position", prop ("integer", "Move the track to this 1-based position, top to bottom.") },
                                  { "mixer_channel", prop ("integer", "Mixer channel for audio on this track.") },
                                  { "armed", prop ("boolean", "Arm the track for recording (disarms the others).") },
                                  { "input", prop ("string", "Device input it records and monitors: a stereo pair such as \"1+2\", one input such as \"3\", or \"none\". See list_inputs.") },
                                  { "monitor", enumProp ({ "off", "auto", "always" }, "Hear the input through the track: never, while armed, or always.") } },
                                { "track_id" }) }, setTrack },
                    { { "remove_track", "Delete a track and its clips, the instruments only its pattern clips play, and mixer channels left with nothing to do.",
                        schema ({ { "track_id", idProp ("Track id.") } }, { "track_id" }) }, removeTrack },
                    { { "remove_notes", "Delete some notes of one instrument in a pattern: those at a key, starting in a beat range, or the one at an index from get_pattern.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "instrument_id", idProp ("Instrument id.") },
                                  { "key", prop ("string", "Only notes at this pitch, e.g. E3 or 52.") },
                                  { "from_beat", prop ("number", "Only notes starting at or after this beat of the pattern (0 = its start).") },
                                  { "to_beat", prop ("number", "Only notes starting before this beat.") },
                                  { "index", prop ("integer", "Only the note with this index in get_pattern's list.") } },
                                { "pattern_id", "instrument_id" }) }, removeNotes },
                    { { "move_notes", "Move notes of a pattern from one instrument (its MIDI channel and sound) to another, all or those matching the filters. The notes keep their timing, pitch and velocity.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "instrument_id", idProp ("Instrument the notes belong to now.") },
                                  { "to_instrument_id", idProp ("Instrument that should play them.") },
                                  { "key", prop ("string", "Only notes at this pitch.") },
                                  { "from_beat", prop ("number", "Only notes starting at or after this beat.") },
                                  { "to_beat", prop ("number", "Only notes starting before this beat.") },
                                  { "index", prop ("integer", "Only the note with this index in get_pattern's list.") } },
                                { "pattern_id", "instrument_id", "to_instrument_id" }) }, moveNotes },
                    { { "place_pattern", "Put a pattern on a track at a bar, optionally repeated back to back. Returns the new clip ids.",
                        schema ({ { "track_id", idProp ("Track id.") },
                                  { "pattern_id", idProp ("Pattern id.") },
                                  { "start_bar", prop ("number", "1-based bar.") },
                                  { "repeat", prop ("integer", "How many copies back to back, 1..64. Default 1.") } },
                                { "track_id", "pattern_id", "start_bar" }) }, placePattern },
                    { { "remove_clips", "Remove the clips on a track that start in a bar range. Without a range, clears the whole track.",
                        schema ({ { "track_id", idProp ("Track id.") },
                                  { "from_bar", prop ("number", "1-based bar, inclusive.") },
                                  { "to_bar", prop ("number", "1-based bar, exclusive.") } },
                                { "track_id" }) }, removeClips },
                    { { "set_mixer_channel", "Change a mixer channel: name, volume, pan, mute, solo, mono. Channel 0 is master.",
                        schema ({ { "channel", prop ("integer", "Mixer channel index; 0 is master.") },
                                  { "name", prop ("string", "New name (not master).") },
                                  { "volume_db", volProp }, { "pan", panProp },
                                  { "muted", prop ("boolean", "Mute.") },
                                  { "solo", prop ("boolean", "Solo (not master).") },
                                  { "mono", prop ("boolean", "Sum the channel to mono after its effects.") },
                                  { "direct_out", prop ("integer", "-1 = nowhere (silent), 0 = normal output, 2..4 = straight to that audio device output pair, past the master.") },
                                  { "output", prop ("integer", "Where the channel goes: 0 = master, or another channel number to use it as a bus.") } },
                                { "channel" }) }, setMixerChannel },
                    { { "add_effect", ("Add a built-in effect at the end of a mixer channel's chain (max 8). Effect types and their params:\n" + effectCatalogue()),
                        schema ({ { "channel", prop ("integer", "Mixer channel; 0 is master.") },
                                  { "type", enumProp ([] { juce::StringArray t; for (const auto x : dsp::allEffectTypes) t.add (dsp::toString (x)); return t; }(), "Effect type.") },
                                  { "params", prop ("object", "Optional parameter id to number, within the ranges listed.") },
                                  { "sidechain_channel", prop ("integer", "Compressor or gate only: the channel that triggers it (for example the kick).") } },
                                { "channel", "type" }) }, addEffect },
                    { { "set_effect", "Change an effect: params, bypass, or its sidechain (0 removes the sidechain).",
                        schema ({ { "effect_id", idProp ("Effect id from get_song.") },
                                  { "params", prop ("object", "Parameter id to number.") },
                                  { "bypassed", prop ("boolean", "Bypass the effect.") },
                                  { "sidechain_channel", prop ("integer", "Channel that triggers it; 0 removes the sidechain.") } },
                                { "effect_id" }) }, setEffect },
                    { { "inspect_vocal_studio", "Read-only inspection of a Mr. Vocal Studio rack: outer params, macros, ordered internal stages and locks.",
                        schema ({ { "effect_id", idProp ("Mr. Vocal Studio effect id.") } }, { "effect_id" }), false }, inspectVocalStudio },
                    { { "propose_vocal_studio_edit", "Validated edit to a Mr. Vocal Studio rack: outer params/macros or an unlocked stage's bypass/params.",
                        schema ({ { "effect_id", idProp ("Mr. Vocal Studio effect id.") },
                                  { "outer_params", prop ("object", "Optional outer param/macro id to number.") },
                                  { "child_id", prop ("string", "Optional stage child_id from inspect_vocal_studio.") },
                                  { "child_bypass", prop ("boolean", "Optional stage bypass.") },
                                  { "child_params", prop ("object", "Optional stage param id to number.") },
                                  { "reason", prop ("string", "Short musical explanation.") } },
                                { "effect_id" }) }, proposeVocalStudioEdit },
                    { { "add_automation", "Draw an automation curve for a mixer control over the song: channel volume (values in dB), pan (-1 left .. 1 right) or a built-in effect parameter (its own units, see get_song). Straight (or bent, with bend) between points, flat before the first and after the last. Replaces the points if the control already has a lane. Returns lane_id.",
                        schema ({ { "channel", prop ("integer", "Mixer channel, 0 = master.") },
                                  { "target", prop ("string", "volume, pan or effect.") },
                                  { "effect_id", idProp ("For target effect: the effect id from get_song.") },
                                  { "param", prop ("string", "For target effect: the parameter id, e.g. cutoff, mix, threshold. For a plugin effect: plugin:<id> as get_song reports it on an existing lane; plugin values are 0 to 1.") },
                                  { "points", pointsProp } },
                                { "channel", "target", "points" }) }, addAutomation },
                    { { "set_automation", "Replace a lane's points, switch the lane on or off, or set its mode.",
                        schema ({ { "lane_id", idProp ("Lane id from get_song.") },
                                  { "enabled", prop ("boolean", "Off keeps the curve but stops it driving the control.") },
                                  { "mode", enumProp ({ "off", "read", "touch", "latch", "write", "trim" }, "off ignores the lane; read plays the curve; touch, latch and write record the user's control moves while the song plays (write switches to touch after one pass); trim moves the whole curve up or down when the user moves the control.") },
                                  { "points", pointsProp } },
                                { "lane_id" }) }, setAutomation },
                    { { "remove_automation", "Delete an automation lane. The control keeps its fader or knob value.",
                        schema ({ { "lane_id", idProp ("Lane id from get_song.") } }, { "lane_id" }) }, removeAutomation },
                    { { "analyze_notes", "Analyse an instrument's notes in one pattern (pattern_id) or across the whole song: key, range, density, velocity, how a pianist would share them between the hands, and the chords (named for the key) every chord_every_beats beats. Read-only.",
                        schema ({ { "instrument_id", idProp ("Instrument id.") },
                                  { "pattern_id", idProp ("Optional: one pattern instead of the whole song.") },
                                  { "chord_every_beats", prop ("number", "Chord window in beats, default one bar.") } },
                                { "instrument_id" }), false }, analyzeNotes },
                    { { "split_hands", "Split a piano part into two instruments: the left-hand notes of every pattern move to a copy of the instrument named '<name> left hand' (same sound and channel); the right hand stays.",
                        schema ({ { "instrument_id", idProp ("Instrument id.") } }, { "instrument_id" }) }, splitHandsTool },
                    { { "get_chords", "Read the chord lane: the song key, key changes, and each chord with its id, bar, length, name and Roman numeral. Read-only.",
                        schema ({ { "from_bar", prop ("number", "Optional first bar.") },
                                  { "to_bar", prop ("number", "Optional last bar.") } },
                                {}), false }, getChords },
                    { { "set_chords", "Write chords on the chord lane from a bar, one after another, replacing what is there. Chords are names (Am7, G/B, Fmaj7) or Roman numerals in the key there (vi, IV, V7/vi, bVII). Parts written from the chords are rewritten.",
                        schema ({ { "at_bar", prop ("number", "1-based bar where the first chord starts.") },
                                  { "chords", prop ("string", "Chords separated by spaces, e.g. 'I V vi IV' or 'C G/B Am F'.") },
                                  { "beats_each", prop ("number", "Length of each chord in beats; default one bar.") } },
                                { "at_bar", "chords" }) }, setChords },
                    { { "edit_chord", "Change one chord on the chord lane (chord_id from get_chords): what it is, its length, or remove it.",
                        schema ({ { "chord_id", idProp ("Chord id from get_chords.") },
                                  { "chord", prop ("string", "New chord: a name or a Roman numeral.") },
                                  { "length_beats", prop ("number", "New length in beats.") },
                                  { "remove", prop ("boolean", "true deletes the chord.") } },
                                { "chord_id" }) }, editChord },
                    { { "set_key", "Set the song key, or change key from a bar on (a modulation). Keys: C, F#m, Bb, D Dorian, A harmonic minor, E Phrygian dominant... keep=shape keeps the chords' numbers so their notes move; keep=sound keeps their notes and renames them in the new key.",
                        schema ({ { "key", prop ("string", "The key.") },
                                  { "from_bar", prop ("number", "1-based bar; leave out (or 1) for the whole song.") },
                                  { "keep", enumProp ({ "shape", "sound" }, "What the chords keep. Default shape.") } },
                                { "key" }) }, setKey },
                    { { "get_lyrics", "Read the lyrics lane: each line with its id, bar, length, text, syllable count and the chord where it starts, and all lyrics as text with section headings. Read-only.",
                        schema ({}, {}), false }, getLyrics },
                    { { "set_lyrics", "Place lyrics on the lyrics lane from a bar (each text line takes bars_per_line bars; an empty line leaves a bar), or change, move or remove one line (line_id from get_lyrics). Write lyrics only when the user asks you to.",
                        schema ({ { "line_id", idProp ("Existing line; leave out to place new lyrics.") },
                                  { "at_bar", prop ("number", "1-based bar.") },
                                  { "text", prop ("string", "The lyrics: several lines for new lyrics, one line for an existing line.") },
                                  { "bars_per_line", prop ("integer", "1..16, default 1.") },
                                  { "remove", prop ("boolean", "true deletes the line.") } },
                                {}) }, setLyrics },
                    { { "set_marker", "Add a song marker (a named place such as Verse or Chorus), or rename, move or remove one (marker_id from get_song).",
                        schema ({ { "marker_id", idProp ("Existing marker; leave out to add a new one.") },
                                  { "at_bar", prop ("number", "1-based bar, fractions allowed.") },
                                  { "name", prop ("string", "Marker name.") },
                                  { "remove", prop ("boolean", "true deletes the marker.") } },
                                {}) }, setMarker },
                    { { "set_looper", "Looper settings: how many bars a new loop recording lasts, and when pads start and stop after a press.",
                        schema ({ { "record_bars", prop ("integer", "1..16 bars; 0 = records until the user presses the pad again.") },
                                  { "launch", prop ("string", "bar, beat, loop (the longest playing loop's start) or off (at once).") },
                                  { "pads_shown", prop ("integer", "8 or 16 pads in the view (hidden pads keep their audio).") },
                                  { "hear_input", prop ("boolean", "The audio input plays to the master.") },
                                  { "capture_performance", prop ("boolean", "On transport stop, what the pads played is written to tracks.") },
                                  { "first_loop_sets_tempo", prop ("boolean", "The first loop is recorded free and sets the song tempo.") } },
                                {}) }, setLooper },
                    { { "set_looper_pad", "Change a looper pad (1..16, see get_song): its name, level, mixer channel or loop length, or clear it. You cannot record or launch pads: the user does that live.",
                        schema ({ { "pad", prop ("integer", "Pad number, 1..16.") },
                                  { "name", prop ("string", "Pad name.") },
                                  { "level_db", prop ("number", "-60..+6 dB.") },
                                  { "channel", prop ("integer", "Mixer channel, 0 = master.") },
                                  { "length_bars", prop ("number", "Loop length in bars; the audio is stretched to fit.") },
                                  { "group", prop ("string", "A, B, C, D (one pad of a group plays at a time) or none.") },
                                  { "one_shot", prop ("boolean", "true: the pad plays once, then stops.") },
                                  { "clear", prop ("boolean", "true empties the pad.") } },
                                { "pad" }) }, setLooperPad },
                    { { "split_clips", "Cut every clip on a track that crosses a bar position into two; the parts keep playing the same material.",
                        schema ({ { "track_id", idProp ("Track id.") },
                                  { "at_bar", prop ("number", "1-based bar, fractions allowed (5.5 = the middle of bar 5).") } },
                                { "track_id", "at_bar" }) }, splitClips },
                    { { "quantize_notes", "Move an instrument's notes in a pattern onto a grid (piano-roll notes only, not steps). Keeps note lengths unless lengths is true.",
                        schema ({ { "pattern_id", idProp ("Pattern id.") },
                                  { "instrument_id", idProp ("Instrument id.") },
                                  { "grid", prop ("string", "1/4, 1/8, 1/16, 1/32, 1/8T or 1/16T.") },
                                  { "strength_percent", prop ("number", "0..100, default 100. Lower keeps some human feel.") },
                                  { "lengths", prop ("boolean", "Also snap note ends.") } },
                                { "pattern_id", "instrument_id", "grid" }) }, quantize },
                    { { "edit_audio_clips", "Set clip gain, fades, fade shape, looping, crossfading and tempo matching on the audio clips of a track that start in a bar range (all of them without a range).",
                        schema ({ { "track_id", idProp ("Track id.") },
                                  { "from_bar", prop ("number", "1-based bar, inclusive.") },
                                  { "to_bar", prop ("number", "1-based bar, exclusive.") },
                                  { "gain_db", prop ("number", "Clip gain in dB, -48..+12.") },
                                  { "fade_in_beats", prop ("number", "Fade-in length in beats, 0 removes it.") },
                                  { "fade_out_beats", prop ("number", "Fade-out length in beats, 0 removes it.") },
                                  { "fade_shape", enumProp ({ "linear", "fast", "slow", "s-curve" }, "Curve of both fades.") },
                                  { "loop", prop ("boolean", "Repeat the file past its end, so the clip can be longer than the file.") },
                                  { "crossfade", prop ("boolean", "Fade automatically where the clip overlaps another audio clip (default on).") },
                                  { "source_bpm", prop ("number", "Tempo the recording was played at: the clip is time-stretched (pitch kept) to the song tempo and follows tempo changes. 0 turns it off.") } },
                                { "track_id" }) }, editAudioClips },
                    { { "remove_effect", "Remove an effect from its channel.",
                        schema ({ { "effect_id", idProp ("Effect id from get_song.") } }, { "effect_id" }) }, removeEffect },
                    { { "set_send", "Create, change or remove a send from one channel to another (an aux or bus, never the master). Max 4 per channel.",
                        schema ({ { "channel", prop ("integer", "Source channel, 1 or more.") },
                                  { "target", prop ("integer", "Destination channel, 1 or more.") },
                                  { "level_db", prop ("number", "Send level in dB, -100..+6. Default -6 for a new send.") },
                                  { "pre_fader", prop ("boolean", "Tap before the source's fader.") },
                                  { "muted", prop ("boolean", "Silence the send but keep it.") },
                                  { "invert", prop ("boolean", "Flip the send's polarity.") },
                                  { "remove", prop ("boolean", "Remove this send.") } },
                                { "channel", "target" }) }, setSend },
                    { { "add_bus", "Add a bus channel (for sends or grouping). With effect, it becomes an effects bus holding that effect fully wet.",
                        schema ({ { "name", prop ("string", "Bus name (default Bus N, or '<Effect> bus').") },
                                  { "effect", enumProp ({ "reverb", "delay", "chorus", "phaser" }, "Make it an effects bus with this effect at 100% wet.") } }) }, addBus },
                    { { "route_channels", "Route several channels at once: into one new group bus (their outputs move there), or add a send from each to a bus (their outputs stay).",
                        schema ({ { "channels", prop ("array", "Source channel numbers, 1 or more each.") },
                                  { "to_new_group", prop ("boolean", "Create a group bus and move the outputs into it.") },
                                  { "send_to", prop ("integer", "Instead: add a send from each channel to this bus.") },
                                  { "level_db", prop ("number", "Send level, default -6.") } },
                                { "channels" }) }, routeChannels },
                    { { "remove_bus", "Delete a bus nothing plays through. What pointed at it goes to the master; higher channel numbers move down by one.",
                        schema ({ { "channel", prop ("integer", "The bus channel.") } }, { "channel" }) }, removeBus },
                };
            }();
            return list;
        }
    }

    // -------------------------------------------------------------------- public API
    juce::String ToolResult::toModelText() const
    {
        if (! ok)
            return "Error: " + error;
        auto o = obj();
        if (summary.isNotEmpty()) put (o, "done", summary);
        if (! data.isVoid()) put (o, "result", data);
        return juce::JSON::toString (o, true);
    }

    const std::vector<ToolSpec>& SongTools::specs()
    {
        static const std::vector<ToolSpec> list = [] {
            std::vector<ToolSpec> s;
            for (const auto& e : entries()) s.push_back (e.spec);
            for (const auto& e : hostEntries()) s.push_back (e.spec);
            for (const auto& spec : mixtools::specs()) s.push_back (spec);
            return s;
        }();
        return list;
    }

    const ToolSpec* SongTools::find (const juce::String& name)
    {
        for (const auto& s : specs())
            if (s.name == name)
                return &s;
        return nullptr;
    }

    juce::String SongTools::destructiveAction (const juce::String& name, const juce::var& input)
    {
        const auto flag = [&input] (const char* key) { return static_cast<bool> (input.getProperty (key, false)); };
        if (name == "remove_instrument")  return "remove an instrument and its notes";
        if (name == "remove_clips")       return "remove clips from the arrangement";
        if (name == "remove_effect")      return "remove an effect";
        if (name == "remove_bus")         return "remove a bus";
        if (name == "remove_automation")  return "remove automation";
        if (name == "remove_track")       return "remove a track and its clips";
        if (name == "remove_notes")       return "remove notes";
        if (name == "clear_pattern")      return "clear a pattern";
        if (name == "set_marker" && flag ("remove"))    return "remove a marker";
        if (name == "set_send" && flag ("remove"))      return "remove a send";
        if (name == "set_looper_pad" && flag ("clear")) return "empty a looper pad";
        if (name == "mix_stage" && input.getProperty ("action", {}).toString() == "revert")
            return "undo the mix changes made since a stage started";
        return {};
    }

    ToolResult SongTools::run (model::Project& p, const juce::String& name, const juce::var& input, StudioHost* host)
    {
        for (const auto& e : hostEntries())
        {
            if (e.spec.name != name)
                continue;
            if (host == nullptr)
                return ToolResult::failure ("this tool needs the running app");
            if (! input.isVoid() && input.getDynamicObject() == nullptr)
                return ToolResult::failure ("input must be a JSON object");
            const var empty (new juce::DynamicObject());
            Args args (input.isVoid() ? empty : input);
            try
            {
                return e.handler (p, args, *host);
            }
            catch (const std::exception& ex)
            {
                return ToolResult::failure (juce::String ("internal error: ") + ex.what());
            }
        }

        for (const auto& e : entries())
        {
            if (e.spec.name != name)
                continue;
            if (! input.isVoid() && input.getDynamicObject() == nullptr)
                return ToolResult::failure ("input must be a JSON object");
            const var empty (new juce::DynamicObject());
            Args args (input.isVoid() ? empty : input);
            try
            {
                return e.handler (p, args);
            }
            catch (const std::exception& ex)
            {
                return ToolResult::failure (juce::String ("internal error: ") + ex.what());
            }
        }
        if (! input.isVoid() && input.getDynamicObject() == nullptr)
            return ToolResult::failure ("input must be a JSON object");
        try
        {
            if (auto r = mixtools::run (p, name, input, host))
                return *r;
        }
        catch (const std::exception& ex)
        {
            return ToolResult::failure (juce::String ("internal error: ") + ex.what());
        }
        return ToolResult::failure ("unknown tool '" + name + "'");
    }

    var SongTools::describeSong (const model::Project& p)
    {
        auto root = obj();
        put (root, "bpm", p.bpm);
        if (! p.tempoPoints.empty())
        {
            juce::Array<var> tempoChanges;
            for (const auto& pt : p.tempoPoints)
            {
                auto o = obj();
                put (o, "bar", beatToBar (p, pt.beat));
                put (o, "bpm", pt.bpm);
                tempoChanges.add (o);
            }
            put (root, "tempo_changes", tempoChanges);
        }
        put (root, "time_signature", juce::String (p.timeSigNumerator) + "/" + juce::String (p.timeSigDenominator));
        put (root, "song_length_bars", beatToBar (p, p.contentEndBeat()) - 1.0);
        put (root, "loop", juce::String (p.loopEnabled ? "on" : "off") + ", bars " + juce::String (beatToBar (p, p.loopStartBeat))
                               + " to " + juce::String (beatToBar (p, p.loopEndBeat)));

        juce::Array<var> instruments;
        for (const auto& i : p.instruments) instruments.add (describeInstrument (i));
        put (root, "instruments", instruments);

        juce::Array<var> patterns;
        for (const auto& pat : p.patterns) patterns.add (describePatternSummary (p, pat));
        put (root, "patterns", patterns);

        juce::Array<var> tracks;
        for (const auto& t : p.tracks)
        {
            auto o = obj();
            put (o, "id", idVar (t.id));
            put (o, "name", utf8 (t.name));
            put (o, "kind", model::trackKindName (t.kind));
            if (t.folder != model::invalidId) put (o, "folder_id", idVar (t.folder));
            put (o, "muted", t.muted);
            if (t.solo) put (o, "solo", true);
            if (t.frozen)   // the user freezes and unfreezes tracks; edits make a frozen track play live
                put (o, "frozen", p.playsFrozen (t) ? "yes" : "changed since freezing, plays live");
            put (o, "mixer_channel", t.mixerChannel);
            if (t.holdsClips())
            {
                if (t.armed) put (o, "armed", true);
                put (o, "input", juce::String (t.input.name()));
                if (t.monitor != model::InputMonitor::off)
                    put (o, "monitor", t.monitor == model::InputMonitor::always ? "always" : "auto");
            }
            juce::Array<var> clips;
            for (const auto& c : t.clips)
            {
                auto co = obj();
                put (co, "start_bar", beatToBar (p, c.startBeat));
                put (co, "length_bars", round2 (c.lengthBeats / p.beatsPerBar()));
                if (c.kind == model::ClipKind::pattern)
                    put (co, "pattern_id", idVar (c.patternId));
                else if (c.kind == model::ClipKind::automation)
                {
                    if (const auto* curve = p.findAutomationClip (c.automationId))
                        put (co, "automation_clip", utf8 (curve->name));
                }
                else
                    put (co, "audio", juce::File (utf8 (c.audioFile)).getFileName());
                if (c.kind == model::ClipKind::audio && std::abs (c.gain - 1.0f) > 0.001f)
                    put (co, "gain_db", round2 (20.0 * std::log10 (std::max (1.0e-5, static_cast<double> (c.gain)))));
                if (c.fadeInBeats > 0.0) put (co, "fade_in_beats", round2 (c.fadeInBeats));
                if (c.fadeOutBeats > 0.0) put (co, "fade_out_beats", round2 (c.fadeOutBeats));
                if (c.kind == model::ClipKind::audio && (c.fadeInBeats > 0.0 || c.fadeOutBeats > 0.0)
                    && (c.fadeInShape != model::FadeShape::linear || c.fadeOutShape != model::FadeShape::linear))
                    put (co, "fade_shape", juce::String (model::fadeShapeName (c.fadeInShape)) + "/" + model::fadeShapeName (c.fadeOutShape));
                if (c.loop) put (co, "loop", true);
                if (c.sourceBpm > 0.0) put (co, "source_bpm", c.sourceBpm);
                if (c.kind == model::ClipKind::audio && ! c.crossfade) put (co, "crossfade", false);
                clips.add (co);
            }
            put (o, "clips", clips);
            tracks.add (o);
        }
        put (root, "tracks", tracks);

        juce::Array<var> mixer;
        for (size_t c = 0; c < p.mixer.size(); ++c)
        {
            const auto& m = p.mixer[c];
            auto o = obj();
            put (o, "channel", static_cast<int> (c));
            put (o, "name", c == 0 ? juce::String ("Master") : utf8 (m.name));
            put (o, "volume_db", round2 (gainToDb (m.volume)));
            put (o, "pan", round2 (m.pan));
            if (m.muted) put (o, "muted", true);
            if (m.solo) put (o, "solo", true);
            if (m.mono) put (o, "mono", true);
            if (m.directOut != 0) put (o, "direct_out", m.directOut);
            if (c > 0) put (o, "output", m.output);
            if (! m.effects.empty())
            {
                juce::Array<var> effects;
                for (const auto& e : m.effects) effects.add (describeEffect (e));
                put (o, "effects", effects);
            }
            if (! m.sends.empty())
            {
                juce::Array<var> sends;
                for (const auto& sd : m.sends)
                {
                    auto so = obj();
                    put (so, "target", sd.target);
                    put (so, "level_db", round2 (gainToDb (sd.level)));
                    if (sd.preFader) put (so, "pre_fader", true);
                    if (sd.muted) put (so, "muted", true);
                    if (sd.inverted) put (so, "invert", true);
                    sends.add (so);
                }
                put (o, "sends", sends);
            }
            mixer.add (o);
        }
        put (root, "mixer", mixer);

        if (! p.automation.empty())
        {
            juce::Array<var> lanes;
            for (const auto& l : p.automation)
            {
                auto o = obj();
                put (o, "lane_id", idVar (l.id));
                put (o, "controls", targetName (p, l));
                put (o, "channel", l.channel);
                put (o, "target", l.target == model::AutomationTarget::volume ? "volume"
                                 : l.target == model::AutomationTarget::pan ? "pan"
                                 : l.target == model::AutomationTarget::sendLevel ? "sendLevel" : "effect");
                if (l.target == model::AutomationTarget::sendLevel)
                    put (o, "send_target", l.sendTarget);
                if (l.target == model::AutomationTarget::effectParam)
                {
                    put (o, "effect_id", idVar (l.effectId));
                    put (o, "param", utf8 (l.param));
                    if (! l.label.empty()) put (o, "label", utf8 (l.label));
                }
                if (! l.enabled) put (o, "enabled", false);
                if (l.mode != model::AutomationMode::read) put (o, "mode", juce::String (model::automationModeName (l.mode)));
                juce::Array<var> pts;
                for (const auto& pt : l.points)
                {
                    if (pts.size() >= 64) { put (o, "points_truncated", true); break; }
                    auto po = obj();
                    put (po, "bar", beatToBar (p, pt.beat));
                    put (po, "value", fromLaneValue (l, pt.value));
                    if (std::abs (pt.curve) > 1.0e-4f) put (po, "bend", round2 (pt.curve));
                    pts.add (po);
                }
                put (o, "points", pts);
                lanes.add (o);
            }
            put (root, "automation", lanes);
        }

        {
            // The song's key, from every pitched instrument's notes.
            std::vector<model::Note> all;
            for (const auto& i : p.instruments)
                if (! model::isDrum (i.kind) && ! (i.kind == model::InstrumentKind::soundfont && i.bank == 128))
                {
                    auto notes = model::notation::arrangedNotes (p, i.id);
                    all.insert (all.end(), notes.begin(), notes.end());
                }
            if (! all.empty())
                put (root, "detected_key", juce::String::fromUTF8 (model::notation::keyName (model::notation::detectKey (all)).c_str()));
        }

        if (! p.markers.empty())
        {
            juce::Array<var> markers;
            for (const auto& m : p.markers)
            {
                auto mo = obj();
                put (mo, "id", static_cast<juce::int64> (m.id));
                put (mo, "name", juce::String::fromUTF8 (m.name.c_str()));
                put (mo, "bar", m.beat / p.beatsPerBar() + 1.0);
                markers.add (mo);
            }
            put (root, "markers", markers);
        }

        if (! p.looper.isDefault())
        {
            auto lo = obj();
            put (lo, "record_bars", p.looper.recordBars);
            put (lo, "launch", juce::String (p.looper.quantize == model::LaunchQuantize::beat ? "beat"
                                           : p.looper.quantize == model::LaunchQuantize::off ? "off"
                                           : p.looper.quantize == model::LaunchQuantize::loop ? "loop" : "bar"));
            put (lo, "pads_shown", p.looper.bankSize);
            put (lo, "hear_input", p.looper.hearInput);
            put (lo, "capture_performance", p.looper.capturePerformance);
            put (lo, "first_loop_sets_tempo", p.looper.firstLoopSetsTempo);
            juce::Array<var> pads;
            for (size_t i = 0; i < p.looper.pads.size(); ++i)
            {
                const auto& slot = p.looper.pads[i];
                if (slot.empty() && slot.name.empty())
                    continue;
                auto po = obj();
                put (po, "pad", static_cast<int> (i) + 1);
                put (po, "name", juce::String::fromUTF8 (slot.name.c_str()));
                put (po, "has_audio", ! slot.empty());
                if (! slot.empty())
                {
                    put (po, "length_bars", slot.lengthBeats / p.beatsPerBar());
                    put (po, "level_db", juce::Decibels::gainToDecibels (slot.gain, -60.0f));
                    put (po, "channel", slot.mixerChannel);
                    if (slot.group > 0) put (po, "group", juce::String ("ABCD").substring (slot.group - 1, slot.group));
                    if (slot.oneShot)   put (po, "one_shot", true);
                    if (! slot.undoLayers.empty()) put (po, "layers", static_cast<int> (slot.undoLayers.size()) + 1);
                }
                pads.add (po);
            }
            put (lo, "pads", pads);
            put (root, "looper", lo);
        }
        return root;
    }

    int parseKey (const juce::var& v)
    {
        if (isNumber (v))
        {
            const auto d = static_cast<double> (v);
            return (d >= 0 && d <= 127 && std::floor (d) == d) ? static_cast<int> (d) : -1;
        }
        const auto s = v.toString().trim();
        if (s.isEmpty()) return -1;

        static const int base[] = { 9, 11, 0, 2, 4, 5, 7 };  // A B C D E F G
        const auto letter = juce::CharacterFunctions::toUpperCase (s[0]);
        if (letter < 'A' || letter > 'G') return -1;
        int semitone = base[letter - 'A'];
        int pos = 1;
        while (pos < s.length() && (s[pos] == '#' || s[pos] == 'b'))
        {
            semitone += s[pos] == '#' ? 1 : -1;
            ++pos;
        }
        const auto octaveText = s.substring (pos);
        if (octaveText.isEmpty() || ! octaveText.containsOnly ("-0123456789")) return -1;
        const auto key = (octaveText.getIntValue() + 1) * 12 + semitone;
        return key >= 0 && key <= 127 ? key : -1;
    }

    juce::String keyName (int midiKey)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        if (midiKey < 0 || midiKey > 127) return "?";
        return juce::String (names[midiKey % 12]) + juce::String (midiKey / 12 - 1);
    }
}
