#include "ScoreView.h"

#include <ms/model/Analysis.h>

namespace ms::app
{
    using namespace ui;
    namespace nt = model::notation;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr float sp = ScoreCanvas::space;

        // Vertical layout of one system, in staff spaces.
        constexpr float marginAbove = 7.0f;     // room for ledger lines and the bar number
        constexpr float staffGap = 10.0f;       // treble bottom line to bass top line
        constexpr float marginBelow = 7.0f;
        constexpr float systemHeight = (marginAbove + 4.0f + staffGap + 4.0f + marginBelow) * sp;

        // SMuFL code points (Bravura)
        namespace smufl
        {
            constexpr juce::juce_wchar brace = 0xE000;
            constexpr juce::juce_wchar gClef = 0xE050, fClef = 0xE062;
            constexpr juce::juce_wchar timeSig0 = 0xE080;
            constexpr juce::juce_wchar noteheadWhole = 0xE0A2, noteheadHalf = 0xE0A3, noteheadBlack = 0xE0A4;
            constexpr juce::juce_wchar augmentationDot = 0xE1E7;
            constexpr juce::juce_wchar flag8thUp = 0xE240, flag8thDown = 0xE241, flag16thUp = 0xE242, flag16thDown = 0xE243;
            constexpr juce::juce_wchar accidentalFlat = 0xE260, accidentalNatural = 0xE261, accidentalSharp = 0xE262,
                                       accidentalDoubleSharp = 0xE263, accidentalDoubleFlat = 0xE264;
            constexpr juce::juce_wchar restWhole = 0xE4E3, restHalf = 0xE4E4, restQuarter = 0xE4E5, rest8th = 0xE4E6, rest16th = 0xE4E7;
        }

        // Key signature positions on the treble staff (0 = bottom line); the bass staff is two lower.
        constexpr std::array<int, 7> sharpPositions { 8, 5, 9, 6, 3, 7, 4 };
        constexpr std::array<int, 7> flatPositions { 4, 7, 3, 6, 2, 5, 1 };

        juce::juce_wchar accidentalGlyph (int a)
        {
            switch (a)
            {
                case -2: return smufl::accidentalDoubleFlat;
                case -1: return smufl::accidentalFlat;
                case 1:  return smufl::accidentalSharp;
                case 2:  return smufl::accidentalDoubleSharp;
                default: return smufl::accidentalNatural;
            }
        }

