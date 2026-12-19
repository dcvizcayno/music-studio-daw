#include "ms/model/MrInstruments.h"
#include "ms/model/GeneralMidi.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

namespace ms::model::instruments
{
    namespace
    {
        std::string lowerAscii (std::string_view s)
        {
            std::string out;
            out.reserve (s.size());
            for (const char c : s)
                out.push_back (static_cast<char> (std::tolower (static_cast<unsigned char> (c))));
            return out;
        }

        bool isHexSha256 (std::string_view s) noexcept
        {
            if (s.size() != 64)
                return false;
            for (const char c : s)
                if (! ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                    return false;
            return true;
        }

        bool isSafeRelativePath (std::string_view p) noexcept
        {
            if (p.empty() || p.size() > 260)
                return false;
            if (p.front() == '/' || p.front() == '\\' || p.find ('\\') != std::string_view::npos)
                return false;
            if (p.size() >= 2 && std::isalpha (static_cast<unsigned char> (p[0])) && p[1] == ':')
                return false;
            if (p.find ('\0') != std::string_view::npos)
                return false;
            size_t start = 0;
            while (start <= p.size())
            {
                auto slash = p.find ('/', start);
                if (slash == std::string_view::npos) slash = p.size();
                const auto seg = p.substr (start, slash - start);
                if (seg.empty() || seg == "." || seg == "..")
                    return false;
                if (slash == p.size())
                    break;
                start = slash + 1;
            }
            return true;
        }

        const char* const drumNames[47] {
            "Acoustic Bass Drum", "Bass Drum 1", "Side Stick", "Acoustic Snare", "Hand Clap",
            "Electric Snare", "Low Floor Tom", "Closed Hi-Hat", "High Floor Tom", "Pedal Hi-Hat",
            "Low Tom", "Open Hi-Hat", "Low-Mid Tom", "Hi-Mid Tom", "Crash Cymbal 1",
            "High Tom", "Ride Cymbal 1", "Chinese Cymbal", "Ride Bell", "Tambourine",
            "Splash Cymbal", "Cowbell", "Crash Cymbal 2", "Vibraslap", "Ride Cymbal 2",
            "Hi Bongo", "Low Bongo", "Mute Hi Conga", "Open Hi Conga", "Low Conga",
            "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa",
            "Maracas", "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro",
            "Claves", "Hi Wood Block", "Low Wood Block", "Mute Cuica", "Open Cuica",
            "Mute Triangle", "Open Triangle"
        };

        struct GsKitSpec { const char* ledgerId; int program; const char* name; };
        constexpr GsKitSpec gsKitSpecs[13] {
            { "K000",   0, "Standard kit" },
            { "K001",   1, "Standard 2 kit" },
            { "K002",   2, "Standard 3 kit" },
            { "K008",   8, "Room kit" },
            { "K016",  16, "Power kit" },
            { "K024",  24, "Electronic kit" },
            { "K025",  25, "TR-808 kit" },
            { "K026",  26, "Dance kit" },
            { "K032",  32, "Jazz kit" },
            { "K040",  40, "Brush kit" },
            { "K048",  48, "Orchestra kit" },
            { "K056",  56, "SFX kit" },
            { "K127", 127, "CM-64 kit" }
        };

        EditorFamily editorForGmProgram (int p) noexcept
        {
            if (p == 2 || p == 4 || p == 5 || p == 7) return EditorFamily::electricKeys;
            if (p == 6 || p == 15 || p == 45 || p == 46 || (p >= 104 && p <= 111)) return EditorFamily::pluckedVoices;
            if (p < 8)   return EditorFamily::concertPiano;
            if (p < 16)  return EditorFamily::malletsBells;
            if (p < 21)  return EditorFamily::organ;
            if (p < 24)  return EditorFamily::winds;
            if (p < 26)  return EditorFamily::acousticGuitar;
            if (p < 32)  return EditorFamily::electricGuitar;
            if (p < 38)  return EditorFamily::bassGuitar;
            if (p < 40)  return EditorFamily::bassSynth;
            if (p == 47 || (p >= 112 && p <= 119)) return EditorFamily::percussion;
            if (p < 50)  return EditorFamily::bowedStrings;
            if (p < 52)  return EditorFamily::atmospheres;
            if (p < 55)  return EditorFamily::vocalEnsemble;
            if (p == 55) return EditorFamily::orchestralLayers;
            if (p < 64)  return EditorFamily::brass;
            if (p < 80)  return EditorFamily::winds;
            if (p < 88)  return EditorFamily::leadSynth;
            if (p < 96)  return EditorFamily::atmospheres;
            if (p < 104) return EditorFamily::soundDesign;
            return EditorFamily::soundDesign;
        }
    }

    const char* rendererName (RendererKind r) noexcept
    {
        switch (r)
        {
            case RendererKind::multisample:    return "Multisample";
            case RendererKind::modeledStrings: return "Modeled strings";
            case RendererKind::subtractive:    return "Subtractive";
            case RendererKind::fmAm:           return "FM / AM";
            case RendererKind::wavetable:      return "Wavetable";
            case RendererKind::percussion:     return "Percussion";
            case RendererKind::soundFont:      return "SoundFont";
            case RendererKind::legacySynth:    return "Studio Synth";
            case RendererKind::legacyDrums:    return "Drum voices";
            case RendererKind::legacySampler:  return "Sampler";
        }
        return "Subtractive";
    }

    const char* rendererId (RendererKind r) noexcept
    {
        switch (r)
        {
            case RendererKind::multisample:    return "multisample";
            case RendererKind::modeledStrings: return "modeledStrings";
            case RendererKind::subtractive:    return "subtractive";
            case RendererKind::fmAm:           return "fmAm";
            case RendererKind::wavetable:      return "wavetable";
            case RendererKind::percussion:     return "percussion";
            case RendererKind::soundFont:      return "soundFont";
            case RendererKind::legacySynth:    return "legacySynth";
            case RendererKind::legacyDrums:    return "legacyDrums";
            case RendererKind::legacySampler:  return "legacySampler";
        }
        return "subtractive";
    }

    std::optional<RendererKind> rendererFromId (std::string_view s) noexcept
    {
        for (int i = 0; i <= static_cast<int> (RendererKind::legacySampler); ++i)
        {
            const auto k = static_cast<RendererKind> (i);
            if (s == rendererId (k))
                return k;
        }
        return std::nullopt;
    }

    const char* editorFamilyName (EditorFamily f) noexcept
    {
        switch (f)
        {
            case EditorFamily::concertPiano:     return "Concert piano";
            case EditorFamily::electricKeys:     return "Electric keys";
            case EditorFamily::organ:            return "Organ";
            case EditorFamily::acousticGuitar:   return "Acoustic guitar";
            case EditorFamily::electricGuitar:   return "Electric guitar";
            case EditorFamily::bassGuitar:       return "Bass guitar";
            case EditorFamily::sub808:           return "808 and sub";
            case EditorFamily::drumKit:          return "Drum kit";
            case EditorFamily::percussion:       return "Percussion";
            case EditorFamily::loopSlicer:       return "Loop slicer";
            case EditorFamily::bowedStrings:     return "Bowed strings";
            case EditorFamily::pluckedVoices:    return "Plucked voices";
            case EditorFamily::brass:            return "Brass";
            case EditorFamily::winds:            return "Winds";
            case EditorFamily::vocalEnsemble:    return "Vocal ensemble";
            case EditorFamily::malletsBells:     return "Mallets and bells";
            case EditorFamily::leadSynth:        return "Lead synth";
            case EditorFamily::atmospheres:      return "Atmospheres";
            case EditorFamily::wavetable:        return "Wavetable";
            case EditorFamily::bassSynth:        return "Bass synth";
            case EditorFamily::patternSynth:     return "Pattern synth";
            case EditorFamily::chipSynth:        return "Chip synth";
            case EditorFamily::soundDesign:      return "Sound design";
            case EditorFamily::orchestralLayers: return "Orchestral layers";
        }
        return "Lead synth";
    }

    const char* editorFamilyId (EditorFamily f) noexcept
    {
        switch (f)
        {
            case EditorFamily::concertPiano:     return "concert_piano";
            case EditorFamily::electricKeys:     return "electric_keys";
            case EditorFamily::organ:            return "organ";
            case EditorFamily::acousticGuitar:   return "acoustic_guitar";
            case EditorFamily::electricGuitar:   return "electric_guitar";
            case EditorFamily::bassGuitar:       return "bass_guitar";
            case EditorFamily::sub808:           return "sub_808";
            case EditorFamily::drumKit:          return "drum_kit";
            case EditorFamily::percussion:       return "percussion";
            case EditorFamily::loopSlicer:       return "loop_slicer";
            case EditorFamily::bowedStrings:     return "bowed_strings";
            case EditorFamily::pluckedVoices:    return "plucked_voices";
            case EditorFamily::brass:            return "brass";
            case EditorFamily::winds:            return "winds";
            case EditorFamily::vocalEnsemble:    return "vocal_ensemble";
            case EditorFamily::malletsBells:     return "mallets_bells";
            case EditorFamily::leadSynth:        return "lead_synth";
            case EditorFamily::atmospheres:      return "atmospheres";
            case EditorFamily::wavetable:        return "wavetable";
            case EditorFamily::bassSynth:        return "bass_synth";
            case EditorFamily::patternSynth:     return "pattern_synth";
            case EditorFamily::chipSynth:        return "chip_synth";
            case EditorFamily::soundDesign:      return "sound_design";
            case EditorFamily::orchestralLayers: return "orchestral_layers";
        }
        return "lead_synth";
    }

    const char* qualityId (QualityMode q) noexcept
    {
        switch (q)
        {
            case QualityMode::eco:      return "eco";
            case QualityMode::balanced: return "balanced";
            case QualityMode::studio:   return "studio";
        }
        return "balanced";
    }

    const char* qualityName (QualityMode q) noexcept
    {
        switch (q)
        {
            case QualityMode::eco:      return "Eco";
            case QualityMode::balanced: return "Balanced";
            case QualityMode::studio:   return "Studio";
        }
        return "Balanced";
    }

    QualityMode qualityFromId (std::string_view s) noexcept
    {
        if (s == "eco")    return QualityMode::eco;
        if (s == "studio") return QualityMode::studio;
        return QualityMode::balanced;
    }

