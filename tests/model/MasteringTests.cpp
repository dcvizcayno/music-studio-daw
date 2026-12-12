#include <ms/model/Mastering.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace ms::model;
using namespace ms::model::mastering;

namespace
{
    const Check& find (const std::vector<Check>& list, const std::string& id)
    {
        const auto it = std::find_if (list.begin(), list.end(), [&] (const Check& c) { return c.id == id; });
        REQUIRE (it != list.end());
        return *it;
    }

    Project songWithMaster()
    {
        Project p;
        p.mixer.resize (4);
        p.mixer[0].name = "Master";
        p.mixer[1].name = "Lead Vox";
        p.mixer[2].name = "Bass";
        p.mixer[3].name = "Keys";
        return p;
    }

    Measure goodMeasure()
    {
        Measure m;
        m.valid = true;
        m.integratedLufs = -14.2f;
        m.truePeakDbtp = -1.1f;
        m.preMasterPeakDbfs = -5.0f;
        m.lowMonoShare = 0.96f;
        m.monoLossDb = 1.2f;
        m.endLevelDbfs = -90.0f;
        return m;
    }
}

TEST_CASE ("Master checks: song-only checks work before measuring", "[mastering]")
{
    auto p = songWithMaster();
    const auto none = checks (p, Measure {}, -14.0f, -1.0f);
    CHECK (find (none, "limiter").status == Status::fail);
    CHECK (find (none, "headroom").status == Status::notMeasured);
    CHECK (find (none, "loudness").status == Status::notMeasured);
    CHECK (find (none, "systems").status == Status::manual);

    Effect limiter;
    limiter.type = "limiter";
    Effect eq;
    eq.type = "eq";
    p.mixer[0].effects = { limiter, eq };
    CHECK (find (checks (p, Measure {}, -14.0f, -1.0f), "limiter").status == Status::warn);
    p.mixer[0].effects.back().bypassed = true;   // a bypassed effect after the limiter does not count
    CHECK (find (checks (p, Measure {}, -14.0f, -1.0f), "limiter").status == Status::ok);
    p.mixer[0].effects = { eq, limiter };
    CHECK (find (checks (p, Measure {}, -14.0f, -1.0f), "limiter").status == Status::ok);

    // Checks come in step order.
    const auto list = checks (p, Measure {}, -14.0f, -1.0f);
    const std::vector<std::string> order { "correct", "limit", "measure", "verify" };
    size_t at = 0;
    for (const auto& c : list)
    {
        while (at < order.size() && order[at] != c.step)
            ++at;
        REQUIRE (at < order.size());
    }
}

TEST_CASE ("Master checks read the measured numbers", "[mastering]")
{
    const auto p = songWithMaster();
    auto m = goodMeasure();
    auto list = checks (p, m, -14.0f, -1.0f);
    for (const auto* id : { "headroom", "lowMono", "truePeak", "loudness", "mono", "ending" })
        CHECK (find (list, id).status == Status::ok);

    m.preMasterPeakDbfs = -1.5f;
    m.lowMonoShare = 0.8f;
    m.truePeakDbtp = -0.4f;
    m.integratedLufs = -9.0f;
    m.monoLossDb = 4.5f;
    m.endLevelDbfs = -30.0f;
    list = checks (p, m, -14.0f, -1.0f);
    for (const auto* id : { "headroom", "lowMono", "truePeak", "loudness", "mono", "ending" })
        CHECK (find (list, id).status == Status::warn);

    m.preMasterPeakDbfs = 0.3f;
    m.lowMonoShare = 0.5f;
    m.truePeakDbtp = 0.2f;
    m.monoLossDb = 8.0f;
    list = checks (p, m, -14.0f, -1.0f);
    for (const auto* id : { "headroom", "lowMono", "truePeak", "mono" })
        CHECK (find (list, id).status == Status::fail);
    CHECK (find (list, "loudness").detail.find ("louder") != std::string::npos);
}

TEST_CASE ("Reference playback is matched to the master's loudness", "[mastering]")
{
    Measure master = goodMeasure(), ref = goodMeasure();
    ref.integratedLufs = -9.2f;
    CHECK (matchGainDb (master, ref) == -5.0f);
    ref.integratedLufs = -40.0f;
    CHECK (matchGainDb (master, ref) == 12.0f);   // clamped
    CHECK (matchGainDb (master, Measure {}) == 0.0f);
}

TEST_CASE ("Versions mute or keep the vocal channels", "[mastering]")
{
    auto p = songWithMaster();
    Track vox, bass;
    vox.name = "Verse vocal";
    vox.mixerChannel = 1;
    bass.name = "Bass";
    bass.mixerChannel = 2;
    p.tracks = { vox, bass };

    std::string why;
    auto main = p;
    REQUIRE (makeVersion (main, Version::main, why));
    CHECK (main.mixer == p.mixer);
    CHECK (main.tracks.size() == p.tracks.size());
    CHECK_FALSE (main.tracks[0].muted);

    auto inst = p;
    REQUIRE (makeVersion (inst, Version::instrumental, why));
    CHECK (inst.mixer[1].muted);
    CHECK_FALSE (inst.mixer[2].muted);

    auto acap = p;
    REQUIRE (makeVersion (acap, Version::acappella, why));
    CHECK (acap.mixer[1].solo);
    CHECK_FALSE (acap.mixer[2].solo);
    CHECK_FALSE (acap.mixer[3].solo);

    // A role set by hand counts; with no vocals at all the vocal versions are refused.
    auto none = p;
    none.mixer[1].name = "Pad";
    none.mixer[1].role = "pad";
    none.tracks[0].name = "Pad";
    CHECK_FALSE (makeVersion (none, Version::instrumental, why));
    CHECK_FALSE (why.empty());
    none.mixer[3].role = "backingVocal";
    CHECK (makeVersion (none, Version::instrumental, why));
    CHECK (none.mixer[3].muted);

    // A vocal track straight to the master: muted for the instrumental, kept for the a cappella.
    auto direct = songWithMaster();
    direct.mixer[1].name = "Synth";
    Track lead, keys;
    lead.name = "Lead vocal";
    lead.mixerChannel = 0;
    keys.name = "Keys";
    keys.mixerChannel = 0;
    direct.tracks = { lead, keys };
    auto di = direct;
    REQUIRE (makeVersion (di, Version::instrumental, why));
    CHECK (di.tracks[0].muted);
    CHECK_FALSE (di.tracks[1].muted);
    auto da = direct;
    REQUIRE (makeVersion (da, Version::acappella, why));
    CHECK_FALSE (da.tracks[0].muted);
    CHECK (da.tracks[1].muted);
}

TEST_CASE ("Seven bands cover the audible range in order", "[mastering]")
{
    const auto& b = bands();
    CHECK (b.front().lowHz == 20.0);
    CHECK (b.back().highHz == 20000.0);
    for (size_t i = 1; i < b.size(); ++i)
        CHECK (b[i].lowHz == b[i - 1].highHz);
    CHECK (versions().size() == 4);
}
