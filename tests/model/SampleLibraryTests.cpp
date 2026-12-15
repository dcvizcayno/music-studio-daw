#include <ms/model/DrumStyles.h>
#include <ms/model/SampleLibrary.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <random>

using namespace ms::model;
using samples::Category;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double twoPi = 6.283185307179586;

    std::vector<float> render (double seconds, auto&& fn)
    {
        std::vector<float> out (static_cast<size_t> (seconds * sr));
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = static_cast<float> (fn (static_cast<double> (i) / sr));
        return out;
    }

    samples::Features featuresOf (const std::vector<float>& a) { return samples::analyse (a.data(), static_cast<int> (a.size()), sr); }

    std::vector<float> kick (double baseHz, double decay, double click, double seconds, double sweepRate = 30.0)
    {
        double phase = 0.0;
        std::mt19937 rng (1);
        std::uniform_real_distribution<double> noise (-1.0, 1.0);
        return render (seconds, [&] (double t)
        {
            phase += twoPi * (baseHz + 110.0 * std::exp (-t * sweepRate)) / sr;
            return 0.9 * std::sin (phase) * std::exp (-t * decay) + click * noise (rng) * std::exp (-t * 500.0);
        });
    }

    /** White noise through a one-pole filter pair: high-passed above `hz` when `highPass`. */
    std::vector<float> noiseHit (double hz, bool highPass, double decay, double seconds, double tone = 0.0, double toneLevel = 0.0)
    {
        std::mt19937 rng (2);
        std::uniform_real_distribution<double> noise (-1.0, 1.0);
        const double a = 1.0 - std::exp (-twoPi * hz / sr);
        double lp1 = 0.0, lp2 = 0.0, phase = 0.0;
        return render (seconds, [&] (double t)
        {
            const double x = noise (rng);
            lp1 += a * (x - lp1);
            double y = x - lp1;
            lp2 += a * (y - lp2);
            y = highPass ? y - lp2 : lp2;
            phase += twoPi * tone / sr;
            return (0.7 * y + toneLevel * std::sin (phase)) * std::exp (-t * decay);
        });
    }

    /** White noise through a state variable band-pass (like the built-in clap). */
    std::vector<float> bandNoise (double hz, double q, double seconds)
    {
        std::mt19937 rng (3);
        std::uniform_real_distribution<double> noise (-1.0, 1.0);
        const double g = std::tan (3.141592653589793 * hz / sr), k = 1.0 / q;
        const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        double ic1 = 0.0, ic2 = 0.0;
        return render (seconds, [&] (double)
        {
            const double v3 = noise (rng) - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0 * v1 - ic1;
            ic2 = 2.0 * v2 - ic2;
            return 1.6 * v1;
        });
    }
}

TEST_CASE ("Drum styles: standard is the original voice and unknown ids fall back to it", "[samples]")
{
    const auto k = drums::kickVoice ("standard");
    CHECK (k.baseHz == 48.0f);
    CHECK (k.sweepHz == 120.0f);
    CHECK (k.decay == 6.5f);
    CHECK (k.length == 0.9f);
    CHECK (drums::kickVoice ("keys").baseHz == k.baseHz);   // older songs store "keys" on drums
    const auto s = drums::snareVoice ("whatever");
    CHECK (s.toneHz == 190.0f);
    CHECK (s.noiseHz == 1800.0f);
    CHECK (s.clapLayer == 0.0f);

    CHECK (drums::kickVoice ("808").length > k.length);
    CHECK (drums::kickVoice ("tight").length < k.length);
    CHECK (drums::snareVoice ("brush").toneLevel == 0.0f);
    CHECK (drums::snareVoice ("clap").clapLayer > 0.0f);

    CHECK (drums::stylesFor (InstrumentKind::kick).size() == 6);
    CHECK (drums::stylesFor (InstrumentKind::snare).size() == 6);
    CHECK (drums::stylesFor (InstrumentKind::hat).size() == 3);
    CHECK (drums::stylesFor (InstrumentKind::clap).empty());
    CHECK (drums::findStyle (InstrumentKind::kick, "909") != nullptr);
    CHECK (drums::findStyle (InstrumentKind::snare, "909") == nullptr);
}

