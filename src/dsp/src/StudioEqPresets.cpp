#include <ms/dsp/StudioEqPresets.h>

#include <algorithm>

namespace ms::dsp::studioEq
{
    namespace
    {
        using K = PresetBandKind;

        PresetBand lc (float hz, float slope) { return { K::lowCut, hz, 0.0f, slope }; }
        PresetBand hc (float hz, float slope) { return { K::highCut, hz, 0.0f, slope }; }
        PresetBand ls (float hz, float db) { return { K::lowShelf, hz, db, 0.7f }; }
        PresetBand hs (float hz, float db) { return { K::highShelf, hz, db, 0.7f }; }
        PresetBand bell (float hz, float db, float q) { return { K::bell, hz, db, q }; }
        PresetBand dyn (float hz, float range, float q) { return { K::dynamic, hz, range, q }; }
        PresetBand mid (PresetBand b) { b.place = Place::mid; return b; }
        PresetBand side (PresetBand b) { b.place = Place::side; return b; }
        PresetBand hits (PresetBand b) { b.timing = Timing::hits; return b; }
        PresetBand tails (PresetBand b) { b.timing = Timing::tails; return b; }

        std::vector<Preset> makePresets()
        {
            // The 23 curves of the presets plan; the seven Mid and side, Hits and tails ones use free bands (ADR-0108).
            return {
                { "analog-midrange", "Analog Midrange", "Midrange", "Rounded lows, a softer low-mid and a touch of forward presence.",
                  { lc (25, 12), bell (60, 2, 0.7f), bell (180, -1.5f, 1.2f), bell (2500, 1, 0.8f) } },
                { "analog-warm", "Analog Warm", "Character", "A gentle low-mid lift with a softened upper mid, like a warm tape pass.",
                  { bell (90, 1.5f, 0.9f), bell (220, 0.8f, 1), bell (3200, -1, 1.4f) } },
                { "bass-boost", "Bass Boost", "Low end", "Fuller lows and more bite on top, with the boxy range pulled back.",
                  { bell (60, 3, 0.8f), bell (110, 2, 1.8f), bell (400, -2.5f, 1.2f), bell (4000, 1.5f, 0.6f) } },
                { "clear-bass", "Clear Bass", "Low end", "Deep but tidy lows: rumble gone, body kept, a little definition added.",
                  { lc (30, 24), ls (100, 2), bell (300, -1, 1), bell (1500, 0.8f, 1) } },
                { "clear-midrange", "Clear Midrange", "Midrange", "A smooth, wide mid lift for clarity, with the low end eased back.",
                  { ls (80, -1.5f), bell (700, 1, 0.7f), bell (2000, -0.5f, 2), hs (6000, 1) } },
                { "control-low-end", "Control Low End", "Low end", "Rumble cut with a steep filter, punch kept just above it, a little air on top.",
                  { lc (35, 24), bell (70, 1.5f, 1.2f), bell (250, -0.5f, 1), hs (5000, 1.5f) } },
                { "digital-high-end", "Digital High End", "High end", "A clean modern top with a narrow notch for low-mid mud.",
                  { lc (60, 24), bell (450, -2, 2), hs (4000, 1.5f) } },
                { "digital-warm", "Digital Warm", "Character", "Warmth by subtraction: upper-mid edges trimmed, nothing added.",
                  { bell (50, 0.8f, 0.8f), bell (400, -1, 0.8f), bell (2000, -0.8f, 2), bell (5000, -1, 2) } },
                { "gentle-high-end", "Gentle High End", "High end", "A soft lift up top with one harsh spot tamed.",
                  { bell (150, 1, 1.5f), bell (1200, -1.8f, 3), hs (8000, 1) } },
                { "gentle-polish", "Gentle Polish", "Character", "All-round sweetening for a mix bus: sub trimmed, lows warmed, air added.",
                  { lc (25, 12), bell (100, 1.2f, 0.9f), bell (400, -0.8f, 1), hs (10000, 1) } },
                { "lead-vocal", "Lead Vocal", "Instrument", "Two boxy resonances removed and the voice brought forward.",
                  { lc (90, 12), bell (280, -1.5f, 2.5f), bell (480, -1.2f, 3), hs (5000, 1.2f) } },
                { "sheen", "Sheen", "High end", "Silky air above 10 kHz without adding hiss in the presence range.",
                  { hs (10000, 2), bell (4500, -0.5f, 1.5f) } },
                { "subtle-high-end", "Subtle High End", "High end", "A gentle top lift with mud cleared low down.",
                  { lc (30, 24), bell (500, -1.2f, 2.5f), hs (5000, 0.8f) } },
                { "subtle-midrange", "Subtle Midrange", "Midrange", "A light mid lift; the 2.5 kHz band only dips when it gets loud.",
                  { bell (800, 0.8f, 0.7f), dyn (2500, -2, 2) } },
                { "vintage-midrange", "Vintage Midrange", "Character", "Warm, forward mids with an upper edge softened and the top rolled off.",
                  { bell (100, 1, 1), bell (1000, 1.5f, 0.6f), bell (4000, -1.5f, 1.2f), hc (16000, 12) } },
                { "warm-low-and-high-end", "Warm Low and High End", "Character", "A gentle smile: warm lows, a little air, low mids eased.",
                  { ls (90, 1.8f), bell (300, -0.8f, 1), hs (9000, 1.5f) } },
                { "enhance-focus", "Enhance Focus", "Mid and side", "Centre only: body and presence for the middle, sides left alone.",
                  { mid (bell (200, 1, 1.5f)), mid (bell (500, -1.8f, 1.5f)), mid (bell (2500, 0.8f, 0.6f)) } },
                { "rich-midrange", "Rich Midrange", "Mid and side", "A fuller, clearer centre with presence that opens the sides a little.",
                  { mid (bell (120, 1.5f, 1.2f)), mid (bell (600, -2, 1.2f)), mid (bell (3000, 1.2f, 0.7f)), side (hs (4000, 1)) } },
                { "richness-and-depth", "Richness and Depth", "Mid and side", "Deep centre lows and wide, airy sides for depth.",
                  { mid (ls (80, 1.5f)), mid (bell (3000, -1, 1)), side (hs (10000, 1.5f)) } },
                { "tight-bass", "Tight Bass", "Mid and side", "Mono-style lows: side below 120 Hz removed, centre bass firmed up.",
                  { mid (bell (55, 1, 1)), mid (bell (140, -0.8f, 1.2f)), side (lc (120, 24)) } },
                { "kick-thump", "Kick Thump", "Hits and tails", "Hits only: more low thump on each attack, the tail untouched.",
                  { hits (bell (60, 5, 1.4f)) } },
                { "sustained-highs", "Sustained Highs", "Hits and tails", "Opens the top of sustained notes; attacks stay as they are.",
                  { tails (hs (3000, 3)) } },
                { "transient-smile", "Transient Smile", "Hits and tails", "More punch and click on hits only, sustain left smooth.",
                  { hits (ls (80, 2)), hits (hs (6000, 2)) } },
            };
        }
    }

