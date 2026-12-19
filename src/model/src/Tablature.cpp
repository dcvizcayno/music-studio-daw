#include "ms/model/Tablature.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <sstream>

namespace ms::model::tab
{
    namespace
    {
        constexpr double together = 1.0e-6;   // beats: notes closer than this start together

        struct Option { int string; int fret; };

        // Exhaustive search for a small group (at most the string count, so <= 12 notes).
        struct Search
        {
            const std::vector<std::vector<Option>>& options;
            double handFret;           // previous hand position (fretted notes), < 0 = none yet
            std::vector<int> chosen, best;
            std::vector<bool> used;
            double bestCost = std::numeric_limits<double>::max();
            int visited = 0;

            double cost() const
            {
                int lo = 99, hi = -1;
                double sum = 0.0;
                int fretted = 0;
                for (size_t i = 0; i < chosen.size(); ++i)
                {
                    const auto f = options[i][static_cast<size_t> (chosen[i])].fret;
                    if (f > 0)
                    {
                        lo = std::min (lo, f);
                        hi = std::max (hi, f);
                        sum += f;
                        ++fretted;
                    }
                }
                double c = 0.0;
                if (fretted > 0)
                {
                    const auto span = hi - lo;
                    c += span * 3.0 + (span > 4 ? 100.0 : 0.0);   // a stretch past four frets is a last resort
                    const auto centre = sum / fretted;
                    c += handFret >= 0.0 ? std::abs (centre - handFret) : centre * 0.25;
                }
                return c;
            }

            void run (size_t i)
            {
                if (++visited > 200000)
                    return;
                if (i == options.size())
                {
                    const auto c = cost();
                    if (c < bestCost - 1.0e-9)   // strictly better: the first found (lower strings) wins ties
                    {
                        bestCost = c;
                        best = chosen;
                    }
                    return;
                }
                for (size_t k = 0; k < options[i].size(); ++k)
                {
                    const auto s = static_cast<size_t> (options[i][k].string);
                    if (used[s])
                        continue;
                    used[s] = true;
                    chosen.push_back (static_cast<int> (k));
                    run (i + 1);
                    chosen.pop_back();
                    used[s] = false;
                }
            }
        };
    }

    std::optional<int> fretOn (const fretboard::Tuning& t, int key, int string, int capo, int maxFret) noexcept
    {
        if (string < 0 || string >= t.stringCount())
            return std::nullopt;
        const auto fret = key - t.openMidi[static_cast<size_t> (string)] - std::clamp (capo, 0, fretboard::maxCapo);
        if (fret < 0 || fret > maxFret)
            return std::nullopt;
        return fret;
    }

    int keyForFret (const fretboard::Tuning& t, int string, int fret, int capo, int maxFret) noexcept
    {
        if (fret < 0 || fret > maxFret)
            return -1;
        return fretboard::midiAt (t, string, fret, capo);
    }