TEST_CASE ("Sample library: names sort files, the file name first, then its folders", "[samples]")
{
    using samples::categoryFromName;
    CHECK (samples::words ("OpenHat_808-03") == std::vector<std::string> { "open", "hat", "808", "03" });
    CHECK (categoryFromName ("Kick 01.wav") == Category::kick);
    CHECK (categoryFromName ("BD_808_long.wav") == Category::kick);
    CHECK (categoryFromName ("SNR tight.wav") == Category::snare);
    CHECK (categoryFromName ("Rimshot 2.wav") == Category::snare);
    CHECK (categoryFromName ("Clap_layered.aif") == Category::clap);
    CHECK (categoryFromName ("HH closed 1.wav") == Category::closedHat);
    CHECK (categoryFromName ("OpenHat 2.wav") == Category::openHat);
    CHECK (categoryFromName ("OHH long.wav") == Category::openHat);
    CHECK (categoryFromName ("Ride bell.wav") == Category::ride);
    CHECK (categoryFromName ("Crash 16in.wav") == Category::cymbal);
    CHECK (categoryFromName ("Cowbell.wav") == Category::cowbell);
    CHECK (categoryFromName ("Floor Tom.wav") == Category::tom);
    CHECK (categoryFromName ("Shaker 3.wav") == Category::percussion);
    CHECK (categoryFromName ("Funk break 98bpm.wav") == Category::loop);
    CHECK (categoryFromName ("Kick loop.wav") == Category::loop);
    CHECK (categoryFromName ("Bottom.wav") == std::nullopt);   // "tom" inside a word is not a tom
    CHECK (categoryFromName ("/samples/Kicks/hit 01.wav") == Category::kick);
    CHECK (categoryFromName ("C:\\Packs\\Snares\\Acoustic\\take 3.wav") == Category::snare);
    CHECK (categoryFromName ("/a/b/c/d/Kicks/e/f/g/hit.wav") == std::nullopt);   // more than three folders up
    CHECK (categoryFromName ("Vocal chop.wav") == std::nullopt);
}

TEST_CASE ("Sample library: the sound sorts unnamed one-shots", "[samples]")
{
    using samples::categoryFromSound;
    const auto deep = featuresOf (kick (50.0, 7.0, 0.2, 0.8));
    CHECK (deep.lowRatio > 0.45);
    CHECK (categoryFromSound (deep) == Category::kick);

    const auto hat = featuresOf (noiseHit (7000.0, true, 40.0, 0.4));
    CHECK (hat.brightHz > 9000.0);
    CHECK (categoryFromSound (hat) == Category::closedHat);

    const auto open = featuresOf (noiseHit (7000.0, true, 6.0, 1.2));
    CHECK (categoryFromSound (open) == Category::openHat);

    const auto snare = featuresOf (noiseHit (1500.0, true, 14.0, 0.5, 190.0, 0.4));
    CHECK (categoryFromSound (snare) == Category::snare);

    // Three bursts 11 ms apart: a clap.
    auto clapNoise = bandNoise (1300.0, 2.2, 0.4);
    for (size_t i = 0; i < clapNoise.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        double env = 0.0;
        for (double b : { 0.0, 0.011, 0.022 })
            if (t >= b)
                env = std::max (env, std::exp (-(t - b) * 140.0));
        if (t >= 0.022)
            env = std::max (env, 0.6 * std::exp (-(t - 0.022) * 16.0));
        clapNoise[i] *= static_cast<float> (env);
    }
    const auto clap = featuresOf (clapNoise);
    CHECK (clap.earlyBursts >= 3);
    CHECK (categoryFromSound (clap) == Category::clap);

    double phase = 0.0;
    const auto bell = featuresOf (render (0.5, [&] (double t) { phase += twoPi * 560.0 / sr; return 0.8 * std::sin (phase) * std::exp (-t * 9.0); }));
    CHECK_THAT (bell.pitchHz, Catch::Matchers::WithinAbs (560.0, 5.0));
    CHECK (categoryFromSound (bell) == Category::cowbell);

    // Four kicks in two seconds: a loop.
    const auto one = kick (50.0, 9.0, 0.2, 0.5);
    std::vector<float> loop (static_cast<size_t> (2.0 * sr), 0.0f);
    for (int beat = 0; beat < 4; ++beat)
        for (size_t i = 0; i < one.size(); ++i)
            loop[static_cast<size_t> (beat) * one.size() + i] += one[i];
    const auto loopF = featuresOf (loop);
    CHECK (loopF.onsets >= 4);
    CHECK (categoryFromSound (loopF) == Category::loop);

    CHECK (categoryFromSound ({}) == Category::other);
}

