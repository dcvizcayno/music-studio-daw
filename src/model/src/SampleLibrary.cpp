#include "ms/model/SampleLibrary.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ms::model::samples
{
    namespace
    {
        constexpr double twoPi = 6.283185307179586;

        struct CategoryInfo
        {
            Category category;
            const char* id;
            const char* display;
        };

        const std::vector<CategoryInfo>& infos()
        {
            static const std::vector<CategoryInfo> list {
                { Category::kick, "kick", "Kicks" }, { Category::snare, "snare", "Snares" },
                { Category::clap, "clap", "Claps" }, { Category::closedHat, "closedHat", "Closed hats" },
                { Category::openHat, "openHat", "Open hats" }, { Category::tom, "tom", "Toms" },
                { Category::cymbal, "cymbal", "Cymbals" }, { Category::ride, "ride", "Rides" },
                { Category::cowbell, "cowbell", "Cowbells" }, { Category::percussion, "percussion", "Percussion" },
                { Category::loop, "loop", "Loops" }, { Category::other, "other", "Unsorted" } };
            return list;
        }

        bool has (const std::vector<std::string>& w, std::initializer_list<const char*> any)
        {
            for (const auto* a : any)
                if (std::find (w.begin(), w.end(), a) != w.end())
                    return true;
            return false;
        }

        bool hasPrefix (const std::vector<std::string>& w, std::initializer_list<const char*> any)
        {
            for (const auto& word : w)
                for (const auto* a : any)
                    if (word.rfind (a, 0) == 0)
                        return true;
            return false;
        }

        bool looksLikeTempo (const std::vector<std::string>& w)
        {
            // "120bpm" splits into "120", "bpm".
            return has (w, { "bpm" });
        }

        std::optional<Category> fromWords (const std::vector<std::string>& w)
        {
            if (w.empty())
                return std::nullopt;
            if (has (w, { "loop", "loops", "break", "breaks", "breakbeat" }) || looksLikeTempo (w))
                return Category::loop;
            const bool hat = has (w, { "hat", "hats", "hh", "hihat", "hihats", "chh", "ohh", "oh", "ch" })
                          || (has (w, { "hi" }) && has (w, { "hat" }));
            if (hat || has (w, { "ohh" }))
            {
                if (has (w, { "open", "ohh", "oh", "op" }))
                    return Category::openHat;
                return Category::closedHat;
            }
            if (has (w, { "ride", "rides" }))
                return Category::ride;
            if (has (w, { "crash", "crashes", "cymbal", "cymbals", "cym", "splash", "china" }))
                return Category::cymbal;
            if (has (w, { "cowbell", "cowbells", "cow", "bell" }))
                return Category::cowbell;
            if (has (w, { "clap", "claps", "clp", "snap", "snaps" }))
                return Category::clap;
            if (has (w, { "snare", "snares", "snr", "sd", "rimshot", "rim" }))
                return Category::snare;
            if (has (w, { "kick", "kicks", "kik", "kck", "bd", "bassdrum" }) || (has (w, { "bass" }) && has (w, { "drum" })))
                return Category::kick;
            if (has (w, { "tom", "toms", "floortom" }))
                return Category::tom;
            if (has (w, { "perc", "percs", "percussion", "shaker", "shakers", "conga", "congas", "bongo", "bongos",
                          "tamb", "tambourine", "clave", "claves", "guiro", "triangle", "block", "timbale", "timbales",
                          "cabasa", "agogo", "maraca", "maracas", "djembe", "woodblock" }))
                return Category::percussion;
            return std::nullopt;
        }

        std::string fileNameOf (const std::string& path)
        {
            const auto slash = path.find_last_of ("/\\");
            auto name = slash == std::string::npos ? path : path.substr (slash + 1);
            if (const auto dot = name.find_last_of ('.'); dot != std::string::npos && dot > 0)
                name.resize (dot);
            return name;
        }

        /** Two one-pole low-passes in a row. */
        struct LowPass
        {
            double a = 0.0, y1 = 0.0, y2 = 0.0;
            LowPass (double hz, double sr) : a (1.0 - std::exp (-twoPi * hz / sr)) {}
            double operator() (double x) noexcept
            {
                y1 += a * (x - y1);
                y2 += a * (y1 - y2);
                return y2;
            }
        };

        /** One-pole high-pass, run twice. */
        struct HighPass2
        {
            double a = 0.0, lp1 = 0.0, lp2 = 0.0;
            HighPass2 (double hz, double sr) : a (1.0 - std::exp (-twoPi * hz / sr)) {}
            double operator() (double x) noexcept
            {
                lp1 += a * (x - lp1);
                const double h1 = x - lp1;
                lp2 += a * (h1 - lp2);
                return h1 - lp2;
            }
        };

        bool containsAny (const std::vector<std::string>& styles, const char* s)
        {
            return std::find (styles.begin(), styles.end(), s) != styles.end();
        }

        void addOnce (std::vector<std::string>& styles, const char* s)
        {
            if (! containsAny (styles, s))
                styles.emplace_back (s);
        }
    }

    const std::vector<Category>& allCategories()
    {
        static const std::vector<Category> list = []
        {
            std::vector<Category> out;
            for (const auto& i : infos())
                out.push_back (i.category);
            return out;
        }();
        return list;
    }

    const char* toString (Category c) noexcept
    {
        for (const auto& i : infos())
            if (i.category == c)
                return i.id;
        return "other";
    }

    std::optional<Category> categoryFromString (const std::string& s) noexcept
    {
        for (const auto& i : infos())
            if (s == i.id)
                return i.category;
        return std::nullopt;
    }

    const char* displayName (Category c) noexcept
    {
        for (const auto& i : infos())
            if (i.category == c)
                return i.display;
        return "Unsorted";
    }

    const char* toString (Source s) noexcept
    {
        return s == Source::name ? "name" : s == Source::user ? "user" : "sound";
    }

    Source sourceFromString (const std::string& s) noexcept
    {
        return s == "name" ? Source::name : s == "user" ? Source::user : Source::sound;
    }

    std::vector<std::string> words (const std::string& name)
    {
        std::vector<std::string> out;
        std::string current;
        auto flush = [&]
        {
            if (! current.empty())
                out.push_back (current);
            current.clear();
        };
        char previous = 0;
        for (const char raw : name)
        {
            const auto c = static_cast<unsigned char> (raw);
            if (! std::isalnum (c))
            {
                flush();
                previous = 0;
                continue;
            }
            const bool split = previous != 0
                && ((std::isdigit (c) != 0) != (std::isdigit (static_cast<unsigned char> (previous)) != 0)
                    || (std::isupper (c) != 0 && std::islower (static_cast<unsigned char> (previous)) != 0));
            if (split)
                flush();
            current.push_back (static_cast<char> (std::tolower (c)));
            previous = raw;
        }
        flush();
        return out;
    }

    std::optional<Category> categoryFromName (const std::string& path)
    {
        if (const auto c = fromWords (words (fileNameOf (path))))
            return c;
        // Folders, nearest first.
        std::string rest = path;
        for (int level = 0; level < 3; ++level)
        {
            const auto slash = rest.find_last_of ("/\\");
            if (slash == std::string::npos)
                break;
            rest.resize (slash);
            const auto folderSlash = rest.find_last_of ("/\\");
            const auto folder = folderSlash == std::string::npos ? rest : rest.substr (folderSlash + 1);
            if (const auto c = fromWords (words (folder)))
                return c;
        }
        return std::nullopt;
    }

    Features analyse (const float* mono, int numSamples, double sr, double totalSec)
    {
        Features f;
        if (mono == nullptr || numSamples <= 0 || sr <= 0.0)
            return f;
        const auto n = static_cast<size_t> (numSamples);
        f.lengthSec = totalSec > 0.0 ? totalSec : static_cast<double> (numSamples) / sr;

        // Envelope: fast attack, 20 ms release.
        std::vector<double> env (n);
        const double att = 1.0 - std::exp (-1.0 / (0.0005 * sr));
        const double rel = 1.0 - std::exp (-1.0 / (0.020 * sr));
        double e = 0.0, peak = 0.0;
        size_t peakAt = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double x = std::abs (static_cast<double> (mono[i]));
            e += (x > e ? att : rel) * (x - e);
            env[i] = e;
            if (e > peak)
            {
                peak = e;
                peakAt = i;
            }
        }
        if (peak < 1.0e-5)
            return f;

        // Where the sound starts: first point above -40 dB of the peak.
        size_t start = 0;
        while (start < peakAt && env[start] < peak * 0.01)
            ++start;
        // Attack: until half the peak, which noise reaches at once and a fade-in (brushes) does not.
        size_t half = start;
        while (half < peakAt && env[half] < peak * 0.5)
            ++half;
        f.attackSec = static_cast<double> (half - start) / sr;

        const double floor30 = peak * std::pow (10.0, -30.0 / 20.0);
        size_t end = peakAt;
        while (end < n && env[end] > floor30)
            ++end;
        f.decaySec = static_cast<double> (end - peakAt) / sr;
        if (end >= n && totalSec > static_cast<double> (numSamples) / sr)
            f.decaySec = totalSec - static_cast<double> (peakAt) / sr;

        // Energy split over the sounding part (gain-invariant ratios across five frequency bands).
        LowPass low (150.0, sr), lp600 (600.0, sr), lp2500 (2500.0, sr), lp5000 (5000.0, sr);
        HighPass2 high (5000.0, sr), click (3000.0, sr);
        double total = 0.0, lowE = 0.0, lowMidE = 0.0, midE = 0.0, highMidE = 0.0, highE = 0.0;
        double clickTotal = 0.0, clickHigh = 0.0, activePeak = 0.0;
        int crossings = 0;
        float last = 0.0f;
        const size_t activeEnd = std::max (end, start + 1);
        const size_t clickEnd = std::min (n, start + static_cast<size_t> (0.010 * sr));
        for (size_t i = 0; i < n; ++i)
        {
            const double x = mono[i];
            const double l = low (x);
            const double b600 = lp600 (x);
            const double b2500 = lp2500 (x);
            const double b5000 = lp5000 (x);
            const double lm = b600 - l;
            const double m = b2500 - b600;
            const double hm = b5000 - b2500;
            const double h = high (x), c = click (x);
            if (i >= start && i < activeEnd)
            {
                total += x * x;
                activePeak = std::max (activePeak, std::abs (x));
                if ((mono[i] >= 0.0f) != (last >= 0.0f))
                    ++crossings;
                last = mono[i];
                lowE += l * l;
                lowMidE += lm * lm;
                midE += m * m;
                highMidE += hm * hm;
                highE += h * h;
            }
            if (i >= start && i < clickEnd)
            {
                clickTotal += x * x;
                clickHigh += c * c;
            }
        }
        if (total > 0.0)
        {
            f.lowRatio = std::clamp (lowE / total, 0.0, 1.0);
            f.lowMidRatio = std::clamp (lowMidE / total, 0.0, 1.0);
            f.midRatio = std::clamp (midE / total, 0.0, 1.0);
            f.highMidRatio = std::clamp (highMidE / total, 0.0, 1.0);
            f.highRatio = std::clamp (highE / total, 0.0, 1.0);
            const double rms = std::sqrt (total / static_cast<double> (activeEnd - start));
            if (rms > 1.0e-12 && activePeak > 1.0e-12)
                f.crestDb = std::clamp (20.0 * std::log10 (activePeak / rms), 0.0, 40.0);
        }
        if (end > start)
            f.brightHz = 0.5 * static_cast<double> (crossings) * sr / static_cast<double> (end - start);
        if (clickTotal > 0.0)
            f.clickRatio = std::clamp (clickHigh / clickTotal, 0.0, 1.0);

        // Pitch: normalised autocorrelation of 100 ms starting 80 ms after the peak, 30 to 1200 Hz.
        {
            // Late enough for a kick's pitch drop to settle.
            const auto from = peakAt + static_cast<size_t> (0.080 * sr);
            const auto len = static_cast<size_t> (0.100 * sr);
            const auto minLag = static_cast<size_t> (sr / 1200.0);
            const auto maxLag = static_cast<size_t> (sr / 30.0);
            if (from + len + maxLag < n && minLag >= 1)
            {
                std::vector<double> r (maxLag + 2, 0.0);
                double e0 = 0.0;
                for (size_t i = 0; i < len; ++i)
                    e0 += static_cast<double> (mono[from + i]) * mono[from + i];
                for (size_t lag = minLag; lag <= maxLag + 1; ++lag)
                {
                    double num = 0.0, e1 = 0.0;
                    for (size_t i = 0; i < len; ++i)
                    {
                        const double b = mono[from + i + lag];
                        num += static_cast<double> (mono[from + i]) * b;
                        e1 += b * b;
                    }
                    r[lag] = (e0 > 0.0 && e1 > 0.0) ? num / std::sqrt (e0 * e1) : 0.0;
                }
                // The first lag that reaches 0.75 of the strongest peak, so octaves below are not taken.
                double best = 0.0;
                for (size_t lag = minLag + 1; lag <= maxLag; ++lag)
                    best = std::max (best, r[lag]);
                if (best > 0.7)
                    for (size_t lag = minLag + 1; lag <= maxLag; ++lag)
                        if (r[lag] >= best * 0.92 && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1])
                        {
                            const double a = r[lag - 1], b = r[lag], c = r[lag + 1];
                            const double denom = a - 2.0 * b + c;
                            const double shift = std::abs (denom) > 1.0e-12 ? 0.5 * (a - c) / denom : 0.0;
                            f.pitchHz = sr / (static_cast<double> (lag) + std::clamp (shift, -0.5, 0.5));
                            break;
                        }
            }
        }

        // Hits: sliding RMS; a hit is a rise by `rise` above the lowest point since the sound last fell
        // back (to half its top), louder than -30 dB of the peak, `refractorySec` after the last hit.
        auto countHits = [&] (const std::vector<float>& x, size_t from, size_t to, double windowSec, double hopSec,
                              double refractorySec, double rise)
        {
            const auto window = std::max<size_t> (1, static_cast<size_t> (windowSec * sr));
            const auto hop = std::max<size_t> (1, static_cast<size_t> (hopSec * sr));
            const double loudEnough = peak * 0.0316;
            double lowest = 0.0, top = 0.0, lastHit = -1.0;   // silence before the file
            bool armed = true;
            int hits = 0;
            for (size_t i = from; i + window <= to; i += hop)
            {
                double sum = 0.0;
                for (size_t j = i; j < i + window; ++j)
                    sum += static_cast<double> (x[j]) * x[j];
                const double rms = std::sqrt (sum / static_cast<double> (window)) * 1.4142;
                const double t = static_cast<double> (i) / sr;
                if (armed)
                {
                    lowest = std::min (lowest, rms);
                    if (rms > lowest * rise && rms > loudEnough && (lastHit < 0.0 || t - lastHit >= refractorySec))
                    {
                        ++hits;
                        lastHit = t;
                        armed = false;
                        top = rms;
                    }
                }
                else
                {
                    top = std::max (top, rms);
                    if (rms < top * 0.5)
                    {
                        armed = true;
                        lowest = rms;
                    }
                }
            }
            return hits;
        };
        // Claps: 3 ms windows above 500 Hz, so a kick's low cycles do not look like bursts.
        std::vector<float> highs (n), whole (mono, mono + n);
        HighPass2 burstFilter (500.0, sr);
        for (size_t i = 0; i < n; ++i)
            highs[i] = static_cast<float> (burstFilter (mono[i]));
        f.earlyBursts = countHits (highs, start, std::min (n, start + static_cast<size_t> (0.060 * sr)), 0.003, 0.001, 0.008, 2.0);
        f.onsets = countHits (whole, 0, n, 0.010, 0.005, 0.08, 2.8);
        return f;
    }

    Category categoryFromSound (const Features& f)
    {
        if (f.lengthSec <= 0.0)
            return Category::other;
        if (f.lengthSec > 1.5 && f.onsets >= 4)
            return Category::loop;
        if (f.earlyBursts >= 3 && f.lowRatio < 0.3 && f.brightHz < 9000.0)
            return Category::clap;
        if (f.lowRatio > 0.45 || (f.brightHz < 400.0 && f.lowRatio > 0.2))
            return (f.pitchHz > 90.0 && f.lowRatio < 0.7 && f.decaySec > 0.2) ? Category::tom : Category::kick;
        if (f.brightHz > 9000.0 && f.highRatio > 0.12)
        {
            if (f.decaySec < 0.18)
                return Category::closedHat;
            if (f.decaySec > 1.2)
                return f.pitchHz > 0.0 ? Category::ride : Category::cymbal;
            return Category::openHat;
        }
        if (f.pitchHz >= 450.0 && f.pitchHz <= 1200.0 && f.decaySec < 0.8)
            return Category::cowbell;
        if (f.pitchHz >= 60.0 && f.pitchHz < 450.0 && f.decaySec > 0.2 && f.highRatio < 0.08)
            return Category::tom;
        if (f.lowRatio < 0.35 && f.decaySec > 0.04 && f.decaySec < 0.8 && f.highRatio > 0.03)
            return Category::snare;
        return Category::percussion;
    }

    std::vector<std::string> kickStyles (const Features& f, const std::string& path)
    {
        std::vector<std::string> styles;
        const auto w = words (fileNameOf (path));
        if (has (w, { "808", "sub", "boom" })) addOnce (styles, "808");
        if (has (w, { "909" })) addOnce (styles, "909");
        if (has (w, { "tight", "short", "dry" })) addOnce (styles, "tight");
        if (has (w, { "vintage", "old", "lofi", "vinyl", "dusty" })) addOnce (styles, "vintage");
        if (has (w, { "click", "clicky", "punch" })) addOnce (styles, "clicky");
        if (f.lengthSec <= 0.0)
            return styles;
        const bool deepAndLong = f.decaySec > 0.6 && (f.pitchHz <= 0.0 || f.pitchHz < 75.0) && f.lowRatio > 0.6;
        if (deepAndLong) addOnce (styles, "808");
        if (f.decaySec < 0.2) addOnce (styles, "tight");
        if (f.clickRatio > 0.35) addOnce (styles, "clicky");
        if (f.clickRatio < 0.02 && f.highRatio < 0.01 && f.attackSec > 0.004) addOnce (styles, "vintage");
        if (! deepAndLong && ! containsAny (styles, "vintage") && f.clickRatio > 0.1 && f.decaySec >= 0.2 && f.decaySec <= 0.6)
            addOnce (styles, "909");
        return styles;
    }

    std::vector<std::string> snareStyles (const Features& f, const std::string& path)
    {
        std::vector<std::string> styles;
        const auto w = words (fileNameOf (path));
        if (has (w, { "rim", "rimshot", "stick", "sidestick" })) addOnce (styles, "rim");
        if (hasPrefix (w, { "brush" })) addOnce (styles, "brush");
        if (has (w, { "clap", "claps" })) addOnce (styles, "clap");
        if (has (w, { "tight", "short", "crisp" })) addOnce (styles, "tight");
        if (has (w, { "fat", "big", "phat", "wide" })) addOnce (styles, "fat");
        if (f.lengthSec <= 0.0)
            return styles;
        if (f.attackSec > 0.01 && f.pitchHz <= 0.0) addOnce (styles, "brush");
        if (f.earlyBursts >= 3) addOnce (styles, "clap");
        if (f.decaySec < 0.12 && f.pitchHz > 300.0) addOnce (styles, "rim");
        else if (f.decaySec < 0.18) addOnce (styles, "tight");
        else if (f.decaySec > 0.35) addOnce (styles, "fat");
        return styles;
    }

    std::string styleName (const std::string& tag)
    {
        if (tag == "808") return "808 sub";
        if (tag == "909") return "909 electronic";
        if (tag == "clap") return "Clap layer";
        if (tag.empty()) return {};
        auto out = tag;
        out[0] = static_cast<char> (std::toupper (static_cast<unsigned char> (out[0])));
        return out;
    }

    int keyFromHz (double hz) noexcept
    {
        if (hz < 20.0)
            return -1;
        return static_cast<int> (std::lround (69.0 + 12.0 * std::log2 (hz / 440.0)));
    }

    void classify (Entry& e, const Features& f)
    {
        e.lengthSec = f.lengthSec;
        if (e.analysed && f.lengthSec > 0.0)
            e.features = f;
        else
            e.features.reset();
        if (e.source != Source::user)
        {
            if (const auto byName = categoryFromName (e.path))
            {
                e.category = *byName;
                e.source = Source::name;
            }
            else
            {
                e.category = e.analysed ? categoryFromSound (f) : Category::other;
                e.source = Source::sound;
            }
        }
        e.styles.clear();
        if (e.category == Category::kick)
            e.styles = kickStyles (f, e.path);
        else if (e.category == Category::snare)
            e.styles = snareStyles (f, e.path);
        e.rootKey = (e.category == Category::kick || e.category == Category::tom) && f.pitchHz > 0.0 ? keyFromHz (f.pitchHz) : -1;
    }

    void correct (Entry& e, Category c)
    {
        e.category = c;
        e.source = Source::user;
        if (c != Category::kick && c != Category::snare)
            e.styles.clear();
        if (c != Category::kick && c != Category::tom)
            e.rootKey = -1;
    }

    bool Features::operator== (const Features& o) const noexcept
    {
        auto near = [] (double a, double b) noexcept
        {
            return std::abs (a - b) <= 1.0e-9 * std::max (1.0, std::max (std::abs (a), std::abs (b)));
        };
        return near (lengthSec, o.lengthSec) && near (attackSec, o.attackSec) && near (decaySec, o.decaySec)
            && near (lowRatio, o.lowRatio) && near (lowMidRatio, o.lowMidRatio) && near (midRatio, o.midRatio)
            && near (highMidRatio, o.highMidRatio) && near (highRatio, o.highRatio) && near (clickRatio, o.clickRatio)
            && near (brightHz, o.brightHz) && near (pitchHz, o.pitchHz) && near (crestDb, o.crestDb)
            && earlyBursts == o.earlyBursts && onsets == o.onsets;
    }

    double similarityScore (const Features& a, const Features& b) noexcept
    {
        if (a.lengthSec <= 0.0 || b.lengthSec <= 0.0)
            return 0.0;

        auto sq = [] (double x) noexcept { return x * x; };
        auto logDiff = [] (double va, double vb, double floorVal, double spanOctaves) noexcept
        {
            const double la = std::log2 (std::max (va, 0.0) + floorVal);
            const double lb = std::log2 (std::max (vb, 0.0) + floorVal);
            return (la - lb) / spanOctaves;
        };

        // 5-band spectral energy distribution via Hellinger distance (bounded, smooth, gain-invariant).
        const double ba[5] = { std::max (0.0, a.lowRatio), std::max (0.0, a.lowMidRatio),
                               std::max (0.0, a.midRatio), std::max (0.0, a.highMidRatio),
                               std::max (0.0, a.highRatio) };
        const double bb[5] = { std::max (0.0, b.lowRatio), std::max (0.0, b.lowMidRatio),
                               std::max (0.0, b.midRatio), std::max (0.0, b.highMidRatio),
                               std::max (0.0, b.highRatio) };
        const double sumA = ba[0] + ba[1] + ba[2] + ba[3] + ba[4];
        const double sumB = bb[0] + bb[1] + bb[2] + bb[3] + bb[4];
        double bandDistSq = 0.0;
        if (sumA > 1.0e-9 && sumB > 1.0e-9)
        {
            for (int i = 0; i < 5; ++i)
                bandDistSq += sq (std::sqrt (ba[i] / sumA) - std::sqrt (bb[i] / sumB));
            bandDistSq *= 0.5;   // Hellinger^2 in [0, 1]
        }

        const double brightD = logDiff (a.brightHz, b.brightHz, 60.0, 3.0);
        const double attackD = logDiff (a.attackSec, b.attackSec, 0.001, 3.5);
        const double decayD = logDiff (a.decaySec, b.decaySec, 0.02, 3.0);
        const double lengthD = logDiff (a.lengthSec, b.lengthSec, 0.05, 3.0);
        const double clickD = std::clamp (a.clickRatio, 0.0, 1.0) - std::clamp (b.clickRatio, 0.0, 1.0);
        const double crestD = (a.crestDb - b.crestDb) / 14.0;
        const double burstD = (std::min (a.earlyBursts, 6) - std::min (b.earlyBursts, 6)) / 6.0;
        const double onsetD = (std::min (a.onsets, 8) - std::min (b.onsets, 8)) / 8.0;

        double pitchD = 0.0;
        if (a.pitchHz > 20.0 && b.pitchHz > 20.0)
            pitchD = std::clamp (std::abs (std::log2 (a.pitchHz / b.pitchHz)) / 2.0, 0.0, 1.5);
        else if ((a.pitchHz > 20.0) != (b.pitchHz > 20.0))
            pitchD = 0.45;

        const double weightedSq = 4.2 * bandDistSq
                                + 1.8 * sq (brightD)
                                + 1.0 * sq (attackD)
                                + 1.4 * sq (decayD)
                                + 0.6 * sq (lengthD)
                                + 1.0 * sq (clickD)
                                + 0.6 * sq (crestD)
                                + 0.5 * sq (burstD)
                                + 0.9 * sq (onsetD)
                                + 0.5 * sq (pitchD);

        const double score = std::exp (-0.85 * weightedSq);
        return std::isfinite (score) ? std::clamp (score, 0.0, 1.0) : 0.0;
    }

    std::vector<SimilarMatch> findSimilar (const Features& target,
                                           const std::vector<Entry>& entries,
                                           const std::string& excludePath,
                                           const SimilarOptions& options)
    {
        std::vector<SimilarMatch> out;
        if (target.lengthSec <= 0.0 || options.maxResults <= 0)
            return out;

        out.reserve (entries.size());
        for (const auto& e : entries)
        {
            if (! e.analysed || ! e.features.has_value())
                continue;
            if (! excludePath.empty() && e.path == excludePath)
                continue;
            if (options.categoryFilter.has_value() && e.category != *options.categoryFilter)
                continue;

            const double s = similarityScore (target, *e.features);
            if (s < options.minScore)
                continue;

            SimilarMatch m;
            m.path = e.path;
            m.category = e.category;
            m.score = s;
            m.lengthSec = e.lengthSec;
            m.styles = e.styles;
            m.rootKey = e.rootKey;
            out.push_back (std::move (m));
        }

        std::sort (out.begin(), out.end(), [] (const SimilarMatch& a, const SimilarMatch& b)
        {
            if (std::abs (a.score - b.score) > 1.0e-12)
                return a.score > b.score;
            return a.path < b.path;
        });

        if (static_cast<int> (out.size()) > options.maxResults)
            out.resize (static_cast<size_t> (options.maxResults));
        return out;
    }
}