    const char* postFilterId (PostFilterMode m) noexcept
    {
        switch (m)
        {
            case PostFilterMode::lp6:       return "lp6";
            case PostFilterMode::lp12a:     return "lp12a";
            case PostFilterMode::lp12b:     return "lp12b";
            case PostFilterMode::lp24a:     return "lp24a";
            case PostFilterMode::lp24b:     return "lp24b";
            case PostFilterMode::hp6:       return "hp6";
            case PostFilterMode::hp12a:     return "hp12a";
            case PostFilterMode::hp12b:     return "hp12b";
            case PostFilterMode::hp24:      return "hp24";
            case PostFilterMode::bp12a:     return "bp12a";
            case PostFilterMode::bp12b:     return "bp12b";
            case PostFilterMode::lowShelf:  return "lowShelf";
            case PostFilterMode::highShelf: return "highShelf";
            case PostFilterMode::notch:     return "notch";
            case PostFilterMode::peak:      return "peak";
            case PostFilterMode::phaserA:   return "phaserA";
            case PostFilterMode::phaserB:   return "phaserB";
            case PostFilterMode::phaserC:   return "phaserC";
            case PostFilterMode::vowel:     return "vowel";
            case PostFilterMode::combPos:   return "combPos";
            case PostFilterMode::combNeg:   return "combNeg";
            case PostFilterMode::allpass:   return "allpass";
        }
        return "lp12a";
    }

    const char* postFilterName (PostFilterMode m) noexcept
    {
        switch (m)
        {
            case PostFilterMode::lp6:       return "LP 6 dB (Gentle)";
            case PostFilterMode::lp12a:     return "LP 12 dB (Clean)";
            case PostFilterMode::lp12b:     return "LP 12 dB (Warm)";
            case PostFilterMode::lp24a:     return "LP 24 dB (Ladder)";
            case PostFilterMode::lp24b:     return "LP 24 dB (Driven)";
            case PostFilterMode::hp6:       return "HP 6 dB (Gentle)";
            case PostFilterMode::hp12a:     return "HP 12 dB (Clean)";
            case PostFilterMode::hp12b:     return "HP 12 dB (Resonant)";
            case PostFilterMode::hp24:      return "HP 24 dB (Steep)";
            case PostFilterMode::bp12a:     return "BP 12 dB (Constant Gain)";
            case PostFilterMode::bp12b:     return "BP 12 dB (Peak)";
            case PostFilterMode::lowShelf:  return "Low Shelf";
            case PostFilterMode::highShelf: return "High Shelf";
            case PostFilterMode::notch:     return "Notch";
            case PostFilterMode::peak:      return "Peak / Bell";
            case PostFilterMode::phaserA:   return "Phaser A (4-Stage)";
            case PostFilterMode::phaserB:   return "Phaser B (6-Stage)";
            case PostFilterMode::phaserC:   return "Phaser C (Deep)";
            case PostFilterMode::vowel:     return "Moving Vowel";
            case PostFilterMode::combPos:   return "Comb (+)";
            case PostFilterMode::combNeg:   return "Comb (-)";
            case PostFilterMode::allpass:   return "All-Pass";
        }
        return "LP 12 dB (Clean)";
    }

    std::optional<PostFilterMode> postFilterFromId (std::string_view s) noexcept
    {
        for (const auto m : allPostFilterModes())
            if (s == postFilterId (m))
                return m;
        return std::nullopt;
    }

    const std::array<PostFilterMode, postFilterModeCount>& allPostFilterModes() noexcept
    {
        static constexpr std::array<PostFilterMode, postFilterModeCount> modes {
            PostFilterMode::lp6, PostFilterMode::lp12a, PostFilterMode::lp12b, PostFilterMode::lp24a, PostFilterMode::lp24b,
            PostFilterMode::hp6, PostFilterMode::hp12a, PostFilterMode::hp12b, PostFilterMode::hp24,
            PostFilterMode::bp12a, PostFilterMode::bp12b, PostFilterMode::lowShelf, PostFilterMode::highShelf,
            PostFilterMode::notch, PostFilterMode::peak, PostFilterMode::phaserA, PostFilterMode::phaserB, PostFilterMode::phaserC,
            PostFilterMode::vowel, PostFilterMode::combPos, PostFilterMode::combNeg, PostFilterMode::allpass
        };
        return modes;
    }

    const char* echoModeId (EchoMode m) noexcept
    {
        switch (m)
        {
            case EchoMode::monoDualTap: return "monoDualTap";
            case EchoMode::stereo:      return "stereo";
            case EchoMode::pingPong:    return "pingPong";
        }
        return "stereo";
    }

    const char* echoModeName (EchoMode m) noexcept
    {
        switch (m)
        {
            case EchoMode::monoDualTap: return "Mono Dual Tap";
            case EchoMode::stereo:      return "Stereo";
            case EchoMode::pingPong:    return "Alternating Stereo";
        }
        return "Stereo";
    }

    EchoMode echoModeFromId (std::string_view s) noexcept
    {
        if (s == "monoDualTap") return EchoMode::monoDualTap;
        if (s == "pingPong")    return EchoMode::pingPong;
        return EchoMode::stereo;
    }

    const char* dynamicsModeId (DynamicsMode m) noexcept
    {
        switch (m)
        {
            case DynamicsMode::patch:      return "patch";
            case DynamicsMode::limiter:    return "limiter";
            case DynamicsMode::softSat:    return "softSat";
            case DynamicsMode::hardSat:    return "hardSat";
            case DynamicsMode::distortion: return "distortion";
        }
        return "patch";
    }

    const char* dynamicsModeName (DynamicsMode m) noexcept
    {
        switch (m)
        {
            case DynamicsMode::patch:      return "Patch";
            case DynamicsMode::limiter:    return "Limiter";
            case DynamicsMode::softSat:    return "Soft Saturation";
            case DynamicsMode::hardSat:    return "Hard Saturation";
            case DynamicsMode::distortion: return "Distortion";
        }
        return "Patch";
    }

    DynamicsMode dynamicsModeFromId (std::string_view s) noexcept
    {
        if (s == "limiter")    return DynamicsMode::limiter;
        if (s == "softSat")    return DynamicsMode::softSat;
        if (s == "hardSat")    return DynamicsMode::hardSat;
        if (s == "distortion") return DynamicsMode::distortion;
        return DynamicsMode::patch;
    }

    const char* arpDirectionId (ArpDirection d) noexcept
    {
        switch (d)
        {
            case ArpDirection::up:       return "up";
            case ArpDirection::down:     return "down";
            case ArpDirection::upDown:   return "upDown";
            case ArpDirection::asPlayed: return "asPlayed";
            case ArpDirection::chord:    return "chord";
        }
        return "up";
    }

    const char* arpDirectionName (ArpDirection d) noexcept
    {
        switch (d)
        {
            case ArpDirection::up:       return "Up";
            case ArpDirection::down:     return "Down";
            case ArpDirection::upDown:   return "Up / Down";
            case ArpDirection::asPlayed: return "As Played";
            case ArpDirection::chord:    return "Chord";
        }
        return "Up";
    }

    ArpDirection arpDirectionFromId (std::string_view s) noexcept
    {
        if (s == "down")     return ArpDirection::down;
        if (s == "upDown")   return ArpDirection::upDown;
        if (s == "asPlayed") return ArpDirection::asPlayed;
        if (s == "chord")    return ArpDirection::chord;
        return ArpDirection::up;
    }

