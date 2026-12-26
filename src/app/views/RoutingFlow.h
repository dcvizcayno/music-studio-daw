#pragma once

#include <ms/model/Routing.h>
#include <ms/model/RoutingLayout.h>

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

/** Graph's "Tidy left to right": sources, then buses and effect returns in the order the sound passes
    them, then the outputs. One column per step, ordered so cables cross and hide behind cards as little as
    possible, and spaced to the shape of the window. Private to RoutingView. It only writes positions. */
namespace ms::app::flow
{
    struct Options
    {
        juce::Point<float> window;                       ///< pixels, for the shape only
        juce::Point<float> node;
        std::vector<int> devicePairs;                    ///< output pairs 2 and up on show
        std::vector<juce::Rectangle<float>> obstacles;   ///< collapsed groups
    };

    namespace detail
    {
        struct Edge { int from, to; float exit, weight; std::vector<float> y; int first = 0, last = 0; };

        /** How far down Graph's cable curve is at the fraction `u` of its width. */
        inline float bend (float u)
        {
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 18; ++i)
            {
                const auto t = (lo + hi) * 0.5f;
                (1.5f * t * (1.0f - t) + t * t * t < u ? lo : hi) = t;
            }
            return lo * lo * (3.0f - 2.0f * lo);
        }
    }

    /** Places every unlocked channel and output. Returns how many locked cards stayed where they were. */
    inline int tidy (model::Project& song, const Options& opt)
    {
        const int n = static_cast<int> (song.mixer.size());
        if (n < 2) return 0;
        model::ensureRoutingLayoutKeys (song);
        const auto columnOf = model::routing::graphColumns (song);
        auto at = [&] (int c) -> model::MixerChannel& { return song.mixer[static_cast<size_t> (c)]; };
        const auto fixed = [&] (int c) { return at (c).routingLayout.locked && at (c).routingLayout.placed; };

        std::map<int, std::vector<int>> byColumn;
        for (int c = 1; c < n; ++c) byColumn[columnOf[static_cast<size_t> (c)]].push_back (c);
        std::vector<std::vector<int>> columns;           // no empty ones
        std::vector<int> col (static_cast<size_t> (n), 0);
        size_t tallest = opt.devicePairs.size() + 1;
        for (auto& [k, list] : byColumn)
        {
            for (const auto c : list) col[static_cast<size_t> (c)] = static_cast<int> (columns.size());
            tallest = std::max (tallest, list.size());
            columns.push_back (std::move (list));
        }
        const int outputColumn = static_cast<int> (columns.size());

        // Spacing: rows as open as the window allows, then the columns fill its width.
        const auto shape = juce::jlimit (0.8f, 4.0f, opt.window.x / std::max (1.0f, opt.window.y));
        const auto cards = static_cast<float> (outputColumn + 1) * opt.node.x;
        const auto units = static_cast<float> (outputColumn) + 0.5f;     // the first gap holds the most cables
        const auto row = juce::jlimit (opt.node.y + 14.0f, opt.node.y + 40.0f, (cards + units * 150.0f) / shape / static_cast<float> (tallest));
        const auto gap = juce::jlimit (110.0f, 280.0f, (static_cast<float> (tallest) * row * shape - cards) / units);
        std::vector<float> x { 48.0f };
        for (int c = 0; c < outputColumn; ++c) x.push_back (x.back() + opt.node.x + gap * (c == 0 ? 1.5f : 1.0f));
        const float top = 48.0f;

        // Slots: a column shorter than the tallest may use any of the rows.
        std::vector<juce::Rectangle<float>> blocked = opt.obstacles;
        int locked = 0;
        for (int c = 1; c < n; ++c)
            if (fixed (c)) { blocked.push_back ({ at (c).routingLayout.x, at (c).routingLayout.y, opt.node.x, opt.node.y }); ++locked; }
        std::vector<std::vector<int>> slots (columns.size());   // channel, 0 = empty, -1 = blocked
        for (size_t k = 0; k < columns.size(); ++k)
        {
            std::vector<int> free;
            for (const auto c : columns[k]) if (! fixed (c)) free.push_back (c);
            size_t open = 0;
            for (size_t r = 0; r < tallest || open < free.size(); ++r)
            {
                const juce::Rectangle<float> box (x[k], top + static_cast<float> (r) * row, opt.node.x, opt.node.y);
                const bool no = std::any_of (blocked.begin(), blocked.end(), [&] (const auto& b) { return b.expanded (12.0f, 6.0f).intersects (box); });
                slots[k].push_back (no ? -1 : 0);
                open += no ? 0 : 1;
            }
            size_t skip = (open - free.size()) / 2, i = 0;   // centred to begin with
            for (auto& s : slots[k])
                if (s == 0 && i < free.size()) { if (skip > 0) --skip; else s = free[i++]; }
        }

        std::vector<float> y (static_cast<size_t> (n), 0.0f);
        const auto outputs = static_cast<float> (opt.devicePairs.size() + 1);
        y[0] = top + (static_cast<float> (tallest) - outputs) * row * 0.5f;
        auto place = [&]
        {
            for (size_t k = 0; k < slots.size(); ++k)
                for (size_t r = 0; r < slots[k].size(); ++r)
                    if (slots[k][r] > 0) y[static_cast<size_t> (slots[k][r])] = top + static_cast<float> (r) * row;
        };
        for (int c = 1; c < n; ++c) if (fixed (c)) y[static_cast<size_t> (c)] = at (c).routingLayout.y;
        place();

        // What the cables cost: crossings, running behind a card, and height climbed.
        constexpr int steps = 8;
        std::array<float, steps + 1> curve {};
        std::vector<detail::Edge> edges;
        for (int c = 1; c < n; ++c)
        {
            if (at (c).directOut == 0) edges.push_back ({ c, at (c).output, 0.4f, 1.0f });
            for (const auto& s : at (c).sends) edges.push_back ({ c, s.target, 0.78f, 0.6f });
        }
        auto colOf = [&] (int c) { return c == 0 ? outputColumn : col[static_cast<size_t> (c)]; };
        edges.erase (std::remove_if (edges.begin(), edges.end(), [&] (const auto& e) { return e.to < 0 || e.to >= n || colOf (e.to) <= colOf (e.from); }), edges.end());
        for (auto& e : edges) e.y.assign (static_cast<size_t> ((outputColumn + 1) * steps), 0.0f);
        const bool big = edges.size() > 160 || outputColumn > 4;
        auto cost = [&]
        {
            float total = 0.0f;
            for (auto& e : edges)
            {
                const auto a = y[static_cast<size_t> (e.from)] + opt.node.y * e.exit, b = y[static_cast<size_t> (e.to)] + opt.node.y * 0.4f;
                const int from = colOf (e.from), to = colOf (e.to);
                const auto x0 = x[static_cast<size_t> (from)] + opt.node.x, width = x[static_cast<size_t> (to)] - x0;
                total += std::abs (b - a) / row * 0.12f * e.weight;
                e.first = from * steps; e.last = to * steps - 1;
                for (int i = e.first; i <= e.last; ++i)      // sampled at the same places for every cable
                {
                    const int k = i / steps, s = i % steps;
                    const auto start = k == from ? x0 : x[static_cast<size_t> (k)];
                    const auto here = start + (x[static_cast<size_t> (k) + 1] - start) * static_cast<float> (s) / steps;
                    const auto u = juce::jlimit (0.0f, 1.0f, (here - x0) / width) * steps;
                    const auto j = std::min (steps - 1, static_cast<int> (u));
                    e.y[static_cast<size_t> (i)] = a + (b - a) * juce::jmap (u - static_cast<float> (j), curve[static_cast<size_t> (j)], curve[static_cast<size_t> (j) + 1]);
                }
                for (int k = from + 1; k < to; ++k)          // columns it passes through
                {
                    const auto v = e.y[static_cast<size_t> (k * steps + 1)];
                    for (const auto c : columns[static_cast<size_t> (k)])
                        if (v > y[static_cast<size_t> (c)] - 5.0f && v < y[static_cast<size_t> (c)] + opt.node.y + 5.0f) total += 5.0f * e.weight;
                }
            }
            for (size_t i = 0; i < edges.size(); ++i)
                for (size_t j = i + 1; j < edges.size(); ++j)
                {
                    const auto& a = edges[i];
                    const auto& b = edges[j];
                    const int first = std::max (a.first, b.first) + (a.from == b.from ? 1 : 0), last = std::min (a.last, b.last);
                    if (first >= last) continue;
                    const auto d0 = a.y[static_cast<size_t> (first)] - b.y[static_cast<size_t> (first)], d1 = a.y[static_cast<size_t> (last)] - b.y[static_cast<size_t> (last)];
                    if (d0 * d1 < 0.0f) total += a.weight * b.weight;
                }
            return total;
        };
        for (int i = 0; i <= steps; ++i) curve[static_cast<size_t> (i)] = detail::bend (static_cast<float> (i) / steps);

        // Near what they feed first, then swap while it helps. Same song, same result.
        for (int pass = 0; pass < 6; ++pass)
            for (size_t k = 0; k < slots.size(); ++k)
            {
                std::vector<std::pair<float, int>> order;
                for (const auto c : slots[k])
                    if (c > 0)
                    {
                        float sum = 0.0f, weight = 0.0f;
                        for (const auto& e : edges)
                            if (e.from == c || e.to == c)
                            {
                                const int other = e.from == c ? e.to : e.from;
                                const auto w = e.weight * (other == 0 ? 0.1f : 1.0f);
                                sum += w * y[static_cast<size_t> (other)];
                                weight += w;
                            }
                        order.push_back ({ weight > 0.0f ? sum / weight : y[static_cast<size_t> (c)], c });
                    }
                std::stable_sort (order.begin(), order.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
                size_t i = 0;
                for (auto& s : slots[k]) if (s > 0) s = order[i++].second;
                place();
            }
        auto best = cost();
        int budget = big ? 400 : 6000;
        for (bool better = true; better && budget > 0;)
        {
            better = false;
            for (auto& column : slots)
                for (size_t a = 0; a < column.size(); ++a)
                    for (size_t b = a + 1; b < column.size() && budget > 0; ++b)
                    {
                        if (column[a] < 0 || column[b] < 0 || column[a] == column[b]) continue;
                        std::swap (column[a], column[b]);
                        place();
                        --budget;
                        if (const auto now = cost(); now < best - 0.001f) { best = now; better = true; }
                        else { std::swap (column[a], column[b]); place(); }
                    }
        }

        for (int c = 1; c < n; ++c)
        {
            if (fixed (c)) continue;
            auto& m = at (c);
            m.routingLayout.placed = true;
            m.routingLayout.manualPin = false;
            m.graphX = m.routingLayout.x = x[static_cast<size_t> (col[static_cast<size_t> (c)])];
            m.graphY = m.routingLayout.y = y[static_cast<size_t> (c)];
        }
        auto& view = song.routingView;
        if (! (view.rackLocked && view.rackPlaced))
        {
            view.rackPlaced = true;
            view.rackX = x.back();
            view.rackY = y[0] - 34.0f;
        }
        auto destY = view.rackY + 34.0f;
        std::vector<int> pairs { 0 };
        pairs.insert (pairs.end(), opt.devicePairs.begin(), opt.devicePairs.end());
        for (const auto pair : pairs)
        {
            auto& d = model::ensureDestinationLayout (view, pair);
            if (d.placed && (d.locked || ! d.attached)) { locked += d.locked ? 1 : 0; continue; }
            d.attached = d.placed = true;
            d.x = view.rackX;
            d.y = destY;
            if (pair == 0)
            {
                auto& m = at (0);
                m.routingLayout.placed = true;
                m.graphX = m.routingLayout.x = d.x;
                m.graphY = m.routingLayout.y = d.y;
            }
            destY += row;
        }
        return locked;
    }
}
