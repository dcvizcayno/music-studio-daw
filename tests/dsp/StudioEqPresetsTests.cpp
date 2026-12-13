#include <ms/dsp/StudioEqPresets.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    studioEq::Settings settingsOf (const studioEq::Preset& p, float output = 0.0f)
    {
        return studioEq::Settings::fromValues (studioEq::valuesFor (p, output));
    }
}

TEST_CASE ("Studio EQ presets: twenty-three, unique ids, known groups, every band fits", "[dsp][studioEq][presets]")
{
    const auto& list = studioEq::presets();
    REQUIRE (list.size() == 23);
    std::set<std::string> ids, names;
    const auto& groups = studioEq::presetGroups();
    for (const auto& p : list)
    {
        INFO (p.name);
        CHECK (ids.insert (p.id).second);
        CHECK (names.insert (p.name).second);
        CHECK (std::find (groups.begin(), groups.end(), p.group) != groups.end());
        CHECK_FALSE (p.description.empty());
        CHECK (studioEq::findPreset (p.id) == &p);

        int bells = 0;
        const auto s = settingsOf (p);
        int freeUsed = 0;
        for (const auto& b : p.bands)
        {
            using K = studioEq::PresetBandKind;
            if (b.needsFreeBand())
            {
                // Mid, side, hits and tails go on free bands in order (ADR-0108).
                REQUIRE (freeUsed < studioEq::freeBandCount);
                const auto& f = s.free[static_cast<size_t> (freeUsed++)];
                CHECK (f.freq == Approx (b.hz));
                CHECK (f.place == b.place);
                CHECK (f.timing == b.timing);
                CHECK (f.active());
                if (b.kind == K::bell || b.kind == K::lowShelf || b.kind == K::highShelf)
                    CHECK (f.gain == Approx (b.db));
                continue;
            }
            switch (b.kind)
            {
                case K::bell: ++bells; break;
                case K::lowCut: CHECK (s.lowCut == Approx (b.hz)); break;
                case K::highCut: CHECK (s.highCut == Approx (b.hz)); break;
                case K::lowShelf: CHECK (s.freq[0] == Approx (b.hz)); CHECK (s.gain[0] == Approx (b.db)); break;
                case K::highShelf: CHECK (s.freq[6] == Approx (b.hz)); CHECK (s.gain[6] == Approx (b.db)); break;
                case K::dynamic: CHECK (s.dynFreq == Approx (b.hz)); CHECK (s.dynRange == Approx (b.db)); break;
            }
        }
        CHECK (bells <= studioEq::bandCount - 2);
        // Every bell lands on a band with its own frequency, gain and Q, untouched by range clamps.
        for (const auto& b : p.bands)
            if (b.kind == studioEq::PresetBandKind::bell && ! b.needsFreeBand())
            {
                bool found = false;
                for (int band = 1; band < studioEq::bandCount - 1; ++band)
                    found = found || (std::abs (s.freq[static_cast<size_t> (band)] - b.hz) < 0.01f
                                      && std::abs (s.gain[static_cast<size_t> (band)] - b.db) < 0.01f
                                      && std::abs (s.q[static_cast<size_t> (band)] - b.q) < 0.01f);
                CHECK (found);
            }
    }
    CHECK (studioEq::findPreset ("no-such-preset") == nullptr);
}

TEST_CASE ("A Studio EQ preset starts from defaults and keeps the output level", "[dsp][studioEq][presets]")
{
    const auto* sheen = studioEq::findPreset ("sheen");
    REQUIRE (sheen != nullptr);
    const auto s = settingsOf (*sheen, -3.0f);
    CHECK (s.outputDb == Approx (-3.0f));
    CHECK_FALSE (s.lowCutOn());
    CHECK_FALSE (s.highCutOn());
    CHECK_FALSE (s.dynamicOn());
    CHECK (s.gain[0] == Approx (0.0f));
    // Sheen: about +2 dB of air at 16 kHz, nearly flat at 1 kHz (the curve includes the output level).
    CHECK (studioEq::responseDb (s, 16000.0) + 3.0f == Approx (2.0f).margin (0.6f));
    CHECK (std::abs (studioEq::responseDb (s, 1000.0) + 3.0f) < 0.3f);
}

TEST_CASE ("Studio EQ presets draw the curves they describe", "[dsp][studioEq][presets]")
{
    const auto bass = settingsOf (*studioEq::findPreset ("bass-boost"));
    CHECK (studioEq::responseDb (bass, 60.0) > 3.0f);
    CHECK (studioEq::responseDb (bass, 400.0) < -1.5f);

    const auto clear = settingsOf (*studioEq::findPreset ("clear-bass"));
    CHECK (clear.steep);
    CHECK (studioEq::responseDb (clear, 10.0) < -20.0f);   // rumble gone

    const auto vintage = settingsOf (*studioEq::findPreset ("vintage-midrange"));
    CHECK (vintage.highCutOn());
    CHECK_FALSE (vintage.steep);
    CHECK (studioEq::responseDb (vintage, 19000.0) < -1.0f);

    // Subtle Midrange: its 2.5 kHz band only moves when loud, so at rest the curve is the 800 Hz lift.
    const auto subtle = settingsOf (*studioEq::findPreset ("subtle-midrange"));
    CHECK (subtle.dynamicOn());
    CHECK (subtle.dynRange == Approx (-2.0f));
    CHECK (studioEq::responseDb (subtle, 800.0) == Approx (0.8f).margin (0.1f));
    CHECK (studioEq::dynamicGainFor (subtle, -6.0f) < 0.0f);
}

TEST_CASE ("Studio EQ presets: mid and side, hits and tails", "[dsp][studioEq][presets]")
{
    const auto* tight = studioEq::findPreset ("tight-bass");
    REQUIRE (tight != nullptr);
    const auto s = settingsOf (*tight);
    CHECK (s.free[2].shape == studioEq::Shape::lowCut);
    CHECK (s.free[2].place == studioEq::Place::side);
    CHECK (studioEq::cutSlopes[s.free[2].slope] == 24);
    CHECK (s.lowCut == Approx (studioEq::cutOffLowHz));   // the stereo low cut stays off

    const auto* kick = studioEq::findPreset ("kick-thump");
    REQUIRE (kick != nullptr);
    const auto k = settingsOf (*kick);
    CHECK (k.free[0].timing == studioEq::Timing::hits);
    CHECK (k.free[0].gain == Approx (5.0f));
    for (int b = 0; b < studioEq::bandCount; ++b)
        CHECK (k.gain[static_cast<size_t> (b)] == 0.0f);
    const auto groups = studioEq::presetGroups();
    CHECK (std::find (groups.begin(), groups.end(), "Hits and tails") != groups.end());
}
