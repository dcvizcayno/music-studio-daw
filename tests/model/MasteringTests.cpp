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

TEST_CASE ("Master gain is one number over the limiter and the fader", "[mastering][gain]")
{
    using namespace ms::model;
    Project p;
    std::string why;
    CHECK (mastering::masterGainDb (p) == 0.0f);

    // Turning down needs no limiter, only the fader.
    REQUIRE (mastering::setMasterGainDb (p, -6.0f, why));
    CHECK (p.mixer.front().effects.empty());
    CHECK (std::abs (p.mixer.front().volume - 0.5012f) < 0.001f);
    CHECK (std::abs (mastering::masterGainDb (p) + 6.0f) < 0.01f);

    // Turning up adds a limiter, so peaks stay held, and puts the fader back at 0 dB.
    REQUIRE (mastering::setMasterGainDb (p, 4.5f, why));
    REQUIRE (p.mixer.front().effects.size() == 1);
    CHECK (p.mixer.front().effects.front().type == "limiter");
    CHECK (p.mixer.front().effects.front().params.at ("gain") == 4.5f);
    CHECK (p.mixer.front().volume == 1.0f);
    CHECK (std::abs (mastering::masterGainDb (p) - 4.5f) < 0.01f);

    // Back down: the limiter's input goes to 0, and the range holds.
    REQUIRE (mastering::setMasterGainDb (p, -100.0f, why));
    CHECK (p.mixer.front().effects.front().params.at ("gain") == 0.0f);
    CHECK (std::abs (mastering::masterGainDb (p) - mastering::minMasterGainDb) < 0.01f);
}

TEST_CASE ("A bypassed limiter is switched back on rather than doubled", "[mastering][gain]")
{
    using namespace ms::model;
    Project p;
    std::string why;
    const auto limiter = p.addEffect (0, "limiter");
    p.findEffect (limiter)->bypassed = true;
    p.findEffect (limiter)->params["ceiling"] = -0.3f;
    const auto eq = p.addEffect (0, "eq");
    REQUIRE (eq != invalidId);
    REQUIRE (mastering::prepareLimiter (p, -1.0f, why));
    REQUIRE (p.mixer.front().effects.size() == 2);
    CHECK (p.mixer.front().effects.back().id == limiter);          // last, after the EQ
    CHECK_FALSE (p.mixer.front().effects.back().bypassed);
    CHECK (p.mixer.front().effects.back().params.at ("ceiling") == -1.0f);

    // A stricter ceiling of the user's own stays.
    p.findEffect (limiter)->params["ceiling"] = -2.0f;
    REQUIRE (mastering::prepareLimiter (p, -1.0f, why));
    CHECK (p.findEffect (limiter)->params.at ("ceiling") == -2.0f);
}

TEST_CASE ("Master gain is refused, in words, where it could not hold", "[mastering][gain]")
{
    using namespace ms::model;
    std::string why;
    {
        Project p;
        p.mixer.front().effectsOn = false;
        CHECK_FALSE (mastering::setMasterGainDb (p, 3.0f, why));
        CHECK_FALSE (why.empty());
        CHECK (p.mixer.front().effects.empty());
    }
    {
        Project p;
        AutomationLane lane;
        lane.target = AutomationTarget::volume;
        lane.channel = 0;
        lane.points.push_back ({});
        p.automation.push_back (lane);
        CHECK_FALSE (mastering::setMasterGainDb (p, 3.0f, why));
        CHECK_FALSE (why.empty());
        p.automation.back().enabled = false;
        CHECK (mastering::setMasterGainDb (p, 3.0f, why));
    }
    {
        Project p;
        while (p.addEffect (0, "eq") != invalidId) {}
        const auto count = p.mixer.front().effects.size();
        CHECK_FALSE (mastering::prepareLimiter (p, -1.0f, why));
        CHECK_FALSE (why.empty());
        CHECK (p.mixer.front().effects.size() == count);
        CHECK (mastering::setMasterGainDb (p, -3.0f, why));   // down still works without one
    }
}