TEST_CASE ("Sample library: kick and snare styles and root keys", "[samples]")
{
    const auto boom = featuresOf (kick (49.0, 1.6, 0.02, 2.0, 60.0));
    const auto boomStyles = samples::kickStyles (boom, "hit.wav");
    CHECK (std::find (boomStyles.begin(), boomStyles.end(), "808") != boomStyles.end());
    CHECK_THAT (boom.pitchHz, Catch::Matchers::WithinAbs (49.0, 1.5));
    CHECK (samples::keyFromHz (49.0) == 31);   // G1 in scientific pitch

    const auto shortKick = featuresOf (kick (60.0, 30.0, 0.3, 0.4));
    const auto shortStyles = samples::kickStyles (shortKick, "hit.wav");
    CHECK (std::find (shortStyles.begin(), shortStyles.end(), "tight") != shortStyles.end());

    CHECK (samples::kickStyles ({}, "Kick 909 bright.wav") == std::vector<std::string> { "909" });
    CHECK (samples::snareStyles ({}, "Snare brushes 2.wav") == std::vector<std::string> { "brush" });
    CHECK (samples::snareStyles ({}, "Rimshot.wav") == std::vector<std::string> { "rim" });
    CHECK (samples::styleName ("808") == "808 sub");
    CHECK (samples::styleName ("fat") == "Fat");

    samples::Entry e;
    e.path = "/p/Kicks/hit.wav";
    e.analysed = true;
    samples::classify (e, boom);
    CHECK (e.category == Category::kick);
    CHECK (e.source == samples::Source::name);
    CHECK (e.rootKey == 31);
    CHECK (! e.styles.empty());

    // A correction wins over the name and survives the next classify.
    samples::correct (e, Category::tom);
    CHECK (e.source == samples::Source::user);
    CHECK (e.styles.empty());
    samples::classify (e, boom);
    CHECK (e.category == Category::tom);

    samples::Entry unread;
    unread.path = "/p/mystery.wav";
    samples::classify (unread, {});
    CHECK (unread.category == Category::other);
}

TEST_CASE ("Sample library: category ids round-trip", "[samples]")
{
    for (const auto c : samples::allCategories())
        CHECK (samples::categoryFromString (samples::toString (c)) == c);
    CHECK (samples::allCategories().back() == Category::other);
    CHECK (samples::sourceFromString ("user") == samples::Source::user);
    CHECK (samples::sourceFromString ("??") == samples::Source::sound);
}