        float musicFontHeightForSpace (float space)
        {
            // Calibrate on the black notehead, which SMuFL makes exactly one staff space tall.
            const auto probe = musicFont (100.0f);
            juce::GlyphArrangement ga;
            ga.addLineOfText (probe, juce::String::charToString (smufl::noteheadBlack), 0.0f, 0.0f);
            juce::Path path;   // the ink, not the line box
            ga.createPath (path);
            const auto h = path.getBounds().getHeight();
            return h > 0.0f ? 100.0f * space / h : space * 4.0f;
        }
    }

    // ---------------------------------------------------------------------------------
    ScoreCanvas::ScoreCanvas()
        : music (musicFont (musicFontHeightForSpace (space)))
    {
        setOpaque (true);
    }

    void ScoreCanvas::setScore (model::notation::Score s, double startBeat)
    {
        current = std::move (s);
        scoreStartBeat = startBeat;
        layoutFor (getWidth());
        repaint();
    }

    void ScoreCanvas::setPlayhead (double songBeat)
    {
        if (std::abs (songBeat - playhead) > 1.0e-6)
        {
            playhead = songBeat;
            repaint();
        }
    }

    void ScoreCanvas::setChords (std::vector<ChordSymbol> c)
    {
        chords = std::move (c);
        repaint();
    }

    void ScoreCanvas::setPalette (Palette p)
    {
        palette = p;
        repaint();
    }

    void ScoreCanvas::glyph (juce::Graphics& g, juce::juce_wchar c, float x, float y) const
    {
        g.setFont (music);
        g.drawSingleLineText (juce::String::charToString (c), juce::roundToInt (x), juce::roundToInt (y));
    }

    float ScoreCanvas::glyphWidth (juce::juce_wchar c) const
    {
        juce::GlyphArrangement ga;
        ga.addLineOfText (music, juce::String::charToString (c), 0.0f, 0.0f);
        juce::Path path;
        ga.createPath (path);
        return path.getBounds().getRight();
    }

    float ScoreCanvas::headerWidth (bool first) const
    {
        auto w = 2.5f * sp + 3.6f * sp + static_cast<float> (std::abs (current.key.fifths)) * 1.1f * sp + 1.0f * sp;
        if (first)
            w += 3.0f * sp;
        return w;
    }

    int ScoreCanvas::layoutFor (int width)
    {
        systems.clear();
        const auto perBar = std::max (1, current.sixteenthsPerBar);
        const auto minBar = static_cast<float> (perBar) * 1.6f * sp + 3.0f * sp;
        float y = 0.0f;
        int bar = 0;
        bool first = true;
        while (bar < current.bars)
        {
            System s;
            s.firstBar = bar;
            s.top = y + marginAbove * sp;
            s.barsLeft = 12.0f + headerWidth (first);
            const auto available = std::max (minBar, static_cast<float> (width) - s.barsLeft - 16.0f);
            const auto fit = std::max (1, static_cast<int> (available / minBar));
            s.bars = std::min (fit, current.bars - bar);
            s.barWidth = available / static_cast<float> (fit);
            systems.push_back (s);
            bar += s.bars;
            y += systemHeight;
            first = false;
        }
        return static_cast<int> (std::ceil (y)) + static_cast<int> (sp * 2.0f);
    }

    float ScoreCanvas::staffTop (const System& s, nt::Staff staff) const noexcept
    {
        return staff == nt::Staff::treble ? s.top : s.top + (4.0f + staffGap) * sp;
    }

    float ScoreCanvas::yFor (const System& s, nt::Staff staff, int position) const noexcept
    {
        return staffTop (s, staff) + 4.0f * sp - static_cast<float> (position) * sp * 0.5f;
    }

    float ScoreCanvas::xFor (const System& s, int bar, int position) const noexcept
    {
        const auto perBar = static_cast<float> (std::max (1, current.sixteenthsPerBar));
        const auto barX = s.barsLeft + static_cast<float> (bar - s.firstBar) * s.barWidth;
        return barX + 1.8f * sp + static_cast<float> (position) / perBar * (s.barWidth - 2.8f * sp);
    }

    void ScoreCanvas::paint (juce::Graphics& g)
    {
        g.fillAll (palette.background);
        for (size_t i = 0; i < systems.size(); ++i)
        {
            const auto& s = systems[i];
            const auto clip = g.getClipBounds().toFloat();
            if (s.top - marginAbove * sp > clip.getBottom() || s.top + systemHeight < clip.getY())
                continue;
            drawSystem (g, s, i == 0);
            drawStaffEvents (g, s, nt::Staff::treble);
            drawStaffEvents (g, s, nt::Staff::bass);

            g.setColour (palette.ink);
            g.setFont (font (type::label, Weight::semibold));
            for (const auto& c : chords)
                if (c.bar >= s.firstBar && c.bar < s.firstBar + s.bars)
                    g.drawText (c.name, juce::Rectangle<float> (xFor (s, c.bar, c.position) - 2.0f, s.top - 5.6f * sp, 90.0f, 16.0f),
                                juce::Justification::centredLeft);
        }

        // Playhead (song positions only)
        if (playhead >= 0.0 && ! systems.empty())
        {
            const auto sixteenths = (playhead - scoreStartBeat) * 4.0;
            const auto perBar = std::max (1, current.sixteenthsPerBar);
            const auto bar = static_cast<int> (std::floor (sixteenths / perBar));
            if (sixteenths >= 0.0 && bar < current.bars)
                for (const auto& s : systems)
                    if (bar >= s.firstBar && bar < s.firstBar + s.bars)
                    {
                        const auto pos = sixteenths - bar * perBar;
                        const auto barX = s.barsLeft + static_cast<float> (bar - s.firstBar) * s.barWidth;
                        const auto x = barX + 1.8f * sp + static_cast<float> (pos / perBar) * (s.barWidth - 2.8f * sp);
                        g.setColour (palette.playhead);
                        g.fillRect (x - 1.0f, s.top - 2.0f * sp, 2.0f, (8.0f + staffGap) * sp + 4.0f * sp);
                    }
        }
    }

    void ScoreCanvas::drawSystem (juce::Graphics& g, const System& s, bool first) const
    {
        const auto left = 12.0f + 2.5f * sp;
        const auto right = s.barsLeft + static_cast<float> (s.bars) * s.barWidth;
        const auto trebleTop = staffTop (s, nt::Staff::treble);
        const auto bassTop = staffTop (s, nt::Staff::bass);
        const auto bassBottom = bassTop + 4.0f * sp;

        // Staff lines
        g.setColour (palette.staff);
        for (const auto top : { trebleTop, bassTop })
            for (int i = 0; i < 5; ++i)
                g.fillRect (left, top + static_cast<float> (i) * sp - 0.5f, right - left, 1.0f);

        // Brace and the system's opening line
        g.setColour (palette.ink);
        g.fillRect (left - 0.5f, trebleTop, 1.4f, bassBottom - trebleTop);
        {
            juce::GlyphArrangement ga;
            ga.addLineOfText (music, juce::String::charToString (smufl::brace), 0.0f, 0.0f);
            juce::Path brace;
            ga.createPath (brace);
            const auto scale = (bassBottom - trebleTop) / (4.0f * sp);
            brace.applyTransform (juce::AffineTransform::scale (1.0f, scale).translated (left - glyphWidth (smufl::brace) - 0.4f * sp, bassBottom));
            g.fillPath (brace);
        }

        // Clefs, key signature, time signature
        auto x = left + 0.8f * sp;
        glyph (g, smufl::gClef, x, yFor (s, nt::Staff::treble, 2));
        glyph (g, smufl::fClef, x, yFor (s, nt::Staff::bass, 6));
        x += 3.6f * sp;
        const auto fifths = std::clamp (current.key.fifths, -7, 7);
        for (int i = 0; i < std::abs (fifths); ++i)
        {
            const auto pos = fifths > 0 ? sharpPositions[static_cast<size_t> (i)] : flatPositions[static_cast<size_t> (i)];
            const auto c = fifths > 0 ? smufl::accidentalSharp : smufl::accidentalFlat;
            glyph (g, c, x, yFor (s, nt::Staff::treble, pos));
            glyph (g, c, x, yFor (s, nt::Staff::bass, pos - 2));
            x += 1.1f * sp;
        }
        x += 1.0f * sp;
        if (first)
        {
            auto digits = [this] (int n)
            {
                juce::String text;
                for (const auto ch : juce::String (n))
                    text += juce::String::charToString (static_cast<juce::juce_wchar> (smufl::timeSig0 + (ch - '0')));
                return text;
            };
            const auto top = digits (current.timeSigNumerator), bottom = digits (current.timeSigDenominator);
            auto width = [this] (const juce::String& t)
            {
                juce::GlyphArrangement ga;
                ga.addLineOfText (music, t, 0.0f, 0.0f);
                juce::Path path;
                ga.createPath (path);
                return path.getBounds().getRight();
            };
            const auto w = std::max (width (top), width (bottom));
            g.setFont (music);
            for (const auto staff : { nt::Staff::treble, nt::Staff::bass })
            {
                g.drawSingleLineText (top, juce::roundToInt (x + (w - width (top)) * 0.5f), juce::roundToInt (yFor (s, staff, 6)));
                g.drawSingleLineText (bottom, juce::roundToInt (x + (w - width (bottom)) * 0.5f), juce::roundToInt (yFor (s, staff, 2)));
            }
        }

        // Bar lines through both staves, the final double line, and the bar number
        for (int b = 1; b <= s.bars; ++b)
        {
            const auto bx = s.barsLeft + static_cast<float> (b) * s.barWidth;
            const bool last = s.firstBar + b == current.bars;
            if (last)
            {
                g.fillRect (bx - 0.6f * sp - 1.0f, trebleTop, 1.0f, bassBottom - trebleTop);
                g.fillRect (bx - 0.4f * sp, trebleTop, 0.5f * sp, bassBottom - trebleTop);
            }
            else
            {
                g.fillRect (bx - 0.5f, trebleTop, 1.0f, bassBottom - trebleTop);
            }
        }
        g.setColour (palette.faint);
        g.setFont (font (type::caption));
        g.drawText (juce::String (s.firstBar + 1), juce::Rectangle<float> (left, trebleTop - 3.6f * sp, 40.0f, 14.0f),
                    juce::Justification::centredLeft);
    }

    void ScoreCanvas::drawStaffEvents (juce::Graphics& g, const System& s, nt::Staff staff) const
    {
        const auto& events = current.staves[static_cast<size_t> (staff)];
        const auto middleY = yFor (s, staff, 4);
        const auto headW = glyphWidth (smufl::noteheadBlack);
        const auto stemLength = 3.5f * sp;
        const auto lastBar = s.firstBar + s.bars;
        g.setColour (palette.ink);

        auto inSystem = [&] (const nt::Event& e) { return e.bar >= s.firstBar && e.bar < lastBar; };
        auto positions = [staff] (const nt::Event& e)
        {
            std::vector<int> p;
            for (const auto& pitch : e.pitches)
                p.push_back (nt::staffPosition (pitch, staff));
            return p;
        };
        auto beamable = [] (const nt::Event& e) { return ! e.rest && e.baseValue() <= 2; };

        // Beam groups: 8ths and 16ths in the same beat of the same bar.
        std::vector<int> groupOf (events.size(), -1);
        std::vector<std::vector<size_t>> groups;
        for (size_t i = 0; i < events.size(); ++i)
        {
            if (! beamable (events[i]) || ! inSystem (events[i]))
                continue;
            if (i > 0 && groupOf[i - 1] >= 0 && events[i - 1].bar == events[i].bar
                && events[i - 1].position / 4 == events[i].position / 4)
            {
                groupOf[i] = groupOf[i - 1];
                groups[static_cast<size_t> (groupOf[i])].push_back (i);
            }
            else
            {
                groupOf[i] = static_cast<int> (groups.size());
                groups.push_back ({ i });
            }
        }
        std::vector<bool> groupUp (groups.size(), true);
        std::vector<float> groupBeamY (groups.size(), 0.0f);
        for (size_t gi = 0; gi < groups.size(); ++gi)
        {
            if (groups[gi].size() < 2)
                continue;
            int sum = 0, count = 0;
            for (const auto i : groups[gi])
                for (const auto p : positions (events[i])) { sum += p; ++count; }
            groupUp[gi] = count == 0 || static_cast<float> (sum) / static_cast<float> (count) < 4.0f;
            float beamY = groupUp[gi] ? 1.0e9f : -1.0e9f;
            for (const auto i : groups[gi])
            {
                const auto p = positions (events[i]);
                const auto hi = yFor (s, staff, *std::max_element (p.begin(), p.end()));
                const auto lo = yFor (s, staff, *std::min_element (p.begin(), p.end()));
                beamY = groupUp[gi] ? std::min ({ beamY, hi - stemLength, middleY })
                                    : std::max ({ beamY, lo + stemLength, middleY });
            }
            groupBeamY[gi] = beamY;
        }

        struct Drawn { float x = 0.0f; bool up = true; float stemX = 0.0f; };
        std::vector<Drawn> drawn (events.size());

        for (size_t i = 0; i < events.size(); ++i)
        {
            const auto& e = events[i];
            if (! inSystem (e))
                continue;
            const auto x = xFor (s, e.bar, e.position);
            drawn[i].x = x;

            if (e.rest)
            {
                if (e.sixteenths == current.sixteenthsPerBar && e.position == 0)
                {
                    const auto barX = s.barsLeft + static_cast<float> (e.bar - s.firstBar) * s.barWidth;
                    glyph (g, smufl::restWhole, barX + (s.barWidth - glyphWidth (smufl::restWhole)) * 0.5f, yFor (s, staff, 6));
                    continue;
                }
                const auto v = e.baseValue();
                const auto c = v >= 16 ? smufl::restWhole : v >= 8 ? smufl::restHalf : v >= 4 ? smufl::restQuarter
                             : v >= 2 ? smufl::rest8th : smufl::rest16th;
                glyph (g, c, x, yFor (s, staff, v >= 16 ? 6 : 4));
                continue;
            }

            const auto p = positions (e);
            const auto lowest = *std::min_element (p.begin(), p.end());
            const auto highest = *std::max_element (p.begin(), p.end());
            const auto v = e.baseValue();
            const auto head = v >= 16 ? smufl::noteheadWhole : v >= 8 ? smufl::noteheadHalf : smufl::noteheadBlack;
            const auto w = v >= 16 ? glyphWidth (smufl::noteheadWhole) : headW;

            // Ledger lines
            g.setColour (palette.ink);
            for (int lp = -2; lp >= lowest; lp -= 2)
                g.fillRect (x - 0.4f * sp, yFor (s, staff, lp) - 0.6f, w + 0.8f * sp, 1.2f);
            for (int lp = 10; lp <= highest; lp += 2)
                g.fillRect (x - 0.4f * sp, yFor (s, staff, lp) - 0.6f, w + 0.8f * sp, 1.2f);

            // Heads, accidentals, dots
            float accRight = x - 0.25f * sp;
            int lastAccPos = 1000;
            for (size_t k = p.size(); k-- > 0;)
            {
                const auto y = yFor (s, staff, p[k]);
                glyph (g, head, x, y);
                if (k < e.shownAccidental.size() && e.shownAccidental[k] != nt::noAccidental)
                {
                    const auto c = accidentalGlyph (e.shownAccidental[k]);
                    if (lastAccPos - p[k] < 6)
                        accRight -= glyphWidth (c) + 0.2f * sp;
                    else
                        accRight = x - 0.25f * sp;
                    glyph (g, c, accRight - glyphWidth (c), y);
                    lastAccPos = p[k];
                }
                if (e.dotted())
                    glyph (g, smufl::augmentationDot, x + w + 0.4f * sp, y - (p[k] % 2 == 0 ? sp * 0.5f : 0.0f));
            }

            // Stem, flag
            if (v >= 16)
                continue;
            const auto gi = groupOf[i];
            const bool beamed = gi >= 0 && groups[static_cast<size_t> (gi)].size() > 1;
            const bool up = beamed ? groupUp[static_cast<size_t> (gi)] : lowest + highest < 8;
            const auto stemX = up ? x + w - 0.6f : x + 0.6f;
            const auto fromY = up ? yFor (s, staff, lowest) : yFor (s, staff, highest);
            auto toY = up ? std::min (yFor (s, staff, highest) - stemLength, lowest < -2 ? middleY : 1.0e9f)
                          : std::max (yFor (s, staff, lowest) + stemLength, highest > 10 ? middleY : -1.0e9f);
            if (beamed)
                toY = groupBeamY[static_cast<size_t> (gi)];
            g.fillRect (juce::Rectangle<float> (stemX - 0.6f, std::min (fromY, toY), 1.2f, std::abs (toY - fromY)));
            drawn[i].up = up;
            drawn[i].stemX = stemX;
            if (! beamed && v <= 2)
                glyph (g, v == 2 ? (up ? smufl::flag8thUp : smufl::flag8thDown) : (up ? smufl::flag16thUp : smufl::flag16thDown),
                       stemX - 0.6f, toY);
        }

        // Beams: a primary beam over the group, a second one between sixteenths (stubs alone).
        for (size_t gi = 0; gi < groups.size(); ++gi)
        {
            const auto& members = groups[gi];
            if (members.size() < 2)
                continue;
            const auto y = groupBeamY[gi];
            const auto up = groupUp[gi];
            const auto thick = 0.5f * sp;
            const auto beamTop = up ? y : y - thick;
            const auto x1 = drawn[members.front()].stemX - 0.6f, x2 = drawn[members.back()].stemX + 0.6f;
            g.fillRect (juce::Rectangle<float> (x1, beamTop, x2 - x1, thick));
            const auto secondTop = up ? beamTop + 0.75f * sp : beamTop - 0.75f * sp;
            for (size_t k = 0; k < members.size(); ++k)
            {
                const auto i = members[k];
                if (events[i].baseValue() != 1)
                    continue;
                const bool nextSixteenth = k + 1 < members.size() && events[members[k + 1]].baseValue() == 1;
                const bool prevSixteenth = k > 0 && events[members[k - 1]].baseValue() == 1;
                if (nextSixteenth)
                {
                    const auto xa = drawn[i].stemX - 0.6f, xb = drawn[members[k + 1]].stemX + 0.6f;
                    g.fillRect (juce::Rectangle<float> (xa, secondTop, xb - xa, thick));
                }
                else if (! prevSixteenth)
                {
                    const auto toward = k > 0 ? -1.0f : 1.0f;   // a stub pointing into the group
                    const auto xa = drawn[i].stemX + (toward < 0.0f ? -1.0f * sp : -0.6f);
                    g.fillRect (juce::Rectangle<float> (xa, secondTop, 1.0f * sp + 0.6f, thick));
                }
            }
        }

        // Ties to the next event (to the system's end when it continues on the next line)
        const auto systemRight = s.barsLeft + static_cast<float> (s.bars) * s.barWidth;
        juce::Path ties;
        for (size_t i = 0; i < events.size(); ++i)
        {
            const auto& e = events[i];
            if (! inSystem (e) || e.rest || ! e.tiedToNext)
                continue;
            const auto w = e.baseValue() >= 16 ? glyphWidth (smufl::noteheadWhole) : headW;
            const auto x1 = drawn[i].x + w + 0.2f * sp;
            const auto nextInSystem = i + 1 < events.size() && inSystem (events[i + 1]);
            const auto x2 = nextInSystem ? xFor (s, events[i + 1].bar, events[i + 1].position) - 0.2f * sp : systemRight - 0.5f * sp;
            const auto below = drawn[i].up || e.baseValue() >= 16;
            for (const auto& pitch : e.pitches)
            {
                const auto y = yFor (s, staff, nt::staffPosition (pitch, staff)) + (below ? 0.7f : -0.7f) * sp;
                const auto bend = (below ? 1.0f : -1.0f) * std::min (1.4f * sp, 0.25f * (x2 - x1));
                ties.startNewSubPath (x1, y);
                ties.quadraticTo ((x1 + x2) * 0.5f, y + bend, x2, y);
                ties.quadraticTo ((x1 + x2) * 0.5f, y + bend * 0.6f, x1, y);
                ties.closeSubPath();
            }
        }
        g.fillPath (ties);
        g.strokePath (ties, juce::PathStrokeType (0.8f));
    }

    // ---------------------------------------------------------------------------------
    ScoreView::ScoreView (Studio& s) : studio (s)
    {
        sourceBox.addItem ("Selected pattern", 1);
        sourceBox.addItem ("Whole song", 2);
        sourceBox.setSelectedId (1, juce::dontSendNotification);
        sourceBox.setTooltip ("Score the selected instrument in the selected pattern, or everywhere it plays in the song");
        sourceBox.onChange = [this] { wholeSong = sourceBox.getSelectedId() == 2; refresh(); };
        addAndMakeVisible (sourceBox);

        keyBox.addItem ("Key: detect", 1);
        for (int f = -7; f <= 7; ++f)
            keyBox.addItem (juce::String::fromUTF8 (nt::keyName ({ f, false }).c_str()), f + 9);
        keyBox.setSelectedId (1, juce::dontSendNotification);
        keyBox.setTooltip ("Key signature: detected from the notes, or chosen");
        keyBox.onChange = [this] { refresh(); };
        addAndMakeVisible (keyBox);

        splitBox.addItem ("Hands: automatic", 6);
        splitBox.addItem ("Split at middle C", 1);
        splitBox.addItem ("Split at G3", 2);
        splitBox.addItem ("Split at C5", 3);
        splitBox.addItem ("Treble staff only", 4);
        splitBox.addItem ("Bass staff only", 5);
        splitBox.setSelectedId (6, juce::dontSendNotification);
        splitBox.setTooltip ("Which notes go to the upper (right hand) and lower (left hand) staff. Automatic follows how a pianist would share them.");
        splitBox.onChange = [this] { refresh(); };
        addAndMakeVisible (splitBox);

        chordBox.addItem ("Chords: none", 1);
        chordBox.addItem ("Chords per bar", 2);
        chordBox.addItem ("Chords per beat", 3);
        chordBox.setSelectedId (2, juce::dontSendNotification);
        chordBox.setTooltip ("Chord names above the staff, worked out from the notes");
        chordBox.onChange = [this] { refresh(); };
        addAndMakeVisible (chordBox);

        titleLabel.setFont (font (type::caption));
        titleLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (titleLabel);

        saveButton.setLabel ("Save");
        saveButton.onClick = [this] { saveImage(); };
        addAndMakeVisible (saveButton);

        viewport.setViewedComponent (&scoreCanvas, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    ScoreView::~ScoreView()
    {
        studio.removeListener (this);
    }

    void ScoreView::refresh()
    {
        const auto& song = studio.project();
        scoreCanvas.setPalette ({ colour::panel, colour::text, colour::textDim, colour::textFaint, colour::playhead });

        const auto* inst = song.findInstrument (studio.selectedInstrument());
        const auto* pattern = song.findPattern (studio.selectedPattern());
        std::vector<model::Note> notes;
        double length = 0.0;
        startBeat = 0.0;
        juce::String where;
        if (inst != nullptr && wholeSong)
        {
            notes = nt::arrangedNotes (song, inst->id);
            length = song.contentEndBeat();
            for (const auto& n : notes)
                length = std::max (length, n.startBeat + n.lengthBeats);
            where = "in the whole song";
        }
        else if (inst != nullptr && pattern != nullptr)
        {
            if (const auto it = pattern->notes.find (inst->id); it != pattern->notes.end())
                notes = it->second;
            length = pattern->lengthBeats();
            where = "in " + juce::String::fromUTF8 (pattern->name.c_str());
        }

        emptyText.clear();
        if (inst == nullptr)
            emptyText = "Select an instrument to see its notes as sheet music.";
        else if (model::isDrum (inst->kind) || (inst->kind == model::InstrumentKind::soundfont && inst->bank == 128))
            emptyText = juce::String::fromUTF8 (inst->name.c_str()) + " is a drum kit. Sheet music shows pitched parts; drums stay in the rack and piano roll.";
        else if (notes.empty())
            emptyText = "No notes for " + juce::String::fromUTF8 (inst->name.c_str()) + " " + where
                        + (wholeSong ? "." : ". Choose Whole song, or write notes in the piano roll.");

        nt::Options options;
        const auto keyId = keyBox.getSelectedId();
        options.autoKey = keyId <= 1;
        if (! options.autoKey)
            options.key = { keyId - 9, false };
        const auto split = splitBox.getSelectedId();
        options.splitKey = split == 2 ? 55 : split == 3 ? 72 : split == 4 ? 0 : split == 5 ? 128 : 60;
        if (split == 6)
            options.rightHand = model::analysis::splitHands (notes);

        auto score = nt::layout (notes, song.timeSigNumerator, song.timeSigDenominator, std::max (length, song.beatsPerBar()), options);
        const auto keyText = juce::String::fromUTF8 (nt::keyName (score.key).c_str());

        // Chord symbols: one per window, shown when the chord changes.
        std::vector<ScoreCanvas::ChordSymbol> symbols;
        if (const auto mode = chordBox.getSelectedId(); mode >= 2 && emptyText.isEmpty())
        {
            const auto window = mode == 2 ? song.beatsPerBar() : 1.0;
            const auto found = model::analysis::chordsOver (notes, static_cast<double> (score.bars) * song.beatsPerBar(), window);
            std::string last;
            for (size_t w = 0; w < found.size(); ++w)
            {
                const auto name = found[w].strength >= 0.6 ? model::analysis::chordName (found[w], score.key) : std::string();
                if (name.empty() || name == last)
                    continue;
                last = name;
                const auto sixteenths = static_cast<int> (std::lround (static_cast<double> (w) * window * 4.0));
                symbols.push_back ({ sixteenths / score.sixteenthsPerBar, sixteenths % score.sixteenthsPerBar,
                                     juce::String::fromUTF8 (name.c_str()) });
            }
        }
        titleLabel.setText (inst != nullptr ? juce::String::fromUTF8 (inst->name.c_str()) + " " + where + ", " + keyText
                                                  + ". One voice per staff: notes snap to sixteenths."
                                            : juce::String(),
                            juce::dontSendNotification);
        scoreCanvas.setChords (std::move (symbols));
        scoreCanvas.setScore (emptyText.isEmpty() ? std::move (score) : nt::Score {}, startBeat);
        scoreCanvas.setVisible (emptyText.isEmpty());
        saveButton.setEnabled (emptyText.isEmpty());
        resized();
        repaint();
    }

    void ScoreView::timerCallback()
    {
        if (isShowing())
            scoreCanvas.setPlayhead (wholeSong ? studio.playhead() : -1.0);
    }

    void ScoreView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        if (emptyText.isNotEmpty())
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawFittedText (emptyText, getLocalBounds().withTrimmedTop (headerBarHeight).reduced (space::xl), juce::Justification::centred, 3);
        }
    }

    void ScoreView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidth + 28);
        saveButton.setBounds (bar.removeFromRight (76));
        bar.removeFromRight (space::sm);
        chordBox.setBounds (bar.removeFromRight (136));
        bar.removeFromRight (space::xs);
        splitBox.setBounds (bar.removeFromRight (150));
        bar.removeFromRight (space::xs);
        keyBox.setBounds (bar.removeFromRight (136));
        bar.removeFromRight (space::xs);
        sourceBox.setBounds (std::max (bar.getX(), bar.getRight() - 136), bar.getY(), std::min (136, bar.getWidth()), bar.getHeight());


        titleLabel.setBounds (r.removeFromBottom (24).reduced (space::lg, 0));
        viewport.setBounds (r);
        const auto width = r.getWidth() - viewport.getScrollBarThickness();
        scoreCanvas.setSize (width, std::max (r.getHeight(), scoreCanvas.layoutFor (width)));
    }

    juce::Image ScoreView::renderForPrint (int width) const
    {
        ScoreCanvas paper;
        paper.setPalette ({ juce::Colours::white, juce::Colours::black, juce::Colour (0xff333333), juce::Colour (0xff666666),
                            juce::Colours::transparentBlack });
        paper.setChords (scoreCanvas.chordSymbols());
        paper.setScore (scoreCanvas.score(), 0.0);
        const auto height = paper.layoutFor (width);
        paper.setSize (width, height);
        juce::Image image (juce::Image::RGB, width * 2, height * 2, true);
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        paper.paint (g);
        return image;
    }

    void ScoreView::saveImage()
    {
        chooser = std::make_unique<juce::FileChooser> ("Save the score as an image",
                                                       juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Score.png"),
                                                       "*.png");
        juce::Component::SafePointer<ScoreView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr || fc.getResult() == juce::File())
                                      return;
                                  const auto file = fc.getResult().withFileExtension ("png");
                                  const auto image = safe->renderForPrint (1400);
                                  juce::FileOutputStream out (file);
                                  juce::PNGImageFormat png;
                                  if (out.openedOk())
                                  {
                                      out.setPosition (0);
                                      out.truncate();
                                  }
                                  if (! out.openedOk() || ! png.writeImageToStream (image, out))
                                      safe->studio.setMessage ("Cannot write " + file.getFullPathName());
                                  else
                                      safe->studio.setMessage ("Score saved as " + file.getFileName());
                              });
    }
}
