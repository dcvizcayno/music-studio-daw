#include <ms/dsp/BuiltInPresets.h>

#include <ms/dsp/Space.h>

#include <algorithm>

namespace ms::dsp
{
    namespace
    {
        // Our own starting points (ADR-0101), from the owner's preset sheet, under generic names.
        // Missing parameters keep their defaults. pairWith names the preset that follows in a pair.
        const std::vector<BuiltInPreset> fetPresets {
            { "vocalLeadCatch", "Lead vocal catch", "Vocals",
              "Grabs the loudest syllables before the leveler. Aim for 3 to 5 dB of reduction.",
              "vocalLeadLevel", { { "input", 5.5f }, { "output", -3.5f }, { "attack", 3.0f }, { "release", 6.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 80.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "vocalRapBite", "Rap vocal bite", "Vocals",
              "Fast and forward for spoken and rapped lines. Aim for 5 to 7 dB.",
              "vocalRapLocked", { { "input", 7.0f }, { "output", -4.0f }, { "attack", 2.5f }, { "release", 7.0f }, { "ratio", 8.0f }, { "all", 0.0f }, { "keyCut", 100.0f }, { "colour", 0.55f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "vocalBackingTuck", "Backing vocal tuck", "Vocals",
              "Holds stacked backing vocals steady behind the lead. Aim for about 6 dB.",
              "", { { "input", 7.5f }, { "output", -4.25f }, { "attack", 5.5f }, { "release", 5.5f }, { "ratio", 8.0f }, { "all", 0.0f }, { "keyCut", 120.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "bassPunch", "Bass punch", "Bass",
              "Keeps the note fronts and evens the bass line. Aim for 3 to 5 dB.",
              "bassSmoothLevel", { { "input", 5.5f }, { "output", -3.5f }, { "attack", 3.0f }, { "release", 5.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 60.0f }, { "colour", 0.55f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "acousticPick", "Acoustic pick control", "Guitar",
              "Softens sharp pick attacks on acoustic guitar. Aim for 2 to 4 dB.",
              "acousticShimmer", { { "input", 4.0f }, { "output", -2.5f }, { "attack", 2.5f }, { "release", 6.0f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 100.0f }, { "colour", 0.15f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "electricTighten", "Electric tighten", "Guitar",
              "Tightens a driven electric part. Aim for 2 to 4 dB.",
              "electricPresence", { { "input", 4.0f }, { "output", -2.5f }, { "attack", 3.5f }, { "release", 5.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 90.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "keysPeakTame", "Piano peak tame", "Keys",
              "Catches hard piano hits and leaves the rest alone. Aim for 2 to 3 dB.",
              "keysGentle", { { "input", 3.5f }, { "output", -2.25f }, { "attack", 1.5f }, { "release", 6.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 80.0f }, { "colour", 0.15f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "drumShellSnap", "Drum shell snap", "Drums",
              "Adds snap to kick, snare and toms. Aim for 4 to 6 dB.",
              "", { { "input", 6.5f }, { "output", -4.0f }, { "attack", 1.5f }, { "release", 7.0f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 80.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "drumBusSmash", "Drum bus smash", "Drums",
              "Every ratio at once, blended in under the dry drums. Aim for about 10 dB on the wet side.",
              "drumBusGlue", { { "input", 8.5f }, { "output", -3.5f }, { "attack", 1.0f }, { "release", 7.0f }, { "ratio", 20.0f }, { "all", 1.0f }, { "keyCut", 120.0f }, { "colour", 0.55f }, { "mix", 0.3f }, { "compress", 1.0f } },
              std::nullopt, "", 0.0f },
            { "ampColourOnly", "Amp colour only", "Colour",
              "No compression, just the warmth of the amp stage. Turn Colour up for more.",
              "", { { "input", 6.0f }, { "output", -6.0f }, { "colour", 0.6f }, { "compress", 0.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> optoPresets {
            { "vocalLeadLevel", "Lead vocal level", "Vocals",
              "Smooth, slow levelling after the FET catch. Aim for 2 to 4 dB.",
              "", { { "peakReduction", 40.0f }, { "gain", 40.0f }, { "limit", 0.0f }, { "emphasis", 0.15f }, { "keyCut", 80.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "vocalLeadAlone", "Lead vocal on its own", "Vocals",
              "Does all the levelling when used without the FET. Aim for 4 to 6 dB.",
              "", { { "peakReduction", 50.0f }, { "gain", 45.0f }, { "limit", 0.0f }, { "emphasis", 0.3f }, { "keyCut", 80.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "vocalRapLocked", "Rap vocal locked", "Vocals",
              "Firm limiting that keeps rapped lines in place. Aim for 4 to 6 dB.",
              "", { { "peakReduction", 55.0f }, { "gain", 48.0f }, { "limit", 1.0f }, { "emphasis", 0.25f }, { "keyCut", 100.0f }, { "mix", 0.9f } },
              std::nullopt, "", 0.0f },
            { "vocalBackingStack", "Backing vocal stack", "Vocals",
              "Glues a stack of backing vocals into one sound. Aim for 5 to 7 dB.",
              "", { { "peakReduction", 60.0f }, { "gain", 45.0f }, { "limit", 1.0f }, { "emphasis", 0.0f }, { "keyCut", 100.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "bassSmoothLevel", "Bass smooth level", "Bass",
              "Evens bass notes after the FET punch. Aim for 2 to 4 dB.",
              "", { { "peakReduction", 42.0f }, { "gain", 45.0f }, { "limit", 0.0f }, { "emphasis", 0.0f }, { "keyCut", 60.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "acousticShimmer", "Acoustic shimmer", "Guitar",
              "Gentle levelling that lets the strings ring. Aim for 2 to 3 dB.",
              "", { { "peakReduction", 38.0f }, { "gain", 42.0f }, { "limit", 0.0f }, { "emphasis", 0.1f }, { "keyCut", 100.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "electricPresence", "Electric presence", "Guitar",
              "Holds a guitar part forward in the mix. Aim for 2 to 3 dB.",
              "", { { "peakReduction", 35.0f }, { "gain", 35.0f }, { "limit", 0.0f }, { "emphasis", 0.0f }, { "keyCut", 90.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "keysGentle", "Keys gentle level", "Keys",
              "Light levelling for piano and keys. Aim for 1 to 3 dB.",
              "", { { "peakReduction", 35.0f }, { "gain", 38.0f }, { "limit", 0.0f }, { "emphasis", 0.0f }, { "keyCut", 80.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "drumBusGlue", "Drum bus glue", "Drums",
              "Slow glue blended under the dry drums. Aim for 3 to 5 dB on the wet side.",
              "", { { "peakReduction", 65.0f }, { "gain", 45.0f }, { "limit", 0.0f }, { "emphasis", 0.1f }, { "keyCut", 120.0f }, { "mix", 0.35f } },
              std::nullopt, "", 0.0f },
            { "tubeColourOnly", "Tube colour only", "Colour",
              "No levelling, just the warmth of the tube stage. Turn Colour up for more.",
              "", { { "peakReduction", 0.0f }, { "gain", 42.0f }, { "colour", 0.6f } },
              std::nullopt, "", 0.0f },
        };

        // Return-bus presets (ADR-0102): 100% wet, with the send level to use from the source and, for
        // delays, the reverb return they feed. No send level means a throw: automate the send.
        const std::vector<BuiltInPreset> spacePresets {
            { "vocalLeadPlate", "Lead vocal plate", "Vocals",
              "Bright plate that sits behind the lead and ducks while it sings.",
              "", { { "type", 2.0f }, { "preDelay", 45.0f }, { "decay", 1.5f }, { "damping", 6000.0f }, { "modulation", 0.2f }, { "width", 0.85f }, { "lowCut", 400.0f }, { "highCut", 6500.0f }, { "duck", -3.5f }, { "mix", 1.0f } },
              -14.0f, "", 0.0f },
            { "vocalBalladHall", "Lead vocal ballad hall", "Vocals",
              "Long, soft hall for slow songs; a late start keeps the words clear.",
              "", { { "type", 3.0f }, { "preDelay", 65.0f }, { "decay", 2.8f }, { "damping", 5000.0f }, { "modulation", 0.35f }, { "width", 1.0f }, { "lowCut", 350.0f }, { "highCut", 5500.0f }, { "duck", -4.5f }, { "mix", 1.0f } },
              -16.0f, "", 0.0f },
            { "vocalBackingChamber", "Backing vocal chamber", "Vocals",
              "Wide chamber that blends a stack of backing vocals.",
              "", { { "type", 1.0f }, { "preDelay", 12.0f }, { "decay", 2.1f }, { "damping", 4800.0f }, { "modulation", 0.25f }, { "width", 1.0f }, { "lowCut", 450.0f }, { "highCut", 5000.0f }, { "duck", -2.0f }, { "mix", 1.0f } },
              -12.0f, "", 0.0f },
            { "snarePlate", "Snare plate", "Drums",
              "Short bright plate that gives the snare a tail.",
              "", { { "type", 2.0f }, { "preDelay", 22.0f }, { "decay", 1.1f }, { "damping", 7000.0f }, { "modulation", 0.15f }, { "width", 0.9f }, { "lowCut", 300.0f }, { "highCut", 7000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -15.0f, "", 0.0f },
            { "drumGlueRoom", "Drum glue room", "Drums",
              "Small room that makes a kit sound played in one place.",
              "", { { "type", 0.0f }, { "preDelay", 10.0f }, { "decay", 0.55f }, { "damping", 7500.0f }, { "modulation", 0.1f }, { "width", 0.8f }, { "lowCut", 200.0f }, { "highCut", 8000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -18.0f, "", 0.0f },
            { "acousticRoom", "Acoustic guitar room", "Guitar",
              "Natural chamber for acoustic guitar, not too wide.",
              "", { { "type", 1.0f }, { "preDelay", 25.0f }, { "decay", 1.25f }, { "damping", 6500.0f }, { "modulation", 0.15f }, { "width", 0.75f }, { "lowCut", 300.0f }, { "highCut", 7000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -16.0f, "", 0.0f },
            { "electricSpring", "Electric guitar spring", "Guitar",
              "Mono spring with its drip, like an amp's own reverb.",
              "", { { "type", 4.0f }, { "preDelay", 5.0f }, { "decay", 1.6f }, { "damping", 4500.0f }, { "modulation", 0.1f }, { "width", 0.0f }, { "lowCut", 250.0f }, { "highCut", 5000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -16.0f, "", 0.0f },
            { "pianoConcertHall", "Piano concert hall", "Keys",
              "Open hall for piano with the lows cleaned up.",
              "", { { "type", 3.0f }, { "preDelay", 35.0f }, { "decay", 2.2f }, { "damping", 7500.0f }, { "modulation", 0.25f }, { "width", 1.0f }, { "lowCut", 250.0f }, { "highCut", 8000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -16.0f, "", 0.0f },
            { "padWideHall", "Synth pad wide hall", "Keys",
              "Very long, moving hall that turns pads into a wash.",
              "", { { "type", 3.0f }, { "preDelay", 30.0f }, { "decay", 4.5f }, { "damping", 8500.0f }, { "modulation", 0.5f }, { "width", 1.0f }, { "lowCut", 300.0f }, { "highCut", 10000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -12.0f, "", 0.0f },
            { "tightAmbience", "Tight ambience", "Mix",
              "Very short ambience that glues a whole mix without sounding like reverb.",
              "", { { "type", 5.0f }, { "preDelay", 5.0f }, { "decay", 0.35f }, { "damping", 9000.0f }, { "modulation", 0.05f }, { "width", 0.7f }, { "lowCut", 250.0f }, { "highCut", 9000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -21.0f, "", 0.0f },
        };

        const std::vector<BuiltInPreset> echoPresets {
            { "vocalSlapback", "Lead vocal slapback", "Vocals",
              "One short tape bounce that thickens a lead without a tail.",
              "", { { "mode", 0.0f }, { "character", 2.0f }, { "sync", 0.0f }, { "msLeft", 95.0f }, { "msRight", 95.0f }, { "feedback", 0.05f }, { "saturation", 0.25f }, { "modulation", 0.1f }, { "width", 0.2f }, { "lowCut", 300.0f }, { "highCut", 3500.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -14.0f, "", 0.0f },
            { "vocalEighthGroove", "Lead vocal 1/8 groove", "Vocals",
              "Eighth-note echoes, the right side a touch late, ducked under the words.",
              "", { { "mode", 1.0f }, { "character", 1.0f }, { "sync", 1.0f }, { "beatsLeft", 0.5f }, { "beatsRight", 0.5f }, { "offsetRight", 10.0f }, { "feedback", 0.2f }, { "saturation", 0.15f }, { "modulation", 0.15f }, { "width", 0.85f }, { "lowCut", 400.0f }, { "highCut", 3000.0f }, { "duck", -3.0f }, { "mix", 1.0f } },
              -16.0f, "vocalLeadPlate", -16.0f },
            { "vocalQuarterThrow", "Lead vocal 1/4 throw", "Vocals",
              "Quarter-note throws for the ends of phrases: keep the send down and raise it on the last word.",
              "", { { "mode", 2.0f }, { "character", 2.0f }, { "sync", 1.0f }, { "beatsLeft", 1.0f }, { "beatsRight", 1.0f }, { "offsetRight", 0.0f }, { "feedback", 0.3f }, { "saturation", 0.2f }, { "modulation", 0.2f }, { "width", 1.0f }, { "lowCut", 450.0f }, { "highCut", 2800.0f }, { "duck", -4.5f }, { "mix", 1.0f } },
              std::nullopt, "vocalLeadPlate", -14.0f },
            { "vocalMicroDoubler", "Vocal micro doubler", "Vocals",
              "Two slightly detuned copies left and right that widen a vocal.",
              "", { { "mode", 3.0f }, { "character", 0.0f }, { "sync", 0.0f }, { "msLeft", 14.0f }, { "msRight", 26.0f }, { "detune", 6.0f }, { "feedback", 0.0f }, { "saturation", 0.0f }, { "modulation", 0.2f }, { "width", 1.0f }, { "lowCut", 350.0f }, { "highCut", 8000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -14.0f, "", 0.0f },
            { "guitarDottedEighth", "Guitar lead dotted 1/8", "Guitar",
              "Dotted-eighth tape echoes that fill the space between lead notes.",
              "", { { "mode", 1.0f }, { "character", 2.0f }, { "sync", 1.0f }, { "beatsLeft", 0.75f }, { "beatsRight", 0.75f }, { "offsetRight", 0.0f }, { "feedback", 0.35f }, { "saturation", 0.3f }, { "modulation", 0.25f }, { "width", 0.9f }, { "lowCut", 300.0f }, { "highCut", 3200.0f }, { "duck", -2.0f }, { "mix", 1.0f } },
              -12.0f, "acousticRoom", -18.0f },
            { "rhythmOppositeSlap", "Rhythm guitar opposite slap", "Guitar",
              "One quick slap; pan the return opposite the guitar for width.",
              "", { { "mode", 0.0f }, { "character", 1.0f }, { "sync", 0.0f }, { "msLeft", 45.0f }, { "msRight", 45.0f }, { "feedback", 0.0f }, { "saturation", 0.15f }, { "modulation", 0.05f }, { "width", 0.0f }, { "lowCut", 350.0f }, { "highCut", 4000.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -12.0f, "", 0.0f },
            { "snareDubThrow", "Snare dub throw", "Drums",
              "Ping-pong tape throws on chosen snare hits, darker each repeat.",
              "", { { "mode", 2.0f }, { "character", 2.0f }, { "sync", 1.0f }, { "beatsLeft", 0.5f }, { "beatsRight", 0.5f }, { "offsetRight", 0.0f }, { "feedback", 0.42f }, { "saturation", 0.35f }, { "modulation", 0.2f }, { "width", 1.0f }, { "lowCut", 500.0f }, { "highCut", 2500.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              std::nullopt, "snarePlate", -16.0f },
            { "keysWidePingPong", "Keys wide ping-pong", "Keys",
              "Clean eighth and quarter ping-pong that spreads keys and synths.",
              "", { { "mode", 2.0f }, { "character", 0.0f }, { "sync", 1.0f }, { "beatsLeft", 0.5f }, { "beatsRight", 1.0f }, { "offsetRight", 0.0f }, { "feedback", 0.3f }, { "saturation", 0.1f }, { "modulation", 0.25f }, { "width", 1.0f }, { "lowCut", 350.0f }, { "highCut", 4500.0f }, { "duck", 0.0f }, { "mix", 1.0f } },
              -15.0f, "pianoConcertHall", -18.0f },
            { "adlibTelephone", "Ad-lib telephone echo", "Vocals",
              "Narrow, crunchy quarter-note echo for ad-libs.",
              "", { { "mode", 0.0f }, { "character", 3.0f }, { "sync", 1.0f }, { "beatsLeft", 1.0f }, { "beatsRight", 1.0f }, { "offsetRight", 0.0f }, { "feedback", 0.25f }, { "saturation", 0.45f }, { "modulation", 0.1f }, { "width", 0.3f }, { "lowCut", 600.0f }, { "highCut", 2200.0f }, { "duck", -3.5f }, { "mix", 1.0f } },
              -13.0f, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrTonePresets {
            { "mrToneMasterPolish", "Master air & weight", "Master",
              "Broad, silky Baxandall lift on deep lows and top air with subtle output iron.",
              "", { { "lowGain", 1.5f }, { "lowFreq", 70.0f }, { "highFreq", 9000.0f }, { "highGain", 1.5f }, { "input", 3.0f }, { "output", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneWarmMixBus", "Warm mix bus", "Mix",
              "Gentle low-end fullness, softened upper mids, and warm transformer drive.",
              "", { { "lowGain", 2.0f }, { "lowFreq", 95.0f }, { "highFreq", 6500.0f }, { "highGain", 1.0f }, { "input", 6.0f }, { "output", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneVocalSilk", "Vocal silk & body", "Vocals",
              "Adds open air above 8 kHz while tightening chest resonance around 140 Hz.",
              "", { { "lowGain", -1.5f }, { "lowFreq", 140.0f }, { "highFreq", 8000.0f }, { "highGain", 2.5f }, { "input", 4.0f }, { "output", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneBassWeight", "Bass transformer weight", "Bass",
              "Thickens sub and fundamental lows while driving the output core for harmonic presence.",
              "", { { "lowGain", 3.5f }, { "lowFreq", 80.0f }, { "highFreq", 3500.0f }, { "highGain", -1.5f }, { "input", 9.0f }, { "output", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneDrumBusMojo", "Drum bus punch & iron", "Drums",
              "Broad kick weight, crisp cymbal sheen, and strong output transformer saturation.",
              "", { { "lowGain", 2.5f }, { "lowFreq", 85.0f }, { "highFreq", 7500.0f }, { "highGain", 2.0f }, { "input", 10.0f }, { "output", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneTransformerOnly", "Transformer colour only", "Colour",
              "Flat Baxandall shelves — purely the gain-compensated output transformer warmth.",
              "", { { "lowGain", 0.0f }, { "lowFreq", 100.0f }, { "highFreq", 6000.0f }, { "highGain", 0.0f }, { "input", 12.0f }, { "output", 0.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrTunerPresets {
            { "mrTunerStandard440", "Standard A440", "Reference",
              "Concert pitch A4 = 440.0 Hz with dry passthrough.",
              "", { { "refHz", 440.0f }, { "mute", 0.0f } }, std::nullopt, "", 0.0f },
            { "mrTunerOrchestral442", "Orchestral A442", "Reference",
              "Brighter ensemble pitch reference at A4 = 442.0 Hz.",
              "", { { "refHz", 442.0f }, { "mute", 0.0f } }, std::nullopt, "", 0.0f },
            { "mrTunerBaroque432", "Alternate A432", "Reference",
              "Lower tuning reference at A4 = 432.0 Hz.",
              "", { { "refHz", 432.0f }, { "mute", 0.0f } }, std::nullopt, "", 0.0f },
            { "mrTunerSilent440", "Silent Tuning (A440)", "Stage",
              "Concert pitch A4 = 440.0 Hz with output muted while tuning.",
              "", { { "refHz", 440.0f }, { "mute", 1.0f } }, std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrUtilityPresets {
            { "mrUtilityNeutral", "Unity Neutral", "Utility",
              "Bit-transparent passthrough at 0.0 dB trim and 100% stereo width.",
              "", { { "gainDb", 0.0f }, { "width", 1.0f }, { "balance", 0.0f }, { "invertL", 0.0f }, { "invertR", 0.0f }, { "mono", 0.0f }, { "swapLR", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrUtilityTrimMinus6", "Gain Stage -6 dB", "Utility",
              "Clean -6.0 dB headroom trim before saturators or bus compressors.",
              "", { { "gainDb", -6.0f }, { "width", 1.0f }, { "balance", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrUtilityMonoCheck", "Mono Collapse", "Stereo",
              "Folds stereo to pure mono to inspect phase compatibility and vocal balance.",
              "", { { "gainDb", 0.0f }, { "width", 0.0f }, { "mono", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrUtilityWide135", "Wide Stereo 135%", "Stereo",
              "Gentle Mid/Side widening while keeping center mono weight intact.",
              "", { { "gainDb", 0.0f }, { "width", 1.35f }, { "mono", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrUtilityTightFocus", "Narrow Focus 65%", "Stereo",
              "Pulls overly wide stereo tracks closer to center for tighter mixes.",
              "", { { "gainDb", 0.0f }, { "width", 0.65f }, { "mono", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrUtilityFlipLeft", "Invert Left Polarity", "Phase",
              "Flips left channel polarity to fix inverted stereo mics or out-of-phase stems.",
              "", { { "invertL", 1.0f }, { "invertR", 0.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrGluePresets {
            { "mrGlueMixBus2dB", "Mix Bus Glue", "Mix Bus",
              "Classic 4:1 slow-attack Auto-release bus cohesion. Aim for 2 to 3 dB GR.",
              "", { { "threshold", -14.0f }, { "ratio", 1.0f }, { "attack", 4.0f }, { "release", 4.0f }, { "scHpf", 80.0f }, { "makeup", 2.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrGlueDrumPunch", "Drum Bus Punch", "Drums",
              "30 ms attack lets kick and snare transients pop before clamping down.",
              "", { { "threshold", -16.0f }, { "ratio", 1.0f }, { "attack", 5.0f }, { "release", 0.0f }, { "scHpf", 100.0f }, { "makeup", 3.5f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrGlueParallelSmash", "Parallel Bus Smash", "Drums",
              "Heavy 10:1 fast clamp blended at 35% underneath the dry kit.",
              "", { { "threshold", -24.0f }, { "ratio", 2.0f }, { "attack", 1.0f }, { "release", 0.0f }, { "scHpf", 90.0f }, { "makeup", 6.0f }, { "mix", 0.35f } },
              std::nullopt, "", 0.0f },
            { "mrGlueVocalBus", "Vocal Bus Smooth", "Vocals",
              "2:1 ratio with 3 ms attack and Auto release to knit lead and stacks together.",
              "", { { "threshold", -15.0f }, { "ratio", 0.0f }, { "attack", 3.0f }, { "release", 4.0f }, { "scHpf", 120.0f }, { "makeup", 2.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrGlueMasterGentle", "Gentle Master 2:1", "Mastering",
              "Transparent 2:1 gluing with high-passed sidechain for deep low-end clarity.",
              "", { { "threshold", -10.0f }, { "ratio", 0.0f }, { "attack", 5.0f }, { "release", 4.0f }, { "scHpf", 95.0f }, { "makeup", 1.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrMultiCompPresets {
            { "mrMultiCompMixControl", "Mix Bus 3-Band Control", "Mix Bus",
              "Balanced 120 Hz / 2.5 kHz split for subtle full-mix dynamic leveling.",
              "", { { "xoverLow", 120.0f }, { "xoverHigh", 2500.0f },
                    { "b1Thresh", -20.0f }, { "b1Ratio", 3.0f }, { "b1Attack", 22.0f }, { "b1Release", 150.0f }, { "b1Makeup", 0.5f },
                    { "b2Thresh", -18.0f }, { "b2Ratio", 2.2f }, { "b2Attack", 12.0f }, { "b2Release", 100.0f }, { "b2Makeup", 0.5f },
                    { "b3Thresh", -22.0f }, { "b3Ratio", 2.0f }, { "b3Attack", 6.0f },  { "b3Release", 80.0f },  { "b3Makeup", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrMultiCompTightBass", "Tight Sub & Bass Lock", "Bass",
              "Locks everything below 140 Hz tightly while leaving mids and highs open.",
              "", { { "xoverLow", 140.0f }, { "xoverHigh", 2500.0f },
                    { "b1Thresh", -24.0f }, { "b1Ratio", 4.5f }, { "b1Attack", 15.0f }, { "b1Release", 120.0f }, { "b1Makeup", 1.5f },
                    { "b2On", 0.0f }, { "b3On", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrMultiCompVocalControl", "Vocal Low & Presence", "Vocals",
              "Tames proximity mud below 220 Hz and smooths upper-mid bite above 3.2 kHz.",
              "", { { "xoverLow", 220.0f }, { "xoverHigh", 3200.0f },
                    { "b1Thresh", -24.0f }, { "b1Ratio", 3.5f }, { "b1Attack", 10.0f }, { "b1Release", 110.0f },
                    { "b2Thresh", -16.0f }, { "b2Ratio", 2.0f }, { "b2Attack", 14.0f }, { "b2Release", 95.0f },
                    { "b3Thresh", -22.0f }, { "b3Ratio", 3.5f }, { "b3Attack", 3.0f },  { "b3Release", 60.0f } },
              std::nullopt, "", 0.0f },
            { "mrMultiCompDeHarsh", "De-Harsh Highs", "Mastering",
              "Leaves lows and mids untouched while catching shrill transients above 3.5 kHz.",
              "", { { "xoverLow", 120.0f }, { "xoverHigh", 3500.0f },
                    { "b1On", 0.0f }, { "b2On", 0.0f },
                    { "b3Thresh", -24.0f }, { "b3Ratio", 3.0f }, { "b3Attack", 2.0f }, { "b3Release", 65.0f } },
              std::nullopt, "", 0.0f },
            { "mrMultiCompFlatNeutral", "Flat Crossover Neutral", "Utility",
              "1:1 ratios across all bands to audition crossover splits with Solo.",
              "", { { "xoverLow", 120.0f }, { "xoverHigh", 2500.0f },
                    { "b1Ratio", 1.0f }, { "b2Ratio", 1.0f }, { "b3Ratio", 1.0f },
                    { "b1Makeup", 0.0f }, { "b2Makeup", 0.0f }, { "b3Makeup", 0.0f }, { "output", 0.0f }, { "mix", 1.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrDoublerPresets {
            { "mrDoublerLeadSubtle", "Lead Vocal Subtle", "Vocals",
              "Natural vocal thickness that keeps the dry lead centered and crisp.",
              "", { { "timeL", 14.0f }, { "detuneL", -8.0f }, { "timeR", 21.0f }, { "detuneR", 9.0f }, { "drift", 0.30f }, { "wetHpf", 200.0f }, { "width", 1.40f }, { "blend", 0.28f } },
              std::nullopt, "", 0.0f },
            { "mrDoublerWideChorus", "Wide Chorus Hook", "Vocals",
              "Lush stereo vocal spread for choruses and big pop hooks.",
              "", { { "timeL", 16.0f }, { "detuneL", -12.0f }, { "timeR", 26.0f }, { "detuneR", 14.0f }, { "drift", 0.45f }, { "wetHpf", 180.0f }, { "width", 1.75f }, { "blend", 0.42f } },
              std::nullopt, "", 0.0f },
            { "mrDoublerReturnWet", "Backing Vocal Return (100% Wet)", "Vocals",
              "100% wet stereo doubles designed for an aux send/return bus.",
              "", { { "timeL", 18.0f }, { "detuneL", -14.0f }, { "timeR", 28.0f }, { "detuneR", 15.0f }, { "drift", 0.50f }, { "wetHpf", 240.0f }, { "width", 1.85f }, { "blend", 1.0f } },
              -14.0f, "", 0.0f },
            { "mrDoublerTightMicro", "Tight Micro-Double", "Vocals",
              "Ultra-tight 8 ms / 12 ms studio ADT feel without obvious slap.",
              "", { { "timeL", 8.0f }, { "detuneL", -6.0f }, { "timeR", 12.0f }, { "detuneR", 6.0f }, { "drift", 0.20f }, { "wetHpf", 220.0f }, { "width", 1.25f }, { "blend", 0.30f } },
              std::nullopt, "", 0.0f },
            { "mrDoublerAcousticGtr", "Acoustic Guitar Double", "Guitar",
              "Wide stereo acoustic shimmer with clean low end below 220 Hz.",
              "", { { "timeL", 12.0f }, { "detuneL", -7.0f }, { "timeR", 20.0f }, { "detuneR", 8.0f }, { "drift", 0.35f }, { "wetHpf", 220.0f }, { "width", 1.65f }, { "blend", 0.38f } },
              std::nullopt, "", 0.0f },
        };

        // Character presets for Mr Vocal PitchTune intentionally omit key/scale/note/refHz/followSongKey
        // so auditioning or loading a preset preserves the singer's Song Info link or manual key setup.
        const std::vector<BuiltInPreset> mrAutoPitchPresets {
            { "mrAutoPitchNatural", "Natural Lead", "Vocals",
              "Balanced lead vocal tuning that keeps vibrato, phrasing slides and sustained vowels natural.",
              "", { { "retuneMs", 65.0f }, { "strength", 0.70f }, { "tolerance", 10.0f }, { "smooth", 0.55f },
                    { "sustainRelease", 0.45f }, { "vibratoKeep", 0.85f }, { "voicingGate", 0.55f } },
              std::nullopt, "", 0.0f },
            { "mrAutoPitchAcoustic", "Acoustic Confession", "Vocals",
              "Gentle, wide-free-zone tuning preserving delicate scoops, breaths and intimate vibrato.",
              "", { { "retuneMs", 105.0f }, { "strength", 0.55f }, { "tolerance", 16.0f }, { "smooth", 0.80f },
                    { "sustainRelease", 0.65f }, { "vibratoKeep", 0.95f }, { "voicingGate", 0.55f } },
              std::nullopt, "", 0.0f },
            { "mrAutoPitchTightPop", "Tight Pop", "Vocals",
              "Focused modern pop polish with quick retune and controlled pitch center.",
              "", { { "retuneMs", 24.0f }, { "strength", 0.90f }, { "tolerance", 4.0f }, { "smooth", 0.25f },
                    { "sustainRelease", 0.20f }, { "vibratoKeep", 0.65f }, { "voicingGate", 0.50f } },
              std::nullopt, "", 0.0f },
            { "mrAutoPitchRnbSlides", "R&B Slides", "Vocals",
              "Strong center lock with high slide protection and vibrato retention for melismatic runs.",
              "", { { "retuneMs", 48.0f }, { "strength", 0.78f }, { "tolerance", 7.0f }, { "smooth", 0.85f },
                    { "sustainRelease", 0.45f }, { "vibratoKeep", 0.90f }, { "voicingGate", 0.52f } },
              std::nullopt, "", 0.0f },
            { "mrAutoPitchHardTune", "Hard Steps", "Vocals",
              "Instant stepped scale snapping with zero free zone for bold creative hard-tuning.",
              "", { { "retuneMs", 0.0f }, { "strength", 1.0f }, { "tolerance", 0.0f }, { "smooth", 0.0f },
                    { "sustainRelease", 0.0f }, { "vibratoKeep", 0.0f }, { "voicingGate", 0.45f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrDenoisePresets {
            { "mrDenoiseLightHiss", "Light Room Hiss", "Vocals",
              "Subtle 8 dB ceiling for quiet studio air and mic pre hiss without dulling transients.",
              "", { { "reductionDb", 8.0f }, { "sensitivity", 0.0f }, { "smoothing", 0.50f }, { "outputDb", 0.0f }, { "learn", 0.0f }, { "noiseOnly", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrDenoiseSteadyFan", "Steady Fan / AC", "Vocals",
              "14 dB capped suppression tuned for laptop fans and steady room hum.",
              "", { { "reductionDb", 14.0f }, { "sensitivity", 1.5f }, { "smoothing", 0.60f }, { "outputDb", 0.0f }, { "learn", 0.0f }, { "noiseOnly", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrDenoiseGentleDialogue", "Gentle Dialogue", "Speech",
              "Natural voiceover cleanup that preserves breaths and crisp sibilants.",
              "", { { "reductionDb", 10.0f }, { "sensitivity", -1.0f }, { "smoothing", 0.40f }, { "outputDb", 0.0f }, { "learn", 0.0f }, { "noiseOnly", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrDenoiseHeavyHiss", "Heavy Amp / Tape Hiss", "Restoration",
              "Deeper 18 dB reduction with extra smoothing for noisy guitar amps or vintage tracks.",
              "", { { "reductionDb", 18.0f }, { "sensitivity", 2.5f }, { "smoothing", 0.70f }, { "outputDb", 0.0f }, { "learn", 0.0f }, { "noiseOnly", 0.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrFlangerPresets {
            { "mrFlangerClassicJet", "Classic Jet Sweep", "Guitar",
              "Warm slow stereo jet flanger with +65% feedback and quadrature stereo spread.",
              "", { { "rate", 0.25f }, { "sync", 0.0f }, { "depth", 0.78f }, { "delayMs", 2.2f }, { "feedback", 0.65f }, { "phaseDeg", 90.0f }, { "mix", 0.50f } },
              std::nullopt, "", 0.0f },
            { "mrFlangerHollowMetallic", "Hollow Metallic", "Synth",
              "Negative -70% bipolar feedback carves a liquid, hollow odd-harmonic comb.",
              "", { { "rate", 0.45f }, { "sync", 0.0f }, { "depth", 0.72f }, { "delayMs", 1.8f }, { "feedback", -0.70f }, { "phaseDeg", 120.0f }, { "mix", 0.50f } },
              std::nullopt, "", 0.0f },
            { "mrFlangerSubtleVocal", "Subtle Vocal Shimmer", "Vocals",
              "Gentle high-headroom stereo movement that adds polish without audible whoosh.",
              "", { { "rate", 0.22f }, { "sync", 0.0f }, { "depth", 0.35f }, { "delayMs", 3.5f }, { "feedback", 0.18f }, { "phaseDeg", 90.0f }, { "mix", 0.25f } },
              std::nullopt, "", 0.0f },
            { "mrFlangerWideTape", "Wide Stereo Tape", "Keys",
              "180-degree opposite-phase sweep for expansive electric piano and synth pads.",
              "", { { "rate", 0.18f }, { "sync", 0.0f }, { "depth", 0.60f }, { "delayMs", 4.2f }, { "feedback", 0.35f }, { "phaseDeg", 180.0f }, { "mix", 0.45f } },
              std::nullopt, "", 0.0f },
            { "mrFlangerSynced4Bar", "Synced 4-Bar Build", "Drums",
              "Tempo-locked 4-bar comb riser for transitions, drum fills, and breakdown builds.",
              "", { { "sync", 1.0f }, { "syncRate", 8.0f }, { "depth", 0.85f }, { "delayMs", 2.8f }, { "feedback", 0.72f }, { "phaseDeg", 60.0f }, { "mix", 0.50f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrTremoloPresets {
            { "mrTremoloVintageAmp", "Vintage Amp Trem", "Guitar",
              "Classic warm sine amplitude tremolo locked to 1/8 notes for guitar and Rhodes.",
              "", { { "mode", 0.0f }, { "sync", 1.0f }, { "syncRate", 4.0f }, { "depth", 0.65f }, { "shape", 0.0f }, { "phaseDeg", 0.0f }, { "smooth", 0.25f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrTremoloHelicopter", "1/16 Chop Gate", "Synth",
              "Rhythmic soft-square 1/16 chopper with click-free smoothed edges.",
              "", { { "mode", 0.0f }, { "sync", 1.0f }, { "syncRate", 2.0f }, { "depth", 0.92f }, { "shape", 2.0f }, { "phaseDeg", 0.0f }, { "smooth", 0.15f }, { "outputDb", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrTremoloRhodesAutoPan", "Classic EP AutoPan", "Keys",
              "Silky constant-power (-3 dB) sine AutoPan gliding left to right across half-notes.",
              "", { { "mode", 1.0f }, { "sync", 1.0f }, { "syncRate", 7.0f }, { "depth", 0.80f }, { "shape", 0.0f }, { "phaseDeg", 0.0f }, { "smooth", 0.25f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrTremoloWidePingPan", "1/4 Triangle Pan", "Percussion",
              "Linear-motion triangle AutoPan sweeping shakers and hats across the stereo field.",
              "", { { "mode", 1.0f }, { "sync", 1.0f }, { "syncRate", 6.0f }, { "depth", 0.85f }, { "shape", 1.0f }, { "phaseDeg", 0.0f }, { "smooth", 0.18f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrTremoloSidechainPump", "1/4 Saw Duck Pump", "Pads",
              "Quarter-note saw modulation for musical pumping pads without needing a sidechain bus.",
              "", { { "mode", 0.0f }, { "sync", 1.0f }, { "syncRate", 6.0f }, { "depth", 0.78f }, { "shape", 3.0f }, { "phaseDeg", 0.0f }, { "smooth", 0.30f }, { "outputDb", 0.5f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrAmpPresets {
            { "mrAmpClean1x12", "Sparkling Clean 1x12", "Guitar",
              "High-headroom clean combo with open-back 1x12 chime for arpeggios and funk.",
              "", { { "mode", 0.0f }, { "inputDb", 0.0f }, { "drive", 0.25f }, { "bass", 5.4f }, { "mid", 4.6f }, { "treble", 6.2f }, { "presence", 5.5f }, { "cabModel", 0.0f }, { "cabBypass", 0.0f }, { "oversample", 1.0f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrAmpTweedEdge", "Tweed Edge of Breakup", "Guitar",
              "Touch-sensitive blues and indie breakup through a woody 2x12 Tweed cabinet.",
              "", { { "mode", 1.0f }, { "inputDb", 1.5f }, { "drive", 0.48f }, { "bass", 5.5f }, { "mid", 5.4f }, { "treble", 5.8f }, { "presence", 5.2f }, { "cabModel", 1.0f }, { "cabBypass", 0.0f }, { "oversample", 1.0f }, { "outputDb", -1.5f } },
              std::nullopt, "", 0.0f },
            { "mrAmpBritCrunch", "British Crunch 4x12", "Guitar",
              "Punchy rock rhythm crunch paired with a closed-back 4x12 Vintage stack.",
              "", { { "mode", 1.0f }, { "inputDb", 3.0f }, { "drive", 0.72f }, { "bass", 5.2f }, { "mid", 6.2f }, { "treble", 6.0f }, { "presence", 5.8f }, { "cabModel", 2.0f }, { "cabBypass", 0.0f }, { "oversample", 1.0f }, { "outputDb", -2.5f } },
              std::nullopt, "", 0.0f },
            { "mrAmpTightRhythm", "Tight Modern Rhythm", "Guitar",
              "Focused high-gain Driven voicing with tight low-end palm mutes on a 4x12 Tight cab.",
              "", { { "mode", 2.0f }, { "inputDb", 2.0f }, { "drive", 0.68f }, { "bass", 5.6f }, { "mid", 4.5f }, { "treble", 6.4f }, { "presence", 6.2f }, { "cabModel", 3.0f }, { "cabBypass", 0.0f }, { "oversample", 1.0f }, { "outputDb", -3.0f } },
              std::nullopt, "", 0.0f },
            { "mrAmpSingingLead", "Singing Solo Lead", "Guitar",
              "Smooth sustained midrange lead tone that cuts through dense mixes effortlessly.",
              "", { { "mode", 2.0f }, { "inputDb", 3.5f }, { "drive", 0.80f }, { "bass", 4.8f }, { "mid", 6.8f }, { "treble", 5.8f }, { "presence", 5.6f }, { "cabModel", 2.0f }, { "cabBypass", 0.0f }, { "oversample", 1.0f }, { "outputDb", -3.0f } },
              std::nullopt, "", 0.0f },
            { "mrAmpDirectPreamp", "Direct Preamp (Cab Off)", "Guitar",
              "Built-in cabinet bypassed with amp stage active for feeding external IR loaders.",
              "", { { "mode", 1.0f }, { "inputDb", 0.0f }, { "drive", 0.55f }, { "bass", 5.0f }, { "mid", 5.0f }, { "treble", 5.0f }, { "presence", 5.0f }, { "cabModel", 2.0f }, { "cabBypass", 1.0f }, { "oversample", 1.0f }, { "outputDb", -2.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrToneShaperPresets {
            { "mrToneShaperMasterAir", "Mastering Air & Weight", "Master",
              "Gentle linear high-shelf sheen with subtle low-mid foundation and zero distortion.",
              "", { { "tone", 2.0f }, { "body", 1.2f }, { "outputDb", -0.5f } },
              std::nullopt, "", 0.0f },
            { "mrToneShaperVocalPresence", "Vocal Presence & Warmth", "Vocals",
              "Opens airy vocal intelligibility while gently tucking low-mid mud.",
              "", { { "tone", 3.2f }, { "body", -1.5f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneShaperAcousticSparkle", "Acoustic Guitar Sparkle", "Guitar",
              "Clean passive top-end shimmer with light chest cleanup for strummed acoustics.",
              "", { { "tone", 4.0f }, { "body", -2.2f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneShaperMudCleanup", "Low-Mid Mud Cleanup", "Bus",
              "Focused passive Body cut to clear boxy 200 Hz buildup without thinning sub bass.",
              "", { { "tone", 0.8f }, { "body", -4.5f }, { "outputDb", 0.5f } },
              std::nullopt, "", 0.0f },
            { "mrToneShaperWarmBus", "Warm Vintage Tilt", "Bus",
              "Broad warm darkening on harsh stems paired with rich low-mid body.",
              "", { { "tone", -2.8f }, { "body", 2.4f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrToneShaperBassWeight", "Bass Chest Punch", "Bass",
              "Builds solid low-mid weight while keeping high-frequency string clank smooth.",
              "", { { "tone", -1.5f }, { "body", 4.2f }, { "outputDb", -1.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrPoorManTecPresets {
            { "mrPoorManTecFactoryCal", "Factory CAL", "Utility",
              "Neutral small-signal unity reference at CAL (60 Hz / 10 kHz, all dials at 0).",
              "", { { "lfHz", 3.0f }, { "lfBoost", 0.0f }, { "lfAtten", 0.0f }, { "hfKHz", 4.0f }, { "hfBoost", 0.0f }, { "hfAtten", 0.0f }, { "tpDriveDb", 0.0f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecKick30", "Kick 30 Hz Weight", "Drums",
              "Simultaneous 30 Hz boost (3.5) and atten (2.5) for tight sub weight and upper-bass clarity.",
              "", { { "lfHz", 1.0f }, { "lfBoost", 3.5f }, { "lfAtten", 2.5f }, { "hfKHz", 4.0f }, { "hfBoost", 0.0f }, { "hfAtten", 0.0f }, { "tpDriveDb", 0.0f }, { "outputDb", -1.0f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecDrums60", "Drums 60 Hz Pocket", "Drums",
              "Classic 60 Hz passive pocket lift (4.0 boost / 2.0 atten) that cleans cloudiness.",
              "", { { "lfHz", 3.0f }, { "lfBoost", 4.0f }, { "lfAtten", 2.0f }, { "hfKHz", 3.0f }, { "hfBoost", 0.0f }, { "hfAtten", 0.0f }, { "tpDriveDb", 0.0f }, { "outputDb", -1.0f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecMixBalance", "Mix First Balance", "Bus",
              "Restrained 40 Hz low pocket and 10 kHz sheen that preserves a natural dark mix character.",
              "", { { "lfHz", 2.0f }, { "lfBoost", 0.8f }, { "lfAtten", 0.4f }, { "hfKHz", 4.0f }, { "hfBoost", 0.7f }, { "hfAtten", 0.0f }, { "tpDriveDb", 0.0f }, { "outputDb", -0.5f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecLeadClear", "Lead Close and Clear", "Vocals",
              "Light 100 Hz cleanup with 10 kHz presence shoulder for crisp diction without sibilance.",
              "", { { "lfHz", 5.0f }, { "lfBoost", 0.0f }, { "lfAtten", 0.8f }, { "hfKHz", 4.0f }, { "hfBoost", 1.4f }, { "hfAtten", 0.3f }, { "tpDriveDb", 0.0f }, { "outputDb", -0.5f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecHarmonyBack", "Harmony Behind Lead", "Vocals",
              "Tucks 100 Hz low end and 8 kHz top edge so backing vocals sit cleanly behind the lead.",
              "", { { "lfHz", 5.0f }, { "lfBoost", 0.0f }, { "lfAtten", 1.5f }, { "hfKHz", 3.0f }, { "hfBoost", 0.0f }, { "hfAtten", 1.0f }, { "tpDriveDb", 0.0f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecAcousticDetail", "Acoustic Finger Detail", "Guitar",
              "5 kHz pick presence with slight high attenuation to avoid brittle string edges.",
              "", { { "lfHz", 5.0f }, { "lfBoost", 0.4f }, { "lfAtten", 1.0f }, { "hfKHz", 2.0f }, { "hfBoost", 1.2f }, { "hfAtten", 0.4f }, { "tpDriveDb", 0.0f }, { "outputDb", -0.5f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecBassRound", "Bass Round Notes", "Bass",
              "70 Hz simultaneous boost/atten with +1 dB TP line-amp warmth for focused low notes.",
              "", { { "lfHz", 4.0f }, { "lfBoost", 2.0f }, { "lfAtten", 1.0f }, { "hfKHz", 2.0f }, { "hfBoost", 0.0f }, { "hfAtten", 0.8f }, { "tpDriveDb", 1.0f }, { "outputDb", -2.0f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecSnareDriven", "Snare Driven Edge", "Drums",
              "5 kHz crack plus +3 dB TP Drive line-amp saturation with matched output trim.",
              "", { { "lfHz", 5.0f }, { "lfBoost", 0.8f }, { "lfAtten", 0.0f }, { "hfKHz", 2.0f }, { "hfBoost", 1.5f }, { "hfAtten", 0.4f }, { "tpDriveDb", 3.0f }, { "outputDb", -4.0f } },
              std::nullopt, "", 0.0f },
            { "mrPoorManTecMasterAir", "Master Gentle Air", "Master",
              "Conservative 10 kHz top-end lift (0.4) for subtle mastering polish.",
              "", { { "lfHz", 1.0f }, { "lfBoost", 0.0f }, { "lfAtten", 0.0f }, { "hfKHz", 4.0f }, { "hfBoost", 0.4f }, { "hfAtten", 0.0f }, { "tpDriveDb", 0.0f }, { "outputDb", -0.3f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrSolidEqPresets {
            { "mrSolidEqSnarePunch", "Snare Punch (Black)", "Drums",
              "Tight Black-curve 200 Hz shell body, 450 Hz ring cut, and 5 kHz snap with +4 dB Drive.",
              "", { { "mode", 1.0f }, { "hpfHz", 90.0f }, { "lpfHz", 20000.0f }, { "lfGain", 3.5f }, { "lfFreq", 200.0f }, { "lfBell", 1.0f }, { "lmfGain", -3.0f }, { "lmfFreq", 480.0f }, { "lmfQ", 1.8f }, { "hmfGain", 4.0f }, { "hmfFreq", 4800.0f }, { "hmfQ", 1.2f }, { "hfGain", 2.0f }, { "hfFreq", 10000.0f }, { "hfBell", 0.0f }, { "driveDb", 4.0f }, { "outputDb", -1.5f }, { "oversample", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrSolidEqVocalAir", "Vocal Presence (Brown)", "Vocals",
              "Smooth Brown-curve 100 Hz HPF, gentle low-mid tidy, 3.2 kHz presence, and 12 kHz air.",
              "", { { "mode", 0.0f }, { "hpfHz", 95.0f }, { "lpfHz", 20000.0f }, { "lfGain", 0.0f }, { "lfFreq", 80.0f }, { "lfBell", 0.0f }, { "lmfGain", -2.5f }, { "lmfFreq", 320.0f }, { "lmfQ", 1.2f }, { "hmfGain", 2.8f }, { "hmfFreq", 3200.0f }, { "hmfQ", 0.9f }, { "hfGain", 2.5f }, { "hfFreq", 12000.0f }, { "hfBell", 0.0f }, { "driveDb", 2.0f }, { "outputDb", 0.0f }, { "oversample", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrSolidEqKickSubClick", "Kick Sub & Click (Black)", "Drums",
              "Focused 60 Hz Bell weight, deep 380 Hz boxiness scoop, and crisp 4 kHz beater attack.",
              "", { { "mode", 1.0f }, { "hpfHz", 30.0f }, { "lpfHz", 16000.0f }, { "lfGain", 4.5f }, { "lfFreq", 62.0f }, { "lfBell", 1.0f }, { "lmfGain", -5.0f }, { "lmfFreq", 380.0f }, { "lmfQ", 1.6f }, { "hmfGain", 3.5f }, { "hmfFreq", 4000.0f }, { "hmfQ", 1.5f }, { "hfGain", 0.0f }, { "hfFreq", 10000.0f }, { "hfBell", 0.0f }, { "driveDb", 3.0f }, { "outputDb", -1.5f }, { "oversample", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrSolidEqAcousticClarity", "Acoustic Clarity (Brown)", "Guitar",
              "110 Hz HPF, warm 280 Hz tuck, and silky Brown-curve high shelf for crisp strumming.",
              "", { { "mode", 0.0f }, { "hpfHz", 110.0f }, { "lpfHz", 20000.0f }, { "lfGain", 0.0f }, { "lfFreq", 80.0f }, { "lfBell", 0.0f }, { "lmfGain", -2.8f }, { "lmfFreq", 280.0f }, { "lmfQ", 1.1f }, { "hmfGain", 1.5f }, { "hmfFreq", 4200.0f }, { "hmfQ", 0.9f }, { "hfGain", 3.0f }, { "hfFreq", 11000.0f }, { "hfBell", 0.0f }, { "driveDb", 0.0f }, { "outputDb", 0.0f }, { "oversample", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrSolidEqDrumBusSheen", "Drum Bus Console Sheen", "Bus",
              "Broad Brown-curve console smile with 4x OS active for open, uncramped cymbal shimmer.",
              "", { { "mode", 0.0f }, { "hpfHz", 28.0f }, { "lpfHz", 20000.0f }, { "lfGain", 2.0f }, { "lfFreq", 75.0f }, { "lfBell", 0.0f }, { "lmfGain", -1.5f }, { "lmfFreq", 400.0f }, { "lmfQ", 0.9f }, { "hmfGain", 1.2f }, { "hmfFreq", 3000.0f }, { "hmfQ", 0.8f }, { "hfGain", 2.2f }, { "hfFreq", 12000.0f }, { "hfBell", 0.0f }, { "driveDb", 3.5f }, { "outputDb", -1.0f }, { "oversample", 1.0f } },
              std::nullopt, "", 0.0f },
            { "mrSolidEqGuitarBite", "Electric Guitar Bite", "Guitar",
              "Tight HPF/LPF framing with 2.4 kHz Black-curve forward bite that sits cleanly in dense mixes.",
              "", { { "mode", 1.0f }, { "hpfHz", 100.0f }, { "lpfHz", 9500.0f }, { "lfGain", 0.0f }, { "lfFreq", 120.0f }, { "lfBell", 0.0f }, { "lmfGain", -2.0f }, { "lmfFreq", 350.0f }, { "lmfQ", 1.4f }, { "hmfGain", 3.0f }, { "hmfFreq", 2400.0f }, { "hmfQ", 1.3f }, { "hfGain", 0.0f }, { "hfFreq", 8000.0f }, { "hfBell", 0.0f }, { "driveDb", 2.5f }, { "outputDb", -0.5f }, { "oversample", 0.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> mrTapePresets {
            { "mrTapeMaster30", "Mastering 30 IPS Clean", "Master",
              "High-headroom 30 IPS half-inch tape polish with subtle 120 Hz head bump and open highs.",
              "", { { "speed", 2.0f }, { "driveDb", 2.5f }, { "bumpDb", 0.8f }, { "hfRollHz", 19000.0f }, { "wowFlutter", 0.0f }, { "noiseOn", 0.0f }, { "mix", 1.0f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrTapeMixBus15", "Mix Bus 15 IPS Glue", "Bus",
              "Classic 15 IPS studio glue smoothing harsh transients while adding warm low-end weight.",
              "", { { "speed", 1.0f }, { "driveDb", 5.5f }, { "bumpDb", 1.6f }, { "hfRollHz", 16000.0f }, { "wowFlutter", 0.0f }, { "noiseOn", 0.0f }, { "mix", 1.0f }, { "outputDb", -0.5f } },
              std::nullopt, "", 0.0f },
            { "mrTapeDrumBusHot", "Drum Bus Hot 15 IPS", "Drums",
              "Pushes snare and kick transients into warm magnetic saturation for cohesive drum punch.",
              "", { { "speed", 1.0f }, { "driveDb", 11.0f }, { "bumpDb", 2.8f }, { "hfRollHz", 14500.0f }, { "wowFlutter", 0.0f }, { "noiseOn", 0.0f }, { "mix", 1.0f }, { "outputDb", -1.5f } },
              std::nullopt, "", 0.0f },
            { "mrTapeLoFi75", "Warm Lo-Fi 7.5 IPS", "Keys",
              "7.5 IPS deep 55 Hz bump, soft top end, and subtle deterministic wow/flutter nostalgia.",
              "", { { "speed", 0.0f }, { "driveDb", 9.0f }, { "bumpDb", 3.2f }, { "hfRollHz", 9500.0f }, { "wowFlutter", 0.32f }, { "noiseOn", 1.0f }, { "mix", 1.0f }, { "outputDb", -1.0f } },
              std::nullopt, "", 0.0f },
            { "mrTapeVocalSatin", "Vocal Satin Sheen", "Vocals",
              "Gentle 15 IPS tape compression that rounds spiky sibilants without dulling presence.",
              "", { { "speed", 1.0f }, { "driveDb", 6.5f }, { "bumpDb", 0.6f }, { "hfRollHz", 16500.0f }, { "wowFlutter", 0.0f }, { "noiseOn", 0.0f }, { "mix", 0.75f }, { "outputDb", 0.0f } },
              std::nullopt, "", 0.0f },
            { "mrTapeParallelCrunch", "Parallel Tape Crunch", "Bass",
              "Heavy +18 dB tape drive blended 45% in parallel for thick harmonic sustain with dry punch.",
              "", { { "speed", 0.0f }, { "driveDb", 18.0f }, { "bumpDb", 2.4f }, { "hfRollHz", 12000.0f }, { "wowFlutter", 0.0f }, { "noiseOn", 0.0f }, { "mix", 0.45f }, { "outputDb", -1.0f } },
              std::nullopt, "", 0.0f },
        };

        const std::vector<BuiltInPreset> none;
    }

    const std::vector<BuiltInPreset>& builtInPresets (EffectType type)
    {
        switch (type)
        {
            case EffectType::fetCompressor: return fetPresets;
            case EffectType::optoLeveler:   return optoPresets;
            case EffectType::spaceReverb:   return spacePresets;
            case EffectType::echoDelay:     return echoPresets;
            case EffectType::mrToneEq:      return mrTonePresets;
            case EffectType::mrTuner:       return mrTunerPresets;
            case EffectType::mrUtility:     return mrUtilityPresets;
            case EffectType::mrGlue:        return mrGluePresets;
            case EffectType::mrMultiComp:   return mrMultiCompPresets;
            case EffectType::mrDoubler:     return mrDoublerPresets;
            case EffectType::mrAutoPitch:   return mrAutoPitchPresets;
            case EffectType::mrDenoise:     return mrDenoisePresets;
            case EffectType::mrFlanger:     return mrFlangerPresets;
            case EffectType::mrTremolo:     return mrTremoloPresets;
            case EffectType::mrAmp:         return mrAmpPresets;
            case EffectType::mrToneShaper:  return mrToneShaperPresets;
            case EffectType::mrPoorManTec:  return mrPoorManTecPresets;
            case EffectType::mrSolidEq:     return mrSolidEqPresets;
            case EffectType::mrTape:        return mrTapePresets;
            default:                        return none;
        }
    }

    const BuiltInPreset* findBuiltInPreset (std::string_view id, EffectType* typeOut)
    {
        for (auto type : allEffectTypes)
            for (const auto& preset : builtInPresets (type))
                if (preset.id == id)
                {
                    if (typeOut != nullptr)
                        *typeOut = type;
                    return &preset;
                }
        return nullptr;
    }

    std::vector<float> valuesFor (EffectType type, const BuiltInPreset& preset)
    {
        const auto& specs = paramSpecs (type);
        std::vector<float> values;
        values.reserve (specs.size());
        for (const auto& spec : specs)
            values.push_back (spec.defaultValue);
        for (const auto& [id, value] : preset.params)
        {
            const int index = paramIndex (type, id);
            if (index >= 0)
                values[(size_t) index] = std::clamp (value, specs[(size_t) index].min, specs[(size_t) index].max);
        }
        return values;
    }
}