    std::vector<Cell> layout (const fretboard::Tuning& t, int capo, const std::vector<Note>& notes, int maxFret)
    {
        std::vector<const Note*> order;
        order.reserve (notes.size());
        for (const auto& n : notes)
            order.push_back (&n);
        std::stable_sort (order.begin(), order.end(), [] (const Note* a, const Note* b)
        {
            if (std::abs (a->startBeat - b->startBeat) > together) return a->startBeat < b->startBeat;
            if (a->key != b->key) return a->key < b->key;
            return a->id < b->id;
        });

        const auto strings = static_cast<size_t> (std::max (0, t.stringCount()));
        std::vector<double> busyUntil (strings, -1.0e9);
        double hand = -1.0;
        std::vector<Cell> out;
        out.reserve (notes.size());

        for (size_t g = 0; g < order.size();)
        {
            size_t end = g + 1;
            while (end < order.size() && std::abs (order[end]->startBeat - order[g]->startBeat) <= together)
                ++end;
            const auto start = order[g]->startBeat;
            std::vector<bool> taken (strings, false);
            for (size_t s = 0; s < strings; ++s)
                taken[s] = busyUntil[s] > start + together;   // still sounding

            std::vector<Cell> group;
            for (size_t i = g; i < end; ++i)
            {
                const auto& n = *order[i];
                Cell c;
                c.note = n.id;
                c.startBeat = n.startBeat;
                c.lengthBeats = n.lengthBeats;
                c.key = n.key;
                c.technique = n.tab;
                group.push_back (c);
            }

            // Pins first, in order; a pin that cannot sound the note, or collides, falls back to auto.
            for (size_t i = 0; i < group.size(); ++i)
            {
                const auto& n = *order[g + i];
                if (n.tabString < 0)
                    continue;
                const auto s = static_cast<int> (n.tabString);
                const auto fret = fretOn (t, n.key, s, capo, maxFret);
                if (fret && ! taken[static_cast<size_t> (s)])
                {
                    group[i].string = s;
                    group[i].fret = *fret;
                    group[i].pinned = true;
                    taken[static_cast<size_t> (s)] = true;
                }
                else
                    group[i].pinInvalid = true;
            }

            // The rest: every free (string, fret) per note, searched together.
            std::vector<size_t> autoIdx;
            std::vector<std::vector<Option>> options;
            for (size_t i = 0; i < group.size(); ++i)
            {
                if (group[i].pinned)
                    continue;
                std::vector<Option> o;
                for (int s = 0; s < static_cast<int> (strings); ++s)
                    if (! taken[static_cast<size_t> (s)])
                        if (const auto f = fretOn (t, group[i].key, s, capo, maxFret))
                            o.push_back ({ s, *f });
                if (o.empty())
                {
                    group[i].unplayable = true;
                    continue;
                }
                autoIdx.push_back (i);
                options.push_back (std::move (o));
            }
            // Too many notes for the free strings: the highest ones (last in order) are flagged in
            // one step, so a pile of simultaneous notes never costs one search per note.
            {
                const auto free = static_cast<size_t> (std::count (taken.begin(), taken.end(), false));
                while (autoIdx.size() > free)
                {
                    group[autoIdx.back()].unplayable = true;
                    autoIdx.pop_back();
                    options.pop_back();
                }
            }
            // At most one retry per string (<= 12), each search capped by its visit budget.
            while (! autoIdx.empty())
            {
                Search search { options, hand, {}, {}, std::vector<bool> (strings, false) };
                search.run (0);
                if (! search.best.empty())
                {
                    for (size_t k = 0; k < autoIdx.size(); ++k)
                    {
                        const auto& o = options[k][static_cast<size_t> (search.best[k])];
                        group[autoIdx[k]].string = o.string;
                        group[autoIdx[k]].fret = o.fret;
                    }
                    break;
                }
                group[autoIdx.back()].unplayable = true;
                autoIdx.pop_back();
                options.pop_back();
            }

            int fretted = 0;
            double sum = 0.0;
            for (auto& c : group)
            {
                if (c.string < 0)
                {
                    c.unplayable = true;
                    c.fret = -1;
                }
                else
                {
                    busyUntil[static_cast<size_t> (c.string)] = std::max (busyUntil[static_cast<size_t> (c.string)], c.startBeat + c.lengthBeats);
                    if (c.fret > 0)
                    {
                        sum += c.fret;
                        ++fretted;
                    }
                }
                out.push_back (c);
            }
            if (fretted > 0)
                hand = sum / fretted;
            g = end;
        }
        return out;
    }

    bool pinString (Note& n, const fretboard::Tuning& t, int capo, int string, int maxFret)
    {
        if (string < 0)
        {
            n.tabString = -1;
            return true;
        }
        if (! fretOn (t, n.key, string, capo, maxFret))
            return false;
        n.tabString = static_cast<std::int8_t> (string);
        return true;
    }

    int dropInvalidPins (std::vector<Note>& notes, const fretboard::Tuning& t, int capo, int maxFret)
    {
        int dropped = 0;
        for (auto& n : notes)
            if (n.tabString >= 0 && ! fretOn (t, n.key, n.tabString, capo, maxFret))
            {
                n.tabString = -1;
                ++dropped;
            }
        return dropped;
    }