    const std::vector<LeadDefinition>& leads()
    {
        using E = EditorFamily;
        using R = RendererKind;
        using F = PostFilterMode;
        static const std::vector<LeadDefinition> list {
            // Phase 1 (13 songwriting leads) + Phase 2 (16 expression leads) + Phase 3 (36 library leads) = 65 exact rows P01..P65
            { "P01", "mr.ivory", "mr.ivory.felt-at-midnight.v1", "Mr Ivory", "Felt at midnight", 1, E::concertPiano, R::multisample, 16,
              "Electric keys / Mallets and bells", "piano,acoustic,felt,warm,keys",
              { "Hammer", "Felt", "Lid", "Pedal", "Body", "Key noise", "Width", "Room" },
              { 0.38f, 0.72f, 0.52f, 0.45f, 0.58f, 0.18f, 0.55f, 0.28f }, 5200.0f, 0.12f, 0.006f, 1.40f, 0.18f, 0.45f, 0.0f, 0.28f, 0.05f, F::lp12a, 0xff60a5fau },
            { "P02", "mr.cedar", "mr.cedar.porch-light.v1", "Mr Cedar", "Porch light", 1, E::acousticGuitar, R::modeledStrings, 8,
              "Electric guitar / Plucked voices", "guitar,acoustic,fingerpicked,wood,warm",
              { "Pick", "Body", "Position", "Mute", "Strum", "Fret noise", "Width", "Room" },
              { 0.48f, 0.62f, 0.34f, 0.12f, 0.25f, 0.16f, 0.48f, 0.22f }, 6800.0f, 0.14f, 0.002f, 0.85f, 0.10f, 0.28f, 0.0f, 0.22f, 0.06f, F::lp12b, 0xfff5a524u },
            { "P03", "mr.pocket", "mr.pocket.roundwound.v1", "Mr Pocket", "Roundwound", 1, E::bassGuitar, R::modeledStrings, 4,
              "Bass synth / 808 and sub", "bass,electric,finger,roundwound,pocket",
              { "Pluck", "Body", "Tone", "Mute", "Slide", "Growl", "Sub", "Drive" },
              { 0.56f, 0.64f, 0.54f, 0.15f, 0.18f, 0.28f, 0.36f, 0.18f }, 2600.0f, 0.16f, 0.003f, 0.55f, 0.32f, 0.16f, 0.0f, 0.04f, 0.18f, F::lp12a, 0xff3ddc97u },
            { "P04", "mr.silk", "mr.silk.close-quartet.v1", "Mr Silk", "Close quartet", 2, E::bowedStrings, R::multisample, 12,
              "Orchestral layers / Plucked voices", "strings,bowed,quartet,legato,warm",
              { "Bow", "Pressure", "Legato", "Vibrato", "Section", "Motion", "Width", "Hall" },
              { 0.54f, 0.48f, 0.62f, 0.35f, 0.58f, 0.30f, 0.68f, 0.36f }, 6200.0f, 0.14f, 0.140f, 0.65f, 0.84f, 0.55f, 0.0f, 0.36f, 0.04f, F::lp12a, 0xffe879f9u },
            { "P05", "mr.airwood", "mr.airwood.morning-breath.v1", "Mr Airwood", "Morning breath", 2, E::winds, R::multisample, 6,
              "Brass", "winds,flute,woodwind,breath,organic",
              { "Air", "Reed", "Tone", "Legato", "Flutter", "Vibrato", "Drift", "Room" },
              { 0.44f, 0.35f, 0.58f, 0.55f, 0.14f, 0.32f, 0.18f, 0.26f }, 5600.0f, 0.18f, 0.065f, 0.40f, 0.80f, 0.28f, 0.0f, 0.26f, 0.03f, F::lp12a, 0xff22c3eeu },
            { "P06", "mr.crown", "mr.crown.sunday-horns.v1", "Mr Crown", "Sunday horns", 2, E::brass, R::multisample, 8,
              "Orchestral layers", "brass,horns,warm,section,swell",
              { "Breath", "Attack", "Bell", "Fall", "Swell", "Section", "Width", "Hall" },
              { 0.58f, 0.42f, 0.64f, 0.18f, 0.40f, 0.62f, 0.58f, 0.32f }, 4800.0f, 0.20f, 0.045f, 0.50f, 0.82f, 0.30f, 0.0f, 0.32f, 0.12f, F::lp12b, 0xfffb923cu },
            { "P07", "mr.prism", "mr.prism.glass-horizon.v1", "Mr Prism", "Glass horizon", 2, E::wavetable, R::wavetable, 8,
              "Atmospheres / Lead synth / Pattern synth", "synth,wavetable,glass,bright,modern",
              { "Frame", "Warp", "Sync", "Motion", "Spread", "Noise", "Filter", "Echo" },
              { 0.46f, 0.32f, 0.22f, 0.42f, 0.58f, 0.10f, 0.68f, 0.28f }, 9200.0f, 0.24f, 0.015f, 0.55f, 0.70f, 0.45f, 0.28f, 0.22f, 0.08f, F::lp24a, 0xff7c5cffu },
            { "P08", "mr.lowline", "mr.lowline.long-tail.v1", "Mr Lowline", "Long tail", 1, E::sub808, R::subtractive, 2,
              "Bass synth", "808,sub,bass,trap,lowend",
              { "Punch", "Drop", "Decay", "Glide", "Sub", "Drive", "Harmonics", "Click" },
              { 0.68f, 0.54f, 0.72f, 0.22f, 0.85f, 0.30f, 0.24f, 0.26f }, 1200.0f, 0.10f, 0.001f, 1.35f, 0.18f, 0.22f, 0.0f, 0.0f, 0.30f, F::lp12b, 0xffff5a5fu },
            { "P09", "mr.live-room", "mr.live-room.brush-and-maple.v1", "Mr Live Room", "Brush and maple", 1, E::drumKit, R::percussion, 16,
              "Percussion", "drums,acoustic,kit,brush,room",
              { "Kick", "Snare", "Hats", "Toms", "Percussion", "Overhead", "Crush", "Room" },
              { 0.76f, 0.74f, 0.62f, 0.66f, 0.55f, 0.52f, 0.06f, 0.30f }, 14000.0f, 0.08f, 0.001f, 0.45f, 0.0f, 0.18f, 0.0f, 0.30f, 0.08f, F::lp12a, 0xfff5a524u },
            { "P10", "mr.vienna", "mr.vienna.hall-a.v1", "Mr Vienna", "Hall A", 1, E::concertPiano, R::multisample, 16,
              "Electric keys", "piano,grand,concert,classical,hall",
              { "Hammer", "Felt", "Lid", "Pedal", "Body", "Key noise", "Width", "Room" },
              { 0.62f, 0.18f, 0.84f, 0.55f, 0.68f, 0.12f, 0.72f, 0.40f }, 9800.0f, 0.10f, 0.004f, 1.80f, 0.22f, 0.55f, 0.0f, 0.40f, 0.04f, F::lp12a, 0xff60a5fau },
            { "P11", "mr.tines", "mr.tines.velvet-suitcase.v1", "Mr Tines", "Velvet suitcase", 1, E::electricKeys, R::fmAm, 12,
              "Organ", "keys,ep,tines,electric piano,warm",
              { "Strike", "Tine", "Bark", "Tremolo", "Pickup", "Drive", "Chorus", "Space" },
              { 0.52f, 0.58f, 0.34f, 0.36f, 0.54f, 0.16f, 0.24f, 0.24f }, 5400.0f, 0.15f, 0.003f, 1.15f, 0.24f, 0.36f, 0.10f, 0.24f, 0.16f, F::lp12b, 0xffa3e635u },
            { "P12", "mr.vowels", "mr.vowels.stacked-oohs.v1", "Mr Vowels", "Stacked oohs", 2, E::vocalEnsemble, R::multisample, 8,
              "Loop slicer / Atmospheres", "vocal,choir,oohs,formant,harmony",
              { "Vowel", "Air", "Attack", "Blend", "Vibrato", "Formant", "Width", "Hall" },
              { 0.35f, 0.40f, 0.44f, 0.62f, 0.30f, 0.50f, 0.74f, 0.42f }, 4600.0f, 0.22f, 0.110f, 0.60f, 0.86f, 0.58f, 0.08f, 0.42f, 0.04f, F::vowel, 0xffe879f9u },
            { "P13", "mr.nocturne", "mr.nocturne.low-procession.v1", "Mr Nocturne", "Low procession", 3, E::orchestralLayers, R::multisample, 10,
              "Bowed strings / Brass / Sound design", "orchestra,dark,cinematic,low,strings",
              { "Strings", "Brass", "Choir", "Impact", "Attack", "Motion", "Width", "Hall" },
              { 0.72f, 0.58f, 0.38f, 0.44f, 0.52f, 0.36f, 0.78f, 0.48f }, 3800.0f, 0.18f, 0.180f, 0.85f, 0.85f, 0.72f, 0.0f, 0.48f, 0.10f, F::lp24a, 0xff94a3b8u },
            { "P14", "mr.fingertips", "mr.fingertips.rubber-strings.v1", "Mr Fingertips", "Rubber strings", 2, E::pluckedVoices, R::modeledStrings, 10,
              "Pattern synth", "pluck,muted,rubber,short,warm",
              { "Attack", "Damping", "Position", "Body", "Detune", "Spread", "Echo", "Space" },
              { 0.42f, 0.58f, 0.36f, 0.52f, 0.16f, 0.46f, 0.26f, 0.24f }, 4200.0f, 0.16f, 0.002f, 0.42f, 0.08f, 0.18f, 0.26f, 0.24f, 0.05f, F::lp12a, 0xff3ddc97u },
            { "P15", "mr.splice", "mr.splice.basement-break.v1", "Mr Splice", "Basement break", 2, E::loopSlicer, R::percussion, 8,
              "Drum kit / Percussion", "slicer,break,drums,chop,groove",
              { "Start", "End", "Pitch", "Gate", "Swing", "Reverse", "Crush", "Space" },
              { 0.0f, 1.0f, 0.50f, 0.78f, 0.18f, 0.0f, 0.16f, 0.18f }, 12000.0f, 0.10f, 0.001f, 0.35f, 0.0f, 0.10f, 0.0f, 0.18f, 0.16f, F::lp12b, 0xfffb923cu },
            { "P16", "mr.pixel", "mr.pixel.square-adventure.v1", "Mr Pixel", "Square adventure", 2, E::chipSynth, R::subtractive, 4,
              "Pattern synth / Lead synth", "chip,8bit,retro,square,arcade",
              { "Duty", "Steps", "Pitch", "Gate", "Noise", "Crush", "Filter", "Echo" },
              { 0.50f, 0.35f, 0.50f, 0.70f, 0.14f, 0.32f, 0.78f, 0.22f }, 11000.0f, 0.12f, 0.001f, 0.22f, 0.65f, 0.08f, 0.22f, 0.10f, 0.12f, F::lp12a, 0xff22c3eeu },
            { "P17", "mr.voltage", "mr.voltage.warm-saw.v1", "Mr Voltage", "Warm saw", 2, E::leadSynth, R::subtractive, 6,
              "Electric keys / Bass synth / Atmospheres", "analog,lead,saw,warm,synth",
              { "Shape", "Cutoff", "Resonance", "Glide", "Unison", "Drift", "Drive", "Delay" },
              { 0.65f, 0.62f, 0.28f, 0.16f, 0.42f, 0.22f, 0.24f, 0.22f }, 5400.0f, 0.28f, 0.008f, 0.42f, 0.72f, 0.26f, 0.22f, 0.16f, 0.24f, F::lp24a, 0xffff5a5fu },
            { "P18", "mr.colossus", "mr.colossus.twin-pulse.v1", "Mr Colossus", "Twin pulse", 3, E::bassSynth, R::fmAm, 4,
              "Lead synth / Wavetable", "bass,synth,heavy,fm,monster",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.38f, 0.64f, 0.48f, 0.30f, 0.66f, 0.18f, 0.44f, 0.54f }, 2800.0f, 0.32f, 0.004f, 0.45f, 0.75f, 0.18f, 0.0f, 0.08f, 0.44f, F::lp24b, 0xffff5a5fu },
            { "P19", "mr.patina", "mr.patina.worn-ensemble.v1", "Mr Patina", "Worn ensemble", 2, E::electricKeys, R::fmAm, 12,
              "Lead synth / Atmospheres", "vintage,keys,warm,lofi,retro",
              { "Strike", "Tine", "Bark", "Tremolo", "Pickup", "Drive", "Chorus", "Space" },
              { 0.42f, 0.46f, 0.28f, 0.44f, 0.58f, 0.22f, 0.40f, 0.30f }, 4200.0f, 0.16f, 0.010f, 1.00f, 0.32f, 0.42f, 0.14f, 0.30f, 0.22f, F::lp12b, 0xfff5a524u },
            { "P20", "mr.neon-mile", "mr.neon-mile.after-hours.v1", "Mr Neon Mile", "After hours", 3, E::atmospheres, R::wavetable, 8,
              "Lead synth / Pattern synth / Bass synth", "pad,retrowave,wavetable,wide,synthwave",
              { "Bloom", "Position", "Motion", "Texture", "Drift", "Width", "Shimmer", "Air" },
              { 0.58f, 0.44f, 0.52f, 0.38f, 0.34f, 0.76f, 0.42f, 0.48f }, 6800.0f, 0.18f, 0.320f, 0.90f, 0.82f, 1.15f, 0.22f, 0.42f, 0.08f, F::lp12a, 0xff7c5cffu },
            { "P21", "mr.cassette", "mr.cassette.dust-and-rain.v1", "Mr Cassette", "Dust and rain", 2, E::electricKeys, R::fmAm, 12,
              "Drum kit / Atmospheres", "lofi,chill,tape,keys,warm",
              { "Strike", "Tine", "Bark", "Tremolo", "Pickup", "Drive", "Chorus", "Space" },
              { 0.34f, 0.42f, 0.20f, 0.48f, 0.46f, 0.26f, 0.38f, 0.34f }, 3400.0f, 0.14f, 0.012f, 0.95f, 0.28f, 0.40f, 0.18f, 0.34f, 0.26f, F::lp12b, 0xfffb923cu },
            { "P22", "mr.daylight", "mr.daylight.soft-tape.v1", "Mr Daylight", "Soft tape", 2, E::concertPiano, R::multisample, 16,
              "Electric keys / Atmospheres", "lofi,piano,soft,tape,chill",
              { "Hammer", "Felt", "Lid", "Pedal", "Body", "Key noise", "Width", "Room" },
              { 0.32f, 0.78f, 0.42f, 0.52f, 0.54f, 0.24f, 0.50f, 0.32f }, 4000.0f, 0.12f, 0.008f, 1.25f, 0.16f, 0.42f, 0.12f, 0.32f, 0.14f, F::lp12b, 0xff60a5fau },
            { "P23", "mr.velour", "mr.velour.gold-room.v1", "Mr Velour", "Gold room", 3, E::orchestralLayers, R::multisample, 10,
              "Loop slicer / Brass / Electric keys", "soul,cinematic,strings,warm,vintage",
              { "Strings", "Brass", "Choir", "Impact", "Attack", "Motion", "Width", "Hall" },
              { 0.68f, 0.48f, 0.52f, 0.28f, 0.38f, 0.42f, 0.66f, 0.38f }, 5200.0f, 0.16f, 0.120f, 0.75f, 0.84f, 0.52f, 0.10f, 0.38f, 0.12f, F::lp12b, 0xfff5a524u },
            { "P24", "mr.chroma", "mr.chroma.gospel-glow.v1", "Mr Chroma", "Gospel glow", 3, E::organ, R::subtractive, 16,
              "Electric keys / Lead synth / Atmospheres", "organ,gospel,drawbar,rotary,warm",
              { "16 ft", "8 ft", "4 ft", "2 ft", "Click", "Leakage", "Rotary", "Drive" },
              { 0.82f, 0.86f, 0.54f, 0.32f, 0.36f, 0.18f, 0.56f, 0.24f }, 7600.0f, 0.10f, 0.004f, 0.12f, 0.96f, 0.09f, 0.0f, 0.22f, 0.24f, F::lp12b, 0xffe879f9u },
            { "P25", "mr.crates", "mr.crates.side-street.v1", "Mr Crates", "Side street", 3, E::loopSlicer, R::percussion, 8,
              "Drum kit / Bass guitar / Electric keys", "hiphop,beats,slicer,crates,dusty",
              { "Start", "End", "Pitch", "Gate", "Swing", "Reverse", "Crush", "Space" },
              { 0.05f, 0.92f, 0.46f, 0.72f, 0.28f, 0.0f, 0.24f, 0.20f }, 9600.0f, 0.12f, 0.001f, 0.32f, 0.0f, 0.12f, 0.0f, 0.20f, 0.22f, F::lp12b, 0xfffb923cu },
            { "P26", "mr.backbeat", "mr.backbeat.loose-pocket.v1", "Mr Backbeat", "Loose pocket", 3, E::drumKit, R::percussion, 16,
              "Concert piano / Loop slicer / 808 and sub", "hiphop,drums,kit,punchy,boom",
              { "Kick", "Snare", "Hats", "Toms", "Percussion", "Overhead", "Crush", "Room" },
              { 0.84f, 0.78f, 0.58f, 0.60f, 0.50f, 0.42f, 0.18f, 0.24f }, 11500.0f, 0.10f, 0.001f, 0.40f, 0.0f, 0.16f, 0.0f, 0.24f, 0.22f, F::lp12b, 0xfff5a524u },
            { "P27", "mr.orbit", "mr.orbit.distant-choir.v1", "Mr Orbit", "Distant choir", 3, E::atmospheres, R::wavetable, 8,
              "808 and sub / Vocal ensemble / Electric keys", "pad,space,choir,dreamy,ambient",
              { "Bloom", "Position", "Motion", "Texture", "Drift", "Width", "Shimmer", "Air" },
              { 0.64f, 0.52f, 0.46f, 0.44f, 0.38f, 0.82f, 0.56f, 0.52f }, 6200.0f, 0.16f, 0.420f, 1.00f, 0.84f, 1.35f, 0.26f, 0.52f, 0.04f, F::lp12a, 0xff7c5cffu },
            { "P28", "mr.amethyst", "mr.amethyst.electric-velvet.v1", "Mr Amethyst", "Electric velvet", 3, E::electricKeys, R::fmAm, 12,
              "Lead synth / Drum kit / Bass guitar", "rnb,keys,velvet,fm,smooth",
              { "Strike", "Tine", "Bark", "Tremolo", "Pickup", "Drive", "Chorus", "Space" },
              { 0.46f, 0.62f, 0.26f, 0.42f, 0.52f, 0.14f, 0.44f, 0.32f }, 5800.0f, 0.16f, 0.006f, 1.10f, 0.30f, 0.44f, 0.16f, 0.32f, 0.14f, F::lp12a, 0xffe879f9u },
            { "P29", "mr.fracture", "mr.fracture.cracked-signal.v1", "Mr Fracture", "Cracked signal", 3, E::bassSynth, R::fmAm, 4,
              "808 and sub / Pattern synth / Mallets and bells", "bass,dark,industrial,fm,grit",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.52f, 0.72f, 0.58f, 0.42f, 0.62f, 0.16f, 0.56f, 0.48f }, 2400.0f, 0.38f, 0.002f, 0.38f, 0.72f, 0.15f, 0.08f, 0.12f, 0.56f, F::lp24b, 0xffff5a5fu },
            { "P30", "mr.concrete", "mr.concrete.clipped-octave.v1", "Mr Concrete", "Clipped octave", 2, E::sub808, R::subtractive, 2,
              "Percussion / Bass synth", "808,hard,distorted,clipped,bass",
              { "Punch", "Drop", "Decay", "Glide", "Sub", "Drive", "Harmonics", "Click" },
              { 0.78f, 0.62f, 0.66f, 0.26f, 0.80f, 0.62f, 0.48f, 0.40f }, 1800.0f, 0.18f, 0.001f, 1.05f, 0.20f, 0.18f, 0.0f, 0.0f, 0.62f, F::lp24b, 0xffff5a5fu },
            { "P31", "mr.night-run", "mr.night-run.iron-bell.v1", "Mr Night Run", "Iron bell", 3, E::malletsBells, R::fmAm, 10,
              "Drum kit / 808 and sub", "phonk,bell,cowbell,metallic,fm",
              { "Strike", "Material", "Ratio", "Ring", "Decay", "Detune", "Pan", "Room" },
              { 0.74f, 0.68f, 0.56f, 0.62f, 0.46f, 0.20f, 0.50f, 0.26f }, 7400.0f, 0.22f, 0.001f, 0.65f, 0.05f, 0.24f, 0.14f, 0.26f, 0.28f, F::bp12b, 0xff94a3b8u },
            { "P32", "mr.overtake", "mr.overtake.rolling-engine.v1", "Mr Overtake", "Rolling engine", 3, E::bassSynth, R::fmAm, 4,
              "Drum kit / Lead synth", "dnb,reese,bass,fm,rolling",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.44f, 0.68f, 0.62f, 0.54f, 0.74f, 0.28f, 0.48f, 0.58f }, 3200.0f, 0.36f, 0.005f, 0.40f, 0.84f, 0.18f, 0.0f, 0.10f, 0.48f, F::lp24b, 0xff22c3eeu },
            { "P33", "mr.current", "mr.current.blue-water.v1", "Mr Current", "Blue water", 3, E::atmospheres, R::wavetable, 8,
              "Loop slicer / Bass guitar / Electric keys", "dnb,liquid,pad,smooth,water",
              { "Bloom", "Position", "Motion", "Texture", "Drift", "Width", "Shimmer", "Air" },
              { 0.54f, 0.48f, 0.58f, 0.34f, 0.28f, 0.74f, 0.48f, 0.56f }, 7200.0f, 0.16f, 0.260f, 0.85f, 0.80f, 1.05f, 0.28f, 0.44f, 0.04f, F::lp12a, 0xff22c3eeu },
            { "P34", "mr.polar", "mr.polar.north-light.v1", "Mr Polar", "North light", 3, E::soundDesign, R::wavetable, 6,
              "Orchestral layers / Atmospheres", "cinematic,sounddesign,ambient,ice,pad",
              { "Source", "Pitch", "Drift", "Density", "Scatter", "Reverse", "Width", "Space" },
              { 0.46f, 0.50f, 0.42f, 0.54f, 0.38f, 0.24f, 0.84f, 0.54f }, 8400.0f, 0.18f, 0.450f, 1.20f, 0.76f, 1.50f, 0.32f, 0.54f, 0.04f, F::highShelf, 0xff60a5fau },
            { "P35", "mr.summit", "mr.summit.open-air.v1", "Mr Summit", "Open air", 3, E::leadSynth, R::subtractive, 6,
              "Pattern synth / Atmospheres", "edm,lead,supersaw,uplifting,bright",
              { "Shape", "Cutoff", "Resonance", "Glide", "Unison", "Drift", "Drive", "Delay" },
              { 0.78f, 0.76f, 0.22f, 0.18f, 0.72f, 0.28f, 0.26f, 0.30f }, 9600.0f, 0.22f, 0.006f, 0.38f, 0.82f, 0.32f, 0.30f, 0.28f, 0.26f, F::lp12a, 0xffa3e635u },
            { "P36", "mr.halo", "mr.halo.glass-cascade.v1", "Mr Halo", "Glass cascade", 3, E::patternSynth, R::subtractive, 6,
              "Lead synth / Atmospheres", "trance,arp,pattern,bright,cascade",
              { "Rate", "Gate", "Swing", "Octaves", "Accent", "Chance", "Filter", "Echo" },
              { 0.50f, 0.68f, 0.08f, 0.50f, 0.44f, 0.12f, 0.72f, 0.34f }, 8400.0f, 0.26f, 0.004f, 0.30f, 0.58f, 0.22f, 0.34f, 0.26f, 0.12f, F::lp24a, 0xff7c5cffu },
            { "P37", "mr.fragments", "mr.fragments.shattered-tape.v1", "Mr Fragments", "Shattered tape", 3, E::soundDesign, R::wavetable, 6,
              "Bass synth / Wavetable / Loop slicer", "glitch,fx,sounddesign,granular,texture",
              { "Source", "Pitch", "Drift", "Density", "Scatter", "Reverse", "Width", "Space" },
              { 0.62f, 0.52f, 0.56f, 0.64f, 0.62f, 0.42f, 0.72f, 0.36f }, 9200.0f, 0.28f, 0.012f, 0.45f, 0.45f, 0.40f, 0.34f, 0.36f, 0.22f, F::combPos, 0xffff5a5fu },
            { "P38", "mr.tunnel", "mr.tunnel.steel-acid.v1", "Mr Tunnel", "Steel acid", 3, E::patternSynth, R::subtractive, 6,
              "Drum kit / Bass synth", "techno,acid,303,pattern,resonant",
              { "Rate", "Gate", "Swing", "Octaves", "Accent", "Chance", "Filter", "Echo" },
              { 0.50f, 0.56f, 0.14f, 0.25f, 0.68f, 0.08f, 0.48f, 0.26f }, 2600.0f, 0.64f, 0.002f, 0.26f, 0.36f, 0.12f, 0.26f, 0.16f, 0.38f, F::lp24b, 0xff94a3b8u },
            { "P39", "mr.strobe", "mr.strobe.warehouse-gate.v1", "Mr Strobe", "Warehouse gate", 3, E::patternSynth, R::subtractive, 6,
              "Lead synth / Bass synth", "rave,gate,stab,pattern,energetic",
              { "Rate", "Gate", "Swing", "Octaves", "Accent", "Chance", "Filter", "Echo" },
              { 0.55f, 0.48f, 0.10f, 0.50f, 0.62f, 0.10f, 0.68f, 0.28f }, 6800.0f, 0.30f, 0.003f, 0.24f, 0.62f, 0.14f, 0.28f, 0.22f, 0.34f, F::lp24a, 0xfffb923cu },
            { "P40", "mr.candy", "mr.candy.bubble-lead.v1", "Mr Candy", "Bubble lead", 3, E::wavetable, R::wavetable, 8,
              "Lead synth / Chip synth", "hyperpop,bright,lead,wavetable,gloss",
              { "Frame", "Warp", "Sync", "Motion", "Spread", "Noise", "Filter", "Echo" },
              { 0.68f, 0.56f, 0.44f, 0.48f, 0.54f, 0.12f, 0.80f, 0.26f }, 11200.0f, 0.26f, 0.004f, 0.32f, 0.72f, 0.20f, 0.26f, 0.18f, 0.18f, F::lp12a, 0xffe879f9u },
            { "P41", "mr.tide", "mr.tide.waterline.v1", "Mr Tide", "Waterline", 3, E::atmospheres, R::wavetable, 8,
              "Sound design / Wavetable", "ambient,pad,ocean,evolving,deep",
              { "Bloom", "Position", "Motion", "Texture", "Drift", "Width", "Shimmer", "Air" },
              { 0.66f, 0.40f, 0.62f, 0.46f, 0.44f, 0.80f, 0.50f, 0.54f }, 5800.0f, 0.16f, 0.380f, 1.10f, 0.84f, 1.40f, 0.30f, 0.50f, 0.04f, F::phaserA, 0xff22c3eeu },
            { "P42", "mr.particle", "mr.particle.split-atom.v1", "Mr Particle", "Split atom", 3, E::wavetable, R::wavetable, 8,
              "Mallets and bells / Sound design", "wavetable,sci-fi,crystalline,metallic,modern",
              { "Frame", "Warp", "Sync", "Motion", "Spread", "Noise", "Filter", "Echo" },
              { 0.58f, 0.48f, 0.52f, 0.54f, 0.64f, 0.18f, 0.74f, 0.32f }, 9800.0f, 0.28f, 0.006f, 0.48f, 0.62f, 0.42f, 0.32f, 0.30f, 0.14f, F::phaserB, 0xff7c5cffu },
            { "P43", "mr.lab", "mr.lab.dual-orbit.v1", "Mr Lab", "Dual orbit", 3, E::leadSynth, R::subtractive, 6,
              "Bass synth / Wavetable", "synth,precision,lead,dual,clean",
              { "Shape", "Cutoff", "Resonance", "Glide", "Unison", "Drift", "Drive", "Delay" },
              { 0.54f, 0.68f, 0.32f, 0.14f, 0.48f, 0.16f, 0.18f, 0.24f }, 7400.0f, 0.32f, 0.006f, 0.36f, 0.74f, 0.24f, 0.24f, 0.18f, 0.18f, F::lp24a, 0xff60a5fau },
            { "P44", "mr.canopy", "mr.canopy.living-glass.v1", "Mr Canopy", "Living glass", 3, E::soundDesign, R::wavetable, 6,
              "Atmospheres / Plucked voices", "sounddesign,organic,glass,ambient,forest",
              { "Source", "Pitch", "Drift", "Density", "Scatter", "Reverse", "Width", "Space" },
              { 0.52f, 0.50f, 0.36f, 0.48f, 0.42f, 0.18f, 0.78f, 0.48f }, 7800.0f, 0.16f, 0.240f, 0.90f, 0.74f, 1.15f, 0.28f, 0.48f, 0.04f, F::lp12a, 0xff3ddc97u },
            { "P45", "mr.meridian", "mr.meridian.evening-lift.v1", "Mr Meridian", "Evening lift", 3, E::patternSynth, R::subtractive, 6,
              "Lead synth / Atmospheres", "arp,progressive,lift,melodic,pattern",
              { "Rate", "Gate", "Swing", "Octaves", "Accent", "Chance", "Filter", "Echo" },
              { 0.50f, 0.64f, 0.12f, 0.50f, 0.48f, 0.08f, 0.66f, 0.32f }, 6600.0f, 0.24f, 0.005f, 0.34f, 0.60f, 0.26f, 0.32f, 0.28f, 0.14f, F::lp12a, 0xfff5a524u },
            { "P46", "mr.upright", "mr.upright.living-room.v1", "Mr Upright", "Living room", 1, E::concertPiano, R::multisample, 16,
              "Electric keys", "piano,upright,intimate,wood,songwriting",
              { "Hammer", "Felt", "Lid", "Pedal", "Body", "Key noise", "Width", "Room" },
              { 0.48f, 0.46f, 0.58f, 0.40f, 0.64f, 0.22f, 0.46f, 0.24f }, 5800.0f, 0.12f, 0.005f, 1.20f, 0.18f, 0.38f, 0.0f, 0.24f, 0.06f, F::lp12b, 0xfff5a524u },
            { "P47", "mr.six-wire", "mr.six-wire.clean-neck.v1", "Mr Six Wire", "Clean neck", 1, E::electricGuitar, R::modeledStrings, 8,
              "Acoustic guitar", "guitar,electric,clean,neck,chorus",
              { "Pickup", "Pick", "Tone", "Mute", "Drive", "Cabinet", "Chorus", "Delay" },
              { 0.28f, 0.46f, 0.64f, 0.10f, 0.16f, 0.52f, 0.28f, 0.20f }, 6200.0f, 0.16f, 0.002f, 0.90f, 0.18f, 0.28f, 0.20f, 0.18f, 0.16f, F::lp12b, 0xff60a5fau },
            { "P48", "mr.fingerstyle", "mr.fingerstyle.muted-pocket.v1", "Mr Fingerstyle", "Muted pocket", 1, E::bassGuitar, R::modeledStrings, 4,
              "Plucked voices", "bass,fingerstyle,muted,warm,vintage",
              { "Pluck", "Body", "Tone", "Mute", "Slide", "Growl", "Sub", "Drive" },
              { 0.46f, 0.72f, 0.42f, 0.38f, 0.20f, 0.18f, 0.44f, 0.12f }, 2100.0f, 0.14f, 0.003f, 0.46f, 0.24f, 0.14f, 0.0f, 0.04f, 0.12f, F::lp12b, 0xff3ddc97u },
            { "P49", "mr.rosin", "mr.rosin.vibrato-bloom.v1", "Mr Rosin", "Vibrato bloom", 2, E::bowedStrings, R::multisample, 12,
              "Plucked voices / Orchestral layers", "strings,violin,cello,vibrato,expressive",
              { "Bow", "Pressure", "Legato", "Vibrato", "Section", "Motion", "Width", "Hall" },
              { 0.60f, 0.56f, 0.66f, 0.48f, 0.50f, 0.38f, 0.64f, 0.38f }, 6800.0f, 0.16f, 0.120f, 0.60f, 0.86f, 0.52f, 0.0f, 0.38f, 0.04f, F::lp12a, 0xffe879f9u },
            { "P50", "mr.reed", "mr.reed.soft-tenor.v1", "Mr Reed", "Soft tenor", 2, E::winds, R::multisample, 6,
              "Brass", "winds,sax,reed,tenor,warm",
              { "Air", "Reed", "Tone", "Legato", "Flutter", "Vibrato", "Drift", "Room" },
              { 0.42f, 0.58f, 0.54f, 0.58f, 0.18f, 0.38f, 0.22f, 0.28f }, 4800.0f, 0.20f, 0.055f, 0.45f, 0.82f, 0.26f, 0.0f, 0.28f, 0.10f, F::lp12b, 0xfffb923cu },
            { "P51", "mr.songbook", "mr.songbook.program-001.v1", "Mr Songbook", "Program 001", 1, E::concertPiano, R::multisample, 16,
              "all", "songbook,piano,general,stage,clear",
              { "Hammer", "Felt", "Lid", "Pedal", "Body", "Key noise", "Width", "Room" },
              { 0.56f, 0.26f, 0.74f, 0.46f, 0.60f, 0.10f, 0.60f, 0.26f }, 8400.0f, 0.10f, 0.004f, 1.50f, 0.20f, 0.42f, 0.0f, 0.26f, 0.04f, F::lp12a, 0xff60a5fau },
            { "P52", "mr.skyline", "mr.skyline.city-glass.v1", "Mr Skyline", "City glass", 3, E::atmospheres, R::wavetable, 8,
              "Wavetable / Lead synth", "pad,city,glass,wide,shimmer",
              { "Bloom", "Position", "Motion", "Texture", "Drift", "Width", "Shimmer", "Air" },
              { 0.60f, 0.56f, 0.50f, 0.42f, 0.30f, 0.80f, 0.58f, 0.60f }, 8200.0f, 0.16f, 0.300f, 0.95f, 0.82f, 1.20f, 0.28f, 0.48f, 0.04f, F::highShelf, 0xff22c3eeu },
            { "P53", "mr.hitbox", "mr.hitbox.paper-snare.v1", "Mr Hitbox", "Paper snare", 1, E::percussion, R::percussion, 6,
              "Drum kit", "percussion,snare,tight,hit,foley",
              { "Impact", "Tune", "Decay", "Noise", "Body", "Snap", "Drive", "Room" },
              { 0.72f, 0.52f, 0.38f, 0.58f, 0.54f, 0.68f, 0.18f, 0.22f }, 12000.0f, 0.12f, 0.001f, 0.28f, 0.0f, 0.12f, 0.0f, 0.22f, 0.18f, F::lp12a, 0xfff5a524u },
            { "P54", "mr.circuit", "mr.circuit.phase-drift.v1", "Mr Circuit", "Phase drift", 3, E::wavetable, R::wavetable, 8,
              "Pattern synth / Sound design", "electronica,wavetable,phase,modular,tech",
              { "Frame", "Warp", "Sync", "Motion", "Spread", "Noise", "Filter", "Echo" },
              { 0.54f, 0.44f, 0.38f, 0.60f, 0.58f, 0.16f, 0.68f, 0.30f }, 8600.0f, 0.26f, 0.008f, 0.42f, 0.68f, 0.34f, 0.30f, 0.24f, 0.16f, F::phaserC, 0xff7c5cffu },
            { "P55", "mr.pendulum", "mr.pendulum.offbeat-glow.v1", "Mr Pendulum", "Offbeat glow", 3, E::patternSynth, R::subtractive, 6,
              "Atmospheres / Bass synth", "melodic techno,arp,offbeat,pulse,dark",
              { "Rate", "Gate", "Swing", "Octaves", "Accent", "Chance", "Filter", "Echo" },
              { 0.50f, 0.58f, 0.18f, 0.50f, 0.56f, 0.10f, 0.56f, 0.32f }, 4800.0f, 0.34f, 0.004f, 0.28f, 0.50f, 0.20f, 0.32f, 0.24f, 0.20f, F::lp24a, 0xff94a3b8u },
            { "P56", "mr.droplet", "mr.droplet.short-glass.v1", "Mr Droplet", "Short glass", 2, E::pluckedVoices, R::modeledStrings, 10,
              "Lead synth", "pluck,glass,short,bright,bell",
              { "Attack", "Damping", "Position", "Body", "Detune", "Spread", "Echo", "Space" },
              { 0.62f, 0.36f, 0.24f, 0.42f, 0.22f, 0.56f, 0.34f, 0.32f }, 8800.0f, 0.16f, 0.001f, 0.36f, 0.06f, 0.22f, 0.34f, 0.32f, 0.04f, F::lp12a, 0xff22c3eeu },
            { "P57", "mr.subnote", "mr.subnote.clean-fundamental.v1", "Mr Subnote", "Clean fundamental", 1, E::sub808, R::subtractive, 2,
              "Bass synth", "sub,808,clean,sine,pure",
              { "Punch", "Drop", "Decay", "Glide", "Sub", "Drive", "Harmonics", "Click" },
              { 0.42f, 0.30f, 0.80f, 0.20f, 0.94f, 0.08f, 0.10f, 0.10f }, 900.0f, 0.08f, 0.002f, 1.50f, 0.45f, 0.26f, 0.0f, 0.0f, 0.08f, F::lp12a, 0xff3ddc97u },
            { "P58", "mr.undertow", "mr.undertow.sub-motion.v1", "Mr Undertow", "Sub motion", 3, E::bassSynth, R::fmAm, 4,
              "Bass guitar / 808 and sub", "bass,fm,wobble,deep,sub",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.36f, 0.58f, 0.46f, 0.48f, 0.78f, 0.24f, 0.36f, 0.50f }, 2200.0f, 0.34f, 0.005f, 0.48f, 0.80f, 0.20f, 0.0f, 0.08f, 0.36f, F::lp24a, 0xff22c3eeu },
            { "P59", "mr.atlas", "mr.atlas.shift-register.v1", "Mr Atlas", "Shift register", 3, E::wavetable, R::wavetable, 8,
              "Lead synth / Atmospheres / Pattern synth", "wavetable,digital,compendium,versatile,synth",
              { "Frame", "Warp", "Sync", "Motion", "Spread", "Noise", "Filter", "Echo" },
              { 0.50f, 0.40f, 0.34f, 0.46f, 0.56f, 0.12f, 0.72f, 0.24f }, 8800.0f, 0.22f, 0.008f, 0.46f, 0.72f, 0.32f, 0.24f, 0.22f, 0.12f, F::lp12a, 0xff7c5cffu },
            { "P60", "mr.vhs", "mr.vhs.arcade-dusk.v1", "Mr VHS", "Arcade dusk", 3, E::leadSynth, R::subtractive, 6,
              "Atmospheres / Pattern synth", "synthwave,retro,80s,brass,lead",
              { "Shape", "Cutoff", "Resonance", "Glide", "Unison", "Drift", "Drive", "Delay" },
              { 0.62f, 0.58f, 0.26f, 0.20f, 0.54f, 0.38f, 0.26f, 0.30f }, 5200.0f, 0.26f, 0.014f, 0.46f, 0.74f, 0.34f, 0.30f, 0.28f, 0.26f, F::lp12b, 0xffe879f9u },
            { "P61", "mr.mutant", "mr.mutant.pattern-bite.v1", "Mr Mutant", "Pattern bite", 3, E::bassSynth, R::fmAm, 4,
              "Pattern synth / Wavetable", "dubstep,growl,bass,fm,aggressive",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.58f, 0.78f, 0.66f, 0.58f, 0.64f, 0.20f, 0.58f, 0.60f }, 3600.0f, 0.42f, 0.003f, 0.38f, 0.78f, 0.16f, 0.06f, 0.10f, 0.58f, F::vowel, 0xffff5a5fu },
            { "P62", "mr.twin-stars", "mr.twin-stars.distant-voices.v1", "Mr Twin Stars", "Distant voices", 3, E::atmospheres, R::wavetable, 8,
              "Electric keys / Lead synth", "pad,lush,dreamy,wide,celestial",
              { "Bloom", "Position", "Motion", "Texture", "Drift", "Width", "Shimmer", "Air" },
              { 0.62f, 0.50f, 0.54f, 0.40f, 0.36f, 0.84f, 0.62f, 0.58f }, 7400.0f, 0.14f, 0.360f, 1.00f, 0.84f, 1.30f, 0.28f, 0.52f, 0.04f, F::lp12a, 0xff60a5fau },
            { "P63", "mr.foundation", "mr.foundation.low-pressure.v1", "Mr Foundation", "Low pressure", 3, E::bassSynth, R::fmAm, 4,
              "808 and sub / Pattern synth", "bass,club,pressure,sub,punchy",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.32f, 0.54f, 0.40f, 0.32f, 0.84f, 0.18f, 0.42f, 0.46f }, 1900.0f, 0.28f, 0.002f, 0.42f, 0.76f, 0.16f, 0.0f, 0.06f, 0.42f, F::lp24b, 0xff3ddc97u },
            { "P64", "mr.spring", "mr.spring.elastic-jump.v1", "Mr Spring", "Elastic jump", 3, E::bassSynth, R::fmAm, 4,
              "Drum kit / Lead synth", "dnb,jumpup,bass,elastic,fm",
              { "Ratio", "Depth", "Formant", "Rate", "Sub", "Glide", "Drive", "Filter" },
              { 0.64f, 0.74f, 0.70f, 0.62f, 0.60f, 0.32f, 0.50f, 0.64f }, 3800.0f, 0.44f, 0.002f, 0.32f, 0.70f, 0.14f, 0.08f, 0.08f, 0.50f, F::bp12b, 0xffa3e635u },
            { "P65", "mr.shadow", "mr.shadow.quiet-corridor.v1", "Mr Shadow", "Quiet corridor", 3, E::soundDesign, R::wavetable, 6,
              "Atmospheres / Pattern synth", "dark,ambient,drone,sounddesign,cinematic",
              { "Source", "Pitch", "Drift", "Density", "Scatter", "Reverse", "Width", "Space" },
              { 0.40f, 0.44f, 0.48f, 0.52f, 0.44f, 0.32f, 0.80f, 0.58f }, 3600.0f, 0.22f, 0.520f, 1.30f, 0.82f, 1.60f, 0.30f, 0.58f, 0.10f, F::combNeg, 0xff94a3b8u }
        };
        return list;
    }

    const LeadDefinition* findLeadByFamily (std::string_view familyId) noexcept
    {
        for (const auto& d : leads())
            if (familyId == d.familyId)
                return &d;
        return nullptr;
    }

    const LeadDefinition* findLeadByLedger (std::string_view ledgerId) noexcept
    {
        for (const auto& d : leads())
            if (ledgerId == d.ledgerId)
                return &d;
        return nullptr;
    }

    const LeadDefinition* findLeadByPatch (std::string_view patchId) noexcept
    {
        for (const auto& d : leads())
            if (patchId == d.patchId)
                return &d;
        // Also match family prefix "mr.<name>."
        for (const auto& d : leads())
        {
            const std::string_view fid (d.familyId);
            if (patchId.size() > fid.size() && patchId.substr (0, fid.size()) == fid && patchId[fid.size()] == '.')
                return &d;
        }
        return nullptr;
    }

    const std::array<int, 13>& gsKitPrograms() noexcept
    {
        static constexpr std::array<int, 13> progs { 0, 1, 2, 8, 16, 24, 25, 26, 32, 40, 48, 56, 127 };
        return progs;
    }

    const char* drumShortcutName (int midiNote) noexcept
    {
        if (midiNote < 35 || midiNote > 81)
            return "";
        return drumNames[midiNote - 35];
    }

    const std::vector<InventoryRow>& inventory()
    {
        static const std::vector<InventoryRow> rows = []
        {
            std::vector<InventoryRow> out;
            out.reserve (258);

            // 5 Branded existing families (N01..N05)
            out.push_back ({ "N01", LedgerScope::existingBranded, 0, "Mr Poly",      "Keys",                 "legacy:poly",      EditorFamily::leadSynth,      RendererKind::legacySynth,   -1, -1, -1, 16 });
            out.push_back ({ "N02", LedgerScope::existingBranded, 0, "Mr Pluck",     "Acoustic Steel",       "legacy:pluck",     EditorFamily::acousticGuitar, RendererKind::modeledStrings,-1, -1, -1, 8 });
            out.push_back ({ "N03", LedgerScope::existingBranded, 0, "Mr Drums",     "Six voices",           "legacy:drums",     EditorFamily::drumKit,        RendererKind::legacyDrums,   -1, -1, -1, 6 });
            out.push_back ({ "N04", LedgerScope::existingBranded, 0, "Mr SoundBank", "Acoustic Grand Piano", "legacy:soundbank", EditorFamily::concertPiano,   RendererKind::soundFont,      0,  0, -1, 16 });
            out.push_back ({ "N05", LedgerScope::existingBranded, 0, "Mr Sampler",   "Multi-zone sampler",   "legacy:sampler",   EditorFamily::loopSlicer,     RendererKind::legacySampler, -1, -1, -1, 16 });

            // 65 Original leads (P01..P65)
            for (const auto& d : leads())
            {
                out.push_back ({ d.ledgerId, LedgerScope::originalLead, d.phase, d.displayName, d.exampleName,
                                 d.familyId, d.editor, d.renderer, -1, -1, -1, d.ecoVoices });
            }

            // 128 GM programs (G001..G128): Bank 0, program 0..127 using exact GeneralMidi.cpp names.
            for (int p = 0; p < 128; ++p)
            {
                char idBuf[8];
                std::snprintf (idBuf, sizeof (idBuf), "G%03d", p + 1);
                const std::string gmName = gm::soundName (0, p);
                out.push_back ({ idBuf, LedgerScope::gmProgram, 1, "Mr SoundBank", gmName,
                                 "gm:0:" + std::to_string (p), editorForGmProgram (p), RendererKind::soundFont,
                                 0, p, -1, 16 });
            }

            // 47 Percussion shortcuts (D35..D81): Bank 128, MIDI note 35..81 (Standard kit default 0).
            for (int note = 35; note <= 81; ++note)
            {
                out.push_back ({ "D" + std::to_string (note), LedgerScope::drumShortcut, 1, "Mr SoundBank",
                                 drumShortcutName (note), "gm:128:0#" + std::to_string (note),
                                 EditorFamily::percussion, RendererKind::soundFont, 128, 0, note, 6 });
            }

            // 13 Sparse GS kit programs (K000..K127): Bank 128, actual GS program numbers.
            for (const auto& kit : gsKitSpecs)
            {
                out.push_back ({ kit.ledgerId, LedgerScope::gsKit, 1, "Mr SoundBank", kit.name,
                                 "gm:128:" + std::to_string (kit.program), EditorFamily::drumKit,
                                 RendererKind::soundFont, 128, kit.program, -1, 16 });
            }
            return out;
        }();
        return rows;
    }

    InventoryCounts inventoryCounts() noexcept
    {
        InventoryCounts c;
        for (const auto& r : inventory())
        {
            ++c.total;
            switch (r.scope)
            {
                case LedgerScope::existingBranded: ++c.existingBranded; break;
                case LedgerScope::originalLead:
                    ++c.originalLeads;
                    if (r.phase == 1)      ++c.phase1Leads;
                    else if (r.phase == 2) ++c.phase2Leads;
                    else if (r.phase == 3) ++c.phase3Leads;
                    break;
                case LedgerScope::gmProgram:       ++c.gmPrograms; break;
                case LedgerScope::drumShortcut:    ++c.drumShortcuts; break;
                case LedgerScope::gsKit:           ++c.gsKits; break;
            }
        }
        return c;
    }

    ValidationResult validateRegistry()
    {
        ValidationResult res;
        const auto c = inventoryCounts();
        if (c.total != 258)          res.errors.push_back ("Inventory total expected 258, got " + std::to_string (c.total));
        if (c.existingBranded != 5)  res.errors.push_back ("Existing branded count expected 5, got " + std::to_string (c.existingBranded));
        if (c.originalLeads != 65)   res.errors.push_back ("Original leads expected 65, got " + std::to_string (c.originalLeads));
        if (c.phase1Leads != 13)     res.errors.push_back ("Phase 1 leads expected 13, got " + std::to_string (c.phase1Leads));
        if (c.phase2Leads != 16)     res.errors.push_back ("Phase 2 leads expected 16, got " + std::to_string (c.phase2Leads));
        if (c.phase3Leads != 36)     res.errors.push_back ("Phase 3 leads expected 36, got " + std::to_string (c.phase3Leads));
        if (c.gmPrograms != 128)     res.errors.push_back ("GM programs expected 128, got " + std::to_string (c.gmPrograms));
        if (c.drumShortcuts != 47)   res.errors.push_back ("Drum shortcuts expected 47, got " + std::to_string (c.drumShortcuts));
        if (c.gsKits != 13)          res.errors.push_back ("GS kits expected 13, got " + std::to_string (c.gsKits));

        std::set<std::string> seenLedger, seenFamily, seenPatch, seenRuntime;
        for (const auto& r : inventory())
        {
            if (r.ledgerId.empty() || ! seenLedger.insert (r.ledgerId).second)
                res.errors.push_back ("Duplicate or empty ledgerId: " + r.ledgerId);
            if (r.runtimeId.empty() || ! seenRuntime.insert (r.runtimeId).second)
                res.errors.push_back ("Duplicate or empty runtimeId: " + r.runtimeId);
            if (r.ecoVoices < 1 || r.ecoVoices > 64)
                res.errors.push_back ("Invalid ecoVoices on " + r.ledgerId);
        }
        for (const auto& d : leads())
        {
            if (! seenFamily.insert (d.familyId).second)
                res.errors.push_back ("Duplicate familyId: " + std::string (d.familyId));
            if (! seenPatch.insert (d.patchId).second)
                res.errors.push_back ("Duplicate patchId: " + std::string (d.patchId));
            for (int i = 0; i < macroCount; ++i)
            {
                if (d.macroLabels[static_cast<size_t> (i)] == nullptr || d.macroLabels[static_cast<size_t> (i)][0] == '\0')
                    res.errors.push_back ("Missing macro label on " + std::string (d.ledgerId));
                const float v = d.defaultMacros[static_cast<size_t> (i)];
                if (! std::isfinite (v) || v < 0.0f || v > 1.0f)
                    res.errors.push_back ("Out-of-range default macro on " + std::string (d.ledgerId));
            }
        }
        res.ok = res.errors.empty();
        return res;
    }

    std::vector<PatchPreset> presetsForFamily (std::string_view familyId)
    {
        const auto* d = findLeadByFamily (familyId);
        if (d == nullptr)
            return {};
        std::vector<PatchPreset> out;
        out.reserve (4);

        // 1. Lead example patch (immutable v1 ID)
        PatchPreset lead;
        lead.patchId = d->patchId;
        lead.name = d->exampleName;
        lead.familyId = d->familyId;
        lead.tags = d->tags;
        lead.macros = d->defaultMacros;
        lead.voiceCutoffHz = d->defaultCutoffHz;
        lead.voiceResonance = d->defaultResonance;
        lead.ampAttack = d->defaultAttackSec;
        lead.ampDecay = d->defaultDecaySec;
        lead.ampSustain = d->defaultSustain;
        lead.ampRelease = d->defaultReleaseSec;
        lead.echoOn = d->defaultEchoMix > 0.01f;
        lead.echoMix = d->defaultEchoMix;
        lead.spaceOn = d->defaultSpaceMix > 0.01f;
        lead.spaceMix = d->defaultSpaceMix;
        lead.dynamicsOn = d->defaultDrive > 0.15f;
        lead.dynamicsDrive = d->defaultDrive;
        lead.postFilter = d->defaultPostFilter;
        lead.postFilterOn = false;
        lead.postFilterCutoffHz = std::min (18000.0f, d->defaultCutoffHz * 1.4f);
        lead.arpOn = (d->editor == EditorFamily::patternSynth);
        out.push_back (lead);

        // 2. Dry / Close supporting preset (distinct musical voicing, dry FX for clean mixing)
        PatchPreset close = lead;
        close.patchId = std::string (d->familyId) + ".close-dry.v1";
        close.name = std::string (d->exampleName) + " (Close Dry)";
        close.macros[0] = std::clamp (lead.macros[0] + 0.14f, 0.0f, 1.0f);
        close.macros[2] = std::clamp (lead.macros[2] - 0.12f, 0.0f, 1.0f);
        close.macros[7] = 0.0f;
        close.voiceCutoffHz = std::clamp (lead.voiceCutoffHz * 1.25f, 300.0f, 18000.0f);
        close.ampRelease = std::max (0.04f, lead.ampRelease * 0.65f);
        close.echoOn = false;
        close.echoMix = 0.0f;
        close.spaceOn = false;
        close.spaceMix = 0.0f;
        out.push_back (close);

        // 3. Dark / Warm supporting preset
        PatchPreset warm = lead;
        warm.patchId = std::string (d->familyId) + ".warm-velvet.v1";
        warm.name = std::string (d->exampleName) + " (Warm Velvet)";
        warm.macros[1] = std::clamp (lead.macros[1] + 0.18f, 0.0f, 1.0f);
        warm.macros[6] = std::clamp (lead.macros[6] + 0.12f, 0.0f, 1.0f);
        warm.voiceCutoffHz = std::clamp (lead.voiceCutoffHz * 0.62f, 250.0f, 14000.0f);
        warm.ampAttack = std::min (1.5f, lead.ampAttack * 1.6f + 0.008f);
        warm.ampRelease = std::min (4.0f, lead.ampRelease * 1.35f);
        warm.spaceOn = true;
        warm.spaceMix = std::clamp (lead.spaceMix + 0.14f, 0.12f, 0.65f);
        warm.postFilterOn = true;
        warm.postFilter = PostFilterMode::lp12b;
        warm.postFilterCutoffHz = std::clamp (lead.voiceCutoffHz * 0.85f, 400.0f, 12000.0f);
        out.push_back (warm);

        // 4. Wide / Driven supporting preset
        PatchPreset wide = lead;
        wide.patchId = std::string (d->familyId) + ".wide-stage.v1";
        wide.name = std::string (d->exampleName) + " (Wide Stage)";
        wide.macros[4] = std::clamp (lead.macros[4] + 0.18f, 0.0f, 1.0f);
        wide.macros[5] = std::clamp (lead.macros[5] + 0.15f, 0.0f, 1.0f);
        wide.macros[6] = std::clamp (lead.macros[6] + 0.20f, 0.0f, 1.0f);
        wide.echoOn = true;
        wide.echoMix = std::clamp (lead.echoMix + 0.20f, 0.16f, 0.55f);
        wide.spaceOn = true;
        wide.spaceMix = std::clamp (lead.spaceMix + 0.16f, 0.18f, 0.60f);
        wide.dynamicsOn = true;
        wide.dynamicsDrive = std::clamp (lead.dynamicsDrive + 0.18f, 0.15f, 0.75f);
        out.push_back (wide);

        return out;
    }

    MrInstrumentState defaultStateForFamily (std::string_view familyId)
    {
        MrInstrumentState s;
        s.familyId = std::string (familyId);
        const auto* d = findLeadByFamily (familyId);
        if (d == nullptr)
        {
            s.patchId.clear();
            s.missingDefinition = true;
            return s;
        }
        s.missingDefinition = false;
        const auto presets = presetsForFamily (familyId);
        if (! presets.empty())
        {
            applyPresetRespectingLocks (s, presets.front());
            s.bankA = s.macros;
            s.bankB = presets.size() > 2 ? presets[2].macros : s.macros;
        }
        return s;
    }

    void applyPresetRespectingLocks (MrInstrumentState& state, const PatchPreset& preset)
    {
        state.patchId = preset.patchId;
        state.macros = preset.macros;
        if (! state.bankBActive) state.bankA = state.macros;
        else                     state.bankB = state.macros;

        if (! state.lockFilter)
        {
            state.voiceCutoffHz = preset.voiceCutoffHz;
            state.voiceResonance = preset.voiceResonance;
            state.postFilter = preset.postFilter;
            state.postFilterOn = preset.postFilterOn;
            state.postFilterCutoffHz = preset.postFilterCutoffHz;
        }
        if (! state.lockEnvelopes)
        {
            state.ampAttack = preset.ampAttack;
            state.ampDecay = preset.ampDecay;
            state.ampSustain = preset.ampSustain;
            state.ampRelease = preset.ampRelease;
        }
        if (! state.lockFx)
        {
            state.echoOn = preset.echoOn;
            state.echoMix = preset.echoMix;
            state.spaceOn = preset.spaceOn;
            state.spaceMix = preset.spaceMix;
            state.dynamicsOn = preset.dynamicsOn;
            state.dynamicsDrive = preset.dynamicsDrive;
        }
        if (! state.lockPitch)
        {
            state.transposeSemitones = 0;
            state.tuneCents = 0.0f;
            state.arpOn = preset.arpOn;
        }
        clampState (state);
    }

    void clampState (MrInstrumentState& s) noexcept
    {
        auto clampF = [] (float v, float lo, float hi, float def) noexcept
        {
            return std::isfinite (v) ? std::clamp (v, lo, hi) : def;
        };
        for (int i = 0; i < macroCount; ++i)
        {
            s.macros[static_cast<size_t> (i)] = clampF (s.macros[static_cast<size_t> (i)], 0.0f, 1.0f, 0.5f);
            s.bankA[static_cast<size_t> (i)]  = clampF (s.bankA[static_cast<size_t> (i)],  0.0f, 1.0f, 0.5f);
            s.bankB[static_cast<size_t> (i)]  = clampF (s.bankB[static_cast<size_t> (i)],  0.0f, 1.0f, 0.5f);
        }
        s.transposeSemitones = std::clamp (s.transposeSemitones, -24, 24);
        s.tuneCents          = clampF (s.tuneCents, -100.0f, 100.0f, 0.0f);
        s.ampAttack          = clampF (s.ampAttack, 0.0005f, 5.0f, 0.008f);
        s.ampHold            = clampF (s.ampHold, 0.0f, 2.0f, 0.0f);
        s.ampDecay           = clampF (s.ampDecay, 0.005f, 8.0f, 0.35f);
        s.ampSustain         = clampF (s.ampSustain, 0.0f, 1.0f, 0.72f);
        s.ampRelease         = clampF (s.ampRelease, 0.005f, 10.0f, 0.25f);
        s.fltAttack          = clampF (s.fltAttack, 0.0005f, 5.0f, 0.005f);
        s.fltHold            = clampF (s.fltHold, 0.0f, 2.0f, 0.0f);
        s.fltDecay           = clampF (s.fltDecay, 0.005f, 8.0f, 0.30f);
        s.fltSustain         = clampF (s.fltSustain, 0.0f, 1.0f, 0.40f);
        s.fltRelease         = clampF (s.fltRelease, 0.005f, 10.0f, 0.20f);
        s.voiceCutoffHz      = clampF (s.voiceCutoffHz, 40.0f, 20000.0f, 8000.0f);
        s.voiceResonance     = clampF (s.voiceResonance, 0.0f, 0.95f, 0.18f);
        s.voiceEnvAmount     = clampF (s.voiceEnvAmount, -1.0f, 1.0f, 0.25f);
        s.postFilterCutoffHz = clampF (s.postFilterCutoffHz, 40.0f, 20000.0f, 12000.0f);
        s.postFilterRes      = clampF (s.postFilterRes, 0.0f, 0.95f, 0.15f);
        s.postFilterGainDb   = clampF (s.postFilterGainDb, -18.0f, 18.0f, 0.0f);
        s.echoTimeMs         = clampF (s.echoTimeMs, 10.0f, 2000.0f, 280.0f);
        s.echoDiv            = std::clamp (s.echoDiv, 0, 5);
        s.echoFeedback       = clampF (s.echoFeedback, 0.0f, 0.92f, 0.32f);
        s.echoMix            = clampF (s.echoMix, 0.0f, 1.0f, 0.22f);
        s.echoDamping        = clampF (s.echoDamping, 0.0f, 1.0f, 0.35f);
        s.echoMod            = clampF (s.echoMod, 0.0f, 1.0f, 0.10f);
        s.spaceDecay         = clampF (s.spaceDecay, 0.05f, 0.98f, 0.45f);
        s.spaceSize          = clampF (s.spaceSize, 0.10f, 1.0f, 0.55f);
        s.spaceMix           = clampF (s.spaceMix, 0.0f, 1.0f, 0.18f);
        s.spaceDamping       = clampF (s.spaceDamping, 0.0f, 1.0f, 0.40f);
        s.spaceModDepth      = clampF (s.spaceModDepth, 0.0f, 1.0f, 0.15f);
        s.spaceModRate       = clampF (s.spaceModRate, 0.05f, 5.0f, 0.40f);
        s.dynamicsDrive      = clampF (s.dynamicsDrive, 0.0f, 1.0f, 0.15f);
        s.dynamicsMix        = clampF (s.dynamicsMix, 0.0f, 1.0f, 1.0f);
        s.outputTrimDb       = clampF (s.outputTrimDb, -24.0f, 12.0f, 0.0f);
        s.arpDiv             = std::clamp (s.arpDiv, 0, 3);
        s.arpSwing           = clampF (s.arpSwing, 0.0f, 0.5f, 0.0f);
        s.arpGate            = clampF (s.arpGate, 0.10f, 1.0f, 0.75f);
        s.arpOctaves         = std::clamp (s.arpOctaves, 1, 4);
    }

    std::string macroParamId (int index)
    {
        return "mr.macro." + std::to_string (std::clamp (index, 0, macroCount - 1));
    }

    std::optional<int> parseMacroParamId (std::string_view paramId) noexcept
    {
        constexpr std::string_view prefix = "mr.macro.";
        if (paramId.size() != prefix.size() + 1 || paramId.substr (0, prefix.size()) != prefix)
            return std::nullopt;
        const char ch = paramId.back();
        if (ch < '0' || ch > '7')
            return std::nullopt;
        return static_cast<int> (ch - '0');
    }

    std::vector<std::string> semanticParamIds()
    {
        std::vector<std::string> ids;
        ids.reserve (16);
        for (int i = 0; i < macroCount; ++i)
            ids.push_back (macroParamId (i));
        ids.push_back ("mr.filter.cutoff");
        ids.push_back ("mr.filter.res");
        ids.push_back ("mr.postFilter.cutoff");
        ids.push_back ("mr.echo.mix");
        ids.push_back ("mr.space.mix");
        ids.push_back ("mr.dynamics.drive");
        ids.push_back ("mr.output.db");
        return ids;
    }

    ValidationResult validateManifest (const ContentManifest& m, int hostEngineVersion)
    {
        ValidationResult res;
        if (m.packageId.empty())
            res.errors.push_back ("Manifest packageId is required.");
        if (m.patchId.empty())
            res.errors.push_back ("Manifest patchId is required.");
        if (m.schemaVersion != currentSchemaVersion)
            res.errors.push_back ("Unsupported manifest schemaVersion: " + std::to_string (m.schemaVersion));
        if (m.contentRevision.empty())
            res.errors.push_back ("Manifest contentRevision is required.");
        if (hostEngineVersion < m.minEngineVersion || hostEngineVersion > m.maxEngineVersion)
            res.errors.push_back ("Manifest requires engine version " + std::to_string (m.minEngineVersion)
                                  + ".." + std::to_string (m.maxEngineVersion));
        if (m.creator.empty() || m.license.empty())
            res.errors.push_back ("Manifest creator and license evidence are required.");
        if (m.files.empty())
            res.errors.push_back ("Manifest must list at least one file.");

        constexpr std::uint64_t maxTotalBytes = 2ull * 1024ull * 1024ull * 1024ull;   // 2 GiB expansion cap
        std::uint64_t totalBytes = 0;
        std::set<std::string> seenPaths;
        for (const auto& f : m.files)
        {
            if (! isSafeRelativePath (f.relativePath))
                res.errors.push_back ("Unsafe path rejected: " + f.relativePath);
            if (! seenPaths.insert (lowerAscii (f.relativePath)).second)
                res.errors.push_back ("Duplicate manifest path: " + f.relativePath);
            if (f.bytes == 0 || f.bytes > maxTotalBytes)
                res.errors.push_back ("Invalid byte size for " + f.relativePath);
            if (! isHexSha256 (f.sha256))
                res.errors.push_back ("Invalid SHA-256 digest for " + f.relativePath);
            totalBytes += f.bytes;
            if (totalBytes > maxTotalBytes)
            {
                res.errors.push_back ("Total manifest expansion exceeds 2 GiB safety limit.");
                break;
            }
        }
        res.ok = res.errors.empty();
        return res;
    }
}