TEST_CASE ("Sample library: F08 gain-scaled snares outrank kicks and cymbals regardless of filenames", "[samples][f08]")
{
    const auto baseSnare = noiseHit (1500.0, true, 14.0, 0.5, 190.0, 0.4);
    auto scaledDown = baseSnare;
    auto scaledUp = baseSnare;
    const float downGain = static_cast<float> (std::pow (10.0, -9.0 / 20.0));
    const float upGain = static_cast<float> (std::pow (10.0, 3.0 / 20.0));
    for (auto& s : scaledDown) s *= downGain;
    for (auto& s : scaledUp) s *= upGain;

    const auto fTarget = featuresOf (baseSnare);
    const auto fQuietSnare = featuresOf (scaledDown);
    const auto fLoudSnare = featuresOf (scaledUp);
    const auto fKick = featuresOf (kick (50.0, 7.0, 0.2, 0.8));
    const auto fCymbal = featuresOf (noiseHit (7500.0, true, 3.5, 1.4));

    // Strictly gain-invariant descriptors and similarity scores.
    CHECK (samples::similarityScore (fTarget, fQuietSnare) > 0.99);
    CHECK (samples::similarityScore (fTarget, fLoudSnare) > 0.99);
    CHECK (samples::similarityScore (fTarget, fQuietSnare) > samples::similarityScore (fTarget, fKick) + 0.2);
    CHECK (samples::similarityScore (fTarget, fQuietSnare) > samples::similarityScore (fTarget, fCymbal) + 0.2);

    auto makeEntry = [] (const std::string& randomPath, const samples::Features& f)
    {
        samples::Entry e;
        e.path = randomPath;
        e.analysed = true;
        samples::classify (e, f);
        return e;
    };

    // Randomized filenames with zero category hints.
    std::vector<samples::Entry> library {
        makeEntry ("/tmp/x7q9_alpha.wav", fTarget),
        makeEntry ("/tmp/m2p4_beta.wav", fKick),
        makeEntry ("/tmp/z8k1_gamma.wav", fQuietSnare),
        makeEntry ("/tmp/q3r5_delta.wav", fCymbal),
        makeEntry ("/tmp/w9t2_epsilon.wav", fLoudSnare)
    };

    const auto ranked = samples::findSimilar (fTarget, library, "/tmp/x7q9_alpha.wav");
    REQUIRE (ranked.size() == 4);
    // Both gain-scaled snare copies rank #1 and #2 ahead of kick and cymbal.
    const bool topTwoAreSnares =
        ((ranked[0].path == "/tmp/z8k1_gamma.wav" && ranked[1].path == "/tmp/w9t2_epsilon.wav")
         || (ranked[0].path == "/tmp/w9t2_epsilon.wav" && ranked[1].path == "/tmp/z8k1_gamma.wav"));
    CHECK (topTwoAreSnares);
    CHECK (ranked[0].score > 0.99);
    CHECK (ranked[1].score > 0.99);
    CHECK (ranked[1].score > ranked[2].score);

    // Category filter returns only matching category.
    samples::SimilarOptions onlyKicks;
    onlyKicks.categoryFilter = Category::kick;
    const auto kicks = samples::findSimilar (fTarget, library, "/tmp/x7q9_alpha.wav", onlyKicks);
    REQUIRE (kicks.size() == 1);
    CHECK (kicks[0].path == "/tmp/m2p4_beta.wav");

    // Large library (1,000 entries) ranks deterministically and enforces maxResults.
    std::vector<samples::Entry> largeLib;
    largeLib.reserve (1000);
    for (int i = 0; i < 1000; ++i)
    {
        samples::Features f = (i == 777) ? fQuietSnare : (i % 2 == 0 ? fKick : fCymbal);
        f.brightHz += static_cast<double> (i % 17) * 5.0;
        samples::Entry e;
        e.path = "/pool/snd_" + std::to_string (i) + ".wav";
        e.analysed = true;
        samples::classify (e, f);
        largeLib.push_back (std::move (e));
    }
    samples::SimilarOptions top25;
    top25.maxResults = 25;
    const auto largeRanked = samples::findSimilar (fTarget, largeLib, {}, top25);
    REQUIRE (largeRanked.size() == 25);
    CHECK (largeRanked[0].path == "/pool/snd_777.wav");
    CHECK (largeRanked[0].score > 0.95);
    for (size_t i = 1; i < largeRanked.size(); ++i)
        CHECK (largeRanked[i - 1].score >= largeRanked[i].score);
}