    std::vector<Issue> validate (const std::vector<Cell>& cells)
    {
        std::vector<Issue> issues;
        // Neighbours on the same string, in time order.
        std::map<int, std::vector<const Cell*>> byString;
        for (const auto& c : cells)
            if (c.string >= 0)
                byString[c.string].push_back (&c);
        auto neighbour = [&byString] (const Cell& c, int dir) -> const Cell*
        {
            const auto& list = byString[c.string];
            const auto it = std::find (list.begin(), list.end(), &c);
            if (it == list.end())
                return nullptr;
            if (dir < 0)
                return it == list.begin() ? nullptr : *std::prev (it);
            const auto next = std::next (it);
            return next == list.end() ? nullptr : *next;
        };
        for (const auto& c : cells)
        {
            const auto& t = c.technique;
            if (! t.any())
                continue;
            if (c.string < 0)
            {
                issues.push_back ({ c.note, "The note is not playable, so its technique cannot be shown on a string" });
                continue;
            }
            const auto* prev = neighbour (c, -1);
            const auto* next = neighbour (c, 1);
            if (t.has (TabTechnique::hammerOn) && (prev == nullptr || prev->fret >= c.fret))
                issues.push_back ({ c.note, "Hammer-on needs an earlier, lower note on the same string" });
            if (t.has (TabTechnique::pullOff) && (prev == nullptr || prev->fret <= c.fret))
                issues.push_back ({ c.note, "Pull-off needs an earlier, higher note on the same string" });
            if (t.slide != 0 && (next == nullptr || (t.slide > 0 ? next->fret <= c.fret : next->fret >= c.fret)))
                issues.push_back ({ c.note, t.slide > 0 ? "Slide up needs a later, higher note on the same string"
                                                        : "Slide down needs a later, lower note on the same string" });
            if (t.has (TabTechnique::release) && t.bend == 0 && (prev == nullptr || prev->technique.bend == 0))
                issues.push_back ({ c.note, "Release needs a bend on this note or the one before it on the string" });
            if (t.has (TabTechnique::ghost) && t.has (TabTechnique::dead))
                issues.push_back ({ c.note, "A note is either ghost or dead, not both" });
        }
        return issues;
    }

    std::string cellText (const Cell& c)
    {
        if (c.fret < 0)
            return "?";
        const auto& t = c.technique;
        std::string s;
        if (t.has (TabTechnique::hammerOn)) s += "h";
        if (t.has (TabTechnique::pullOff))  s += "p";
        const auto fret = std::to_string (c.fret);
        if (t.has (TabTechnique::dead))       s += "x";
        else if (t.has (TabTechnique::ghost)) s += "(" + fret + ")";
        else                                  s += fret;
        if (t.bend == 1) s += "b\xc2\xbd";
        if (t.bend == 2) s += "b";
        if (t.has (TabTechnique::release)) s += "r";
        if (t.slide > 0) s += "/";
        if (t.slide < 0) s += "\\";
        if (t.has (TabTechnique::vibrato)) s += "~";
        return s;
    }

    std::string asciiTab (const fretboard::Tuning& t, const std::vector<Cell>& cells, double lengthBeats, int columnsPerBeat)
    {
        const auto strings = t.stringCount();
        const auto width = std::max (1, static_cast<int> (std::ceil (lengthBeats * columnsPerBeat))) + 4;
        std::vector<std::string> lines (static_cast<size_t> (strings), std::string (static_cast<size_t> (width), '-'));
        std::vector<std::string> missing;
        for (const auto& c : cells)
        {
            if (c.string < 0)
            {
                missing.push_back (fretboard::noteName (c.key) + " at beat " + std::to_string (c.startBeat).substr (0, 5));
                continue;
            }
            auto text = cellText (c);
            // ASCII only in the plain-text form.
            for (auto pos = text.find ("\xc2\xbd"); pos != std::string::npos; pos = text.find ("\xc2\xbd"))
                text.replace (pos, 2, "1/2");
            auto& line = lines[static_cast<size_t> (c.string)];
            const auto col = static_cast<size_t> (std::lround (c.startBeat * columnsPerBeat));
            for (size_t i = 0; i < text.size() && col + i < line.size(); ++i)
                line[col + i] = text[i];
        }
        std::ostringstream os;
        for (int s = strings - 1; s >= 0; --s)
        {
            auto name = fretboard::pitchName (t.openMidi[static_cast<size_t> (s)]);
            name.resize (2, ' ');
            os << name << '|' << lines[static_cast<size_t> (s)] << "|\n";
        }
        for (const auto& m : missing)
            os << "Not playable here: " << m << '\n';
        return os.str();
    }

    Note shapedForPlayback (const Note& in) noexcept
    {
        Note n = in;
        const auto& t = in.tab;
        if (! t.any())
            return n;
        if (t.has (TabTechnique::dead))
        {
            n.velocity *= 0.35f;
            n.lengthBeats = std::min (n.lengthBeats, 0.0625);
            return n;
        }
        if (t.has (TabTechnique::ghost))
            n.velocity *= 0.45f;
        if (t.has (TabTechnique::hammerOn) || t.has (TabTechnique::pullOff))
            n.velocity *= 0.7f;
        if (t.has (TabTechnique::palmMute))
        {
            n.velocity *= 0.8f;
            n.lengthBeats = std::min (n.lengthBeats, 0.25);
        }
        if (t.bend == 1 && ! t.has (TabTechnique::release))
            n.finePitch = 1.0f;   // one semitone up: the reach of finePitch
        return n;
    }
}