    const std::vector<Preset>& presets()
    {
        static const auto list = makePresets();
        return list;
    }

    const Preset* findPreset (std::string_view id)
    {
        for (const auto& p : presets())
            if (p.id == id)
                return &p;
        return nullptr;
    }

    const std::vector<std::string>& presetGroups()
    {
        static const std::vector<std::string> groups { "Low end", "Midrange", "High end", "Character", "Instrument", "Mid and side", "Hits and tails" };
        return groups;
    }

    std::vector<float> valuesFor (const Preset& p, float keepOutputDb)
    {
        const auto& s = specs();
        std::vector<float> v;
        v.reserve (s.size());
        for (const auto& spec : s)
            v.push_back (spec.defaultValue);
        auto set = [&] (int index, float value)
        {
            if (index >= 0 && static_cast<size_t> (index) < v.size())
                v[static_cast<size_t> (index)] = std::clamp (value, s[static_cast<size_t> (index)].min, s[static_cast<size_t> (index)].max);
        };
        set (outputIndex, keepOutputDb);

        std::vector<PresetBand> bells;
        int nextFree = 0;
        for (const auto& b : p.bands)
        {
            if (b.needsFreeBand())
            {
                if (nextFree >= freeBandCount || b.kind == K::dynamic)
                    continue;   // a preset with more is a mistake the tests catch
                const auto f = nextFree++;
                const auto shape = b.kind == K::lowCut ? Shape::lowCut : b.kind == K::highCut ? Shape::highCut
                                 : b.kind == K::lowShelf ? Shape::lowShelf : b.kind == K::highShelf ? Shape::highShelf : Shape::bell;
                const bool cut = shape == Shape::lowCut || shape == Shape::highCut;
                set (freeShapeIndex (f), static_cast<float> (shape));
                set (freeFreqIndex (f), b.hz);
                set (freeGainIndex (f), cut ? 0.0f : b.db);
                set (freeQIndex (f), cut || shape == Shape::lowShelf || shape == Shape::highShelf ? 1.0f : b.q);
                set (freeSlopeIndex (f), cut ? (b.q >= 48.0f ? 2.0f : b.q >= 24.0f ? 1.0f : 0.0f) : 0.0f);
                set (freePlaceIndex (f), static_cast<float> (b.place));
                set (freeTimingIndex (f), static_cast<float> (b.timing));
                continue;
            }
            switch (b.kind)
            {
                case K::lowCut:    set (lowCutIndex, b.hz);  if (b.q >= 24.0f) set (steepIndex, 1.0f); break;
                case K::highCut:   set (highCutIndex, b.hz); if (b.q >= 24.0f) set (steepIndex, 1.0f); break;
                case K::lowShelf:  set (freqIndex (0), b.hz); set (gainIndex (0), b.db); break;
                case K::highShelf: set (freqIndex (bandCount - 1), b.hz); set (gainIndex (bandCount - 1), b.db); break;
                case K::dynamic:   set (dynFreqIndex, b.hz); set (dynRangeIndex, b.db); set (dynQIndex, b.q); break;
                case K::bell:      bells.push_back (b); break;
            }
        }
        std::sort (bells.begin(), bells.end(), [] (const PresetBand& a, const PresetBand& b) { return a.hz < b.hz; });
        // Five bells at most (bands 2 to 6). A preset with more is a mistake the tests catch.
        for (size_t i = 0; i < bells.size() && i < static_cast<size_t> (bandCount - 2); ++i)
        {
            const auto band = static_cast<int> (i) + 1;
            set (freqIndex (band), bells[i].hz);
            set (gainIndex (band), bells[i].db);
            set (qIndex (band), bells[i].q);
        }
        return v;
    }
}
