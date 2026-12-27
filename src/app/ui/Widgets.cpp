#include "Widgets.h"

#include <cmath>

namespace ms::ui
{
    namespace icons
    {
        namespace
        {
            /** Turns a line drawing into a fillable outline so every icon is drawn the same way. */
            juce::Path stroked (const juce::Path& p, float width = 1.8f)
            {
                juce::Path out;
                juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
                return out;
            }
        }

        juce::Path play()
        {
            juce::Path p;
            p.addTriangle (7.0f, 5.0f, 7.0f, 19.0f, 19.0f, 12.0f);
            return p;
        }

        juce::Path stop()
        {
            juce::Path p;
            p.addRoundedRectangle (6.5f, 6.5f, 11.0f, 11.0f, 1.5f);
            return p;
        }

        juce::Path record()
        {
            juce::Path p;
            p.addEllipse (6.0f, 6.0f, 12.0f, 12.0f);
            return p;
        }

        juce::Path toStart()
        {
            juce::Path p;
            p.addRectangle (5.5f, 6.0f, 2.2f, 12.0f);
            p.addTriangle (18.0f, 6.0f, 18.0f, 18.0f, 9.0f, 12.0f);
            return p;
        }

        juce::Path loop()
        {
            juce::Path p;
            p.startNewSubPath (5.0f, 13.0f);
            p.lineTo (5.0f, 10.0f);
            p.quadraticTo (5.0f, 7.0f, 8.0f, 7.0f);
            p.lineTo (18.0f, 7.0f);
            p.startNewSubPath (15.5f, 4.5f);
            p.lineTo (18.0f, 7.0f);
            p.lineTo (15.5f, 9.5f);
            p.startNewSubPath (19.0f, 11.0f);
            p.lineTo (19.0f, 14.0f);
            p.quadraticTo (19.0f, 17.0f, 16.0f, 17.0f);
            p.lineTo (6.0f, 17.0f);
            p.startNewSubPath (8.5f, 14.5f);
            p.lineTo (6.0f, 17.0f);
            p.lineTo (8.5f, 19.5f);
            return stroked (p);
        }

        juce::Path metronome()
        {
            juce::Path p;
            p.startNewSubPath (9.0f, 4.5f);
            p.lineTo (15.0f, 4.5f);
            p.lineTo (18.5f, 19.5f);
            p.lineTo (5.5f, 19.5f);
            p.closeSubPath();
            p.startNewSubPath (12.0f, 16.0f);
            p.lineTo (17.0f, 7.5f);
            p.startNewSubPath (7.5f, 15.5f);
            p.lineTo (16.5f, 15.5f);
            return stroked (p, 1.6f);
        }

        juce::Path plus()
        {
            juce::Path p;
            p.startNewSubPath (12.0f, 5.5f);
            p.lineTo (12.0f, 18.5f);
            p.startNewSubPath (5.5f, 12.0f);
            p.lineTo (18.5f, 12.0f);
            return stroked (p, 2.0f);
        }

        juce::Path minus()
        {
            juce::Path p;
            p.startNewSubPath (5.5f, 12.0f);
            p.lineTo (18.5f, 12.0f);
            return stroked (p, 2.0f);
        }

        juce::Path split()
        {
            // A clip cut in two by a vertical blade.
            juce::Path p;
            p.addRoundedRectangle (3.0f, 8.0f, 7.0f, 8.0f, 1.5f);
            p.addRoundedRectangle (14.0f, 8.0f, 7.0f, 8.0f, 1.5f);
            auto out = stroked (p, 1.6f);
            out.addRectangle (11.2f, 3.0f, 1.6f, 18.0f);
            return out;
        }

        juce::Path pointer()
        {
            juce::Path p;
            p.startNewSubPath (7.0f, 4.0f);
            p.lineTo (7.0f, 18.5f);
            p.lineTo (10.8f, 14.8f);
            p.lineTo (13.6f, 20.5f);
            p.lineTo (16.0f, 19.4f);
            p.lineTo (13.3f, 13.8f);
            p.lineTo (18.5f, 13.8f);
            p.closeSubPath();
            return stroked (p, 1.5f);
        }

        juce::Path range()
        {
            // A shaded span between two edge brackets.
            juce::Path p;
            p.startNewSubPath (7.0f, 5.0f); p.lineTo (4.5f, 5.0f); p.lineTo (4.5f, 19.0f); p.lineTo (7.0f, 19.0f);
            p.startNewSubPath (17.0f, 5.0f); p.lineTo (19.5f, 5.0f); p.lineTo (19.5f, 19.0f); p.lineTo (17.0f, 19.0f);
            auto out = stroked (p, 1.6f);
            out.addRoundedRectangle (8.5f, 9.0f, 7.0f, 6.0f, 1.0f);
            return out;
        }

        juce::Path pen()
        {
            juce::Path p;
            p.startNewSubPath (5.0f, 19.0f);
            p.lineTo (6.0f, 15.0f);
            p.lineTo (15.5f, 5.5f);
            p.lineTo (18.5f, 8.5f);
            p.lineTo (9.0f, 18.0f);
            p.closeSubPath();
            p.startNewSubPath (13.5f, 7.5f);
            p.lineTo (16.5f, 10.5f);
            return stroked (p, 1.5f);
        }

        juce::Path eraser()
        {
            juce::Path p;
            p.startNewSubPath (9.0f, 19.0f);
            p.lineTo (4.5f, 14.5f);
            p.lineTo (13.5f, 5.5f);
            p.lineTo (19.5f, 11.5f);
            p.lineTo (12.0f, 19.0f);
            p.closeSubPath();
            p.startNewSubPath (9.0f, 10.0f);
            p.lineTo (15.0f, 16.0f);
            p.startNewSubPath (12.0f, 19.0f);
            p.lineTo (19.5f, 19.0f);
            return stroked (p, 1.5f);
        }

        juce::Path ripple()
        {
            // Two clips with an arrow pulling the second one left.
            juce::Path p;
            p.addRoundedRectangle (3.0f, 6.0f, 6.0f, 6.0f, 1.2f);
            p.addRoundedRectangle (15.0f, 6.0f, 6.0f, 6.0f, 1.2f);
            p.startNewSubPath (19.0f, 17.0f);
            p.lineTo (6.0f, 17.0f);
            p.startNewSubPath (9.0f, 14.5f);
            p.lineTo (6.0f, 17.0f);
            p.lineTo (9.0f, 19.5f);
            return stroked (p, 1.5f);
        }

        juce::Path quantize()
        {
            // Notes sitting on grid lines.
            juce::Path grid;
            for (const auto x : { 4.0f, 10.0f, 16.0f })
            {
                grid.startNewSubPath (x, 3.0f);
                grid.lineTo (x, 21.0f);
            }
            auto out = stroked (grid, 1.0f);
            out.addRoundedRectangle (4.0f, 6.0f, 5.0f, 3.5f, 1.0f);
            out.addRoundedRectangle (10.0f, 11.0f, 8.0f, 3.5f, 1.0f);
            out.addRoundedRectangle (16.0f, 16.0f, 4.5f, 3.5f, 1.0f);
            return out;
        }

        juce::Path punch()
        {
            // [ * ]: a record dot between the punch-in and punch-out brackets.
            juce::Path brackets;
            brackets.startNewSubPath (7.0f, 5.0f);
            brackets.lineTo (4.0f, 5.0f);
            brackets.lineTo (4.0f, 19.0f);
            brackets.lineTo (7.0f, 19.0f);
            brackets.startNewSubPath (17.0f, 5.0f);
            brackets.lineTo (20.0f, 5.0f);
            brackets.lineTo (20.0f, 19.0f);
            brackets.lineTo (17.0f, 19.0f);
            auto out = stroked (brackets, 1.6f);
            out.addEllipse (8.5f, 8.5f, 7.0f, 7.0f);
            return out;
        }

        juce::Path takes()
        {
            // Three lanes; the middle one is the picked take.
            juce::Path lanes;
            for (const auto y : { 6.0f, 18.0f })
            {
                lanes.startNewSubPath (4.0f, y);
                lanes.lineTo (20.0f, y);
            }
            auto out = stroked (lanes, 1.6f);
            out.addRoundedRectangle (4.0f, 9.5f, 16.0f, 5.0f, 1.5f);
            return out;
        }

        juce::Path score()
        {
            // Three staff lines with a note and its stem across them.
            juce::Path lines;
            for (const auto y : { 7.0f, 12.0f, 17.0f })
            {
                lines.startNewSubPath (3.0f, y);
                lines.lineTo (21.0f, y);
            }
            lines.startNewSubPath (15.6f, 15.0f);
            lines.lineTo (15.6f, 4.0f);
            auto out = stroked (lines, 1.4f);
            out.addEllipse (10.0f, 13.0f, 6.4f, 4.6f);
            return out;
        }

        juce::Path routing()
        {
            // Two source jacks on the left, cabled into one node on the right.
            juce::Path cables;
            cables.startNewSubPath (7.0f, 6.0f);
            cables.cubicTo (12.0f, 6.0f, 10.0f, 12.0f, 15.0f, 12.0f);
            cables.startNewSubPath (7.0f, 18.0f);
            cables.cubicTo (12.0f, 18.0f, 10.0f, 12.0f, 15.0f, 12.0f);
            auto out = stroked (cables, 1.5f);
            out.addEllipse (2.5f, 3.5f, 5.0f, 5.0f);
            out.addEllipse (2.5f, 15.5f, 5.0f, 5.0f);
            out.addRoundedRectangle (15.0f, 7.0f, 7.0f, 10.0f, 1.5f);
            return out;
        }

        juce::Path history()
        {
            // A clock face that is not closed: the open end carries an arrow head (turn back).
            juce::Path face;
            face.addCentredArc (12.0f, 12.0f, 8.0f, 8.0f, 0.0f, -2.2f, 3.1416f * 0.95f, true);
            face.startNewSubPath (12.0f, 8.0f);
            face.lineTo (12.0f, 12.5f);
            face.lineTo (15.0f, 14.5f);
            auto out = stroked (face, 1.6f);
            juce::Path head;
            head.addTriangle (2.0f, 6.5f, 7.5f, 6.0f, 4.0f, 11.0f);
            out.addPath (head);
            return out;
        }

        juce::Path details()
        {
            juce::Path p;
            p.startNewSubPath (8.0f, 6.0f);
            p.lineTo (3.0f, 12.0f);
            p.lineTo (8.0f, 18.0f);
            p.startNewSubPath (16.0f, 6.0f);
            p.lineTo (21.0f, 12.0f);
            p.lineTo (16.0f, 18.0f);
            p.startNewSubPath (10.5f, 12.0f);
            p.lineTo (13.5f, 12.0f);
            return stroked (p, 1.6f);
        }

        juce::Path pads()
        {
            // Four pads, one lit (drawn solid), the others as outlines.
            juce::Path outlines;
            outlines.addRoundedRectangle (13.0f, 4.0f, 7.0f, 7.0f, 1.5f);
            outlines.addRoundedRectangle (4.0f, 13.0f, 7.0f, 7.0f, 1.5f);
            outlines.addRoundedRectangle (13.0f, 13.0f, 7.0f, 7.0f, 1.5f);
            auto out = stroked (outlines, 1.6f);
            out.addRoundedRectangle (4.0f, 4.0f, 7.0f, 7.0f, 1.5f);
            return out;
        }

        juce::Path follow()
        {
            juce::Path p;
            p.startNewSubPath (12.0f, 4.0f);
            p.lineTo (12.0f, 20.0f);
            p.startNewSubPath (15.0f, 9.0f);
            p.lineTo (19.0f, 12.0f);
            p.lineTo (15.0f, 15.0f);
            auto out = stroked (p, 1.8f);
            out.addTriangle (8.5f, 4.0f, 15.5f, 4.0f, 12.0f, 8.0f);
            return out;
        }

        juce::Path folder()
        {
            juce::Path p;
            p.startNewSubPath (4.0f, 7.0f);
            p.lineTo (4.0f, 18.0f);
            p.lineTo (20.0f, 18.0f);
            p.lineTo (20.0f, 9.0f);
            p.lineTo (12.0f, 9.0f);
            p.lineTo (10.0f, 6.0f);
            p.lineTo (4.0f, 6.0f);
            p.closeSubPath();
            return stroked (p, 1.6f);
        }

        juce::Path save()
        {
            juce::Path p;
            p.startNewSubPath (5.0f, 5.0f);
            p.lineTo (16.0f, 5.0f);
            p.lineTo (19.0f, 8.0f);
            p.lineTo (19.0f, 19.0f);
            p.lineTo (5.0f, 19.0f);
            p.closeSubPath();
            p.startNewSubPath (8.0f, 5.0f);
            p.lineTo (8.0f, 9.5f);
            p.lineTo (15.0f, 9.5f);
            p.lineTo (15.0f, 5.0f);
            p.startNewSubPath (8.0f, 19.0f);
            p.lineTo (8.0f, 14.0f);
            p.lineTo (16.0f, 14.0f);
            p.lineTo (16.0f, 19.0f);
            return stroked (p, 1.5f);
        }

        juce::Path exportAudio()
        {
            juce::Path p;
            p.startNewSubPath (12.0f, 4.5f);
            p.lineTo (12.0f, 14.5f);
            p.startNewSubPath (8.0f, 10.5f);
            p.lineTo (12.0f, 14.5f);
            p.lineTo (16.0f, 10.5f);
            p.startNewSubPath (5.0f, 15.0f);
            p.lineTo (5.0f, 19.0f);
            p.lineTo (19.0f, 19.0f);
            p.lineTo (19.0f, 15.0f);
            return stroked (p, 1.7f);
        }

        juce::Path undo()
        {
            juce::Path p;
            p.startNewSubPath (8.0f, 6.0f);
            p.lineTo (4.5f, 9.5f);
            p.lineTo (8.0f, 13.0f);
            p.startNewSubPath (5.0f, 9.5f);
            p.lineTo (14.0f, 9.5f);
            p.quadraticTo (19.5f, 9.5f, 19.5f, 14.0f);
            p.quadraticTo (19.5f, 18.5f, 14.0f, 18.5f);
            p.lineTo (10.0f, 18.5f);
            return stroked (p);
        }

        juce::Path redo()
        {
            auto p = undo();
            p.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f).translated (24.0f, 0.0f));
            return p;
        }

        juce::Path browser()
        {
            juce::Path p;
            p.addRoundedRectangle (4.0f, 5.0f, 16.0f, 14.0f, 2.0f);
            p.startNewSubPath (10.0f, 5.0f);
            p.lineTo (10.0f, 19.0f);
            return stroked (p, 1.6f);
        }

        juce::Path arrange()
        {
            juce::Path p;
            p.addRoundedRectangle (3.0f, 5.0f, 9.0f, 4.0f, 1.2f);
            p.addRoundedRectangle (8.0f, 10.5f, 13.0f, 4.0f, 1.2f);
            p.addRoundedRectangle (5.0f, 16.0f, 8.0f, 4.0f, 1.2f);
            p.addRoundedRectangle (14.0f, 16.0f, 6.0f, 4.0f, 1.2f);
            return p;
        }

        juce::Path steps()
        {
            juce::Path p;
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 4; ++col)
                    if ((row + col) % 3 != 1)
                        p.addRoundedRectangle (3.5f + static_cast<float> (col) * 4.5f, 5.0f + static_cast<float> (row) * 5.0f, 3.5f, 3.5f, 0.8f);
            return p;
        }

        juce::Path piano()
        {
            juce::Path p;
            p.addRoundedRectangle (4.0f, 5.0f, 5.0f, 3.0f, 1.0f);
            p.addRoundedRectangle (10.0f, 9.0f, 8.0f, 3.0f, 1.0f);
            p.addRoundedRectangle (7.0f, 13.0f, 6.0f, 3.0f, 1.0f);
            p.addRoundedRectangle (14.0f, 17.0f, 6.0f, 3.0f, 1.0f);
            return p;
        }

        juce::Path mixer()
        {
            juce::Path p;
            for (int i = 0; i < 3; ++i)
            {
                const auto x = 6.0f + static_cast<float> (i) * 6.0f;
                p.startNewSubPath (x, 4.5f);
                p.lineTo (x, 19.5f);
            }
            auto out = stroked (p, 1.4f);
            out.addRoundedRectangle (4.0f, 13.0f, 4.0f, 3.0f, 1.0f);
            out.addRoundedRectangle (10.0f, 7.0f, 4.0f, 3.0f, 1.0f);
            out.addRoundedRectangle (16.0f, 11.0f, 4.0f, 3.0f, 1.0f);
            return out;
        }

        juce::Path gear()
        {
            juce::Path p;
            const juce::Point<float> c (12.0f, 12.0f);
            for (int i = 0; i < 8; ++i)
            {
                const auto a = juce::MathConstants<float>::twoPi * static_cast<float> (i) / 8.0f;
                p.startNewSubPath (c.getPointOnCircumference (5.5f, a));
                p.lineTo (c.getPointOnCircumference (8.0f, a));
            }
            auto out = stroked (p, 2.6f);
            juce::Path ring;
            ring.addEllipse (6.5f, 6.5f, 11.0f, 11.0f);
            out.addPath (stroked (ring, 1.8f));
            return out;
        }

        juce::Path wave()
        {
            juce::Path p;
            const float heights[] { 3, 7, 11, 6, 13, 9, 4, 8, 5 };
            for (int i = 0; i < 9; ++i)
            {
                const auto x = 4.0f + static_cast<float> (i) * 2.0f;
                p.startNewSubPath (x, 12.0f - heights[i] * 0.5f);
                p.lineTo (x, 12.0f + heights[i] * 0.5f);
            }
            return stroked (p, 1.3f);
        }

        juce::Path plug()
        {
            juce::Path p;
            p.startNewSubPath (9.0f, 4.0f);
            p.lineTo (9.0f, 8.0f);
            p.startNewSubPath (15.0f, 4.0f);
            p.lineTo (15.0f, 8.0f);
            p.startNewSubPath (6.0f, 8.0f);
            p.lineTo (18.0f, 8.0f);
            p.lineTo (18.0f, 11.0f);
            p.quadraticTo (18.0f, 16.0f, 12.0f, 16.0f);
            p.quadraticTo (6.0f, 16.0f, 6.0f, 11.0f);
            p.closeSubPath();
            p.startNewSubPath (12.0f, 16.0f);
            p.lineTo (12.0f, 20.0f);
            return stroked (p, 1.6f);
        }

        juce::Path drum()
        {
            juce::Path p;
            p.addEllipse (5.0f, 6.0f, 14.0f, 5.0f);
            p.startNewSubPath (5.0f, 8.5f);
            p.lineTo (5.0f, 15.5f);
            p.quadraticTo (12.0f, 21.0f, 19.0f, 15.5f);
            p.lineTo (19.0f, 8.5f);
            return stroked (p, 1.6f);
        }

        juce::Path keys()
        {
            juce::Path p;
            p.addRoundedRectangle (4.0f, 5.0f, 16.0f, 14.0f, 1.5f);
            for (int i = 1; i < 4; ++i)
            {
                p.startNewSubPath (4.0f + static_cast<float> (i) * 4.0f, 12.0f);
                p.lineTo (4.0f + static_cast<float> (i) * 4.0f, 19.0f);
            }
            auto out = stroked (p, 1.4f);
            for (int i : { 0, 1, 2 })
                out.addRectangle (6.6f + static_cast<float> (i) * 4.0f, 5.0f, 2.8f, 7.0f);
            return out;
        }

        juce::Path star()
        {
            juce::Path p;
            p.addStar ({ 12.0f, 12.5f }, 5, 4.0f, 9.0f, 0.0f);
            return p;
        }

        juce::Path search()
        {
            juce::Path p;
            p.addEllipse (5.0f, 5.0f, 10.0f, 10.0f);
            p.startNewSubPath (13.5f, 13.5f);
            p.lineTo (19.0f, 19.0f);
            return stroked (p, 1.8f);
        }

        juce::Path sparkle()
        {
            // A four-point star with a small companion star: filled shapes on the 24 px grid.
            const auto star = [] (juce::Path& p, float cx, float cy, float r)
            {
                const auto k = r * 0.28f;
                p.startNewSubPath (cx, cy - r);
                p.quadraticTo (cx + k, cy - k, cx + r, cy);
                p.quadraticTo (cx + k, cy + k, cx, cy + r);
                p.quadraticTo (cx - k, cy + k, cx - r, cy);
                p.quadraticTo (cx - k, cy - k, cx, cy - r);
                p.closeSubPath();
            };
            juce::Path p;
            star (p, 10.5f, 13.0f, 7.5f);
            star (p, 18.0f, 6.0f, 3.5f);
            return p;
        }

        juce::Path look()
        {
            // A circle split into a filled and an outlined half.
            juce::Path ring;
            ring.addEllipse (4.5f, 4.5f, 15.0f, 15.0f);
            auto p = stroked (ring, 1.8f);
            juce::Path half;
            half.addPieSegment (4.5f, 4.5f, 15.0f, 15.0f, 0.0f, juce::MathConstants<float>::pi, 0.0f);
            p.addPath (half);
            return p;
        }

        juce::Path send()
        {
            juce::Path p;
            p.startNewSubPath (12.0f, 19.0f);
            p.lineTo (12.0f, 6.0f);
            p.startNewSubPath (6.5f, 11.0f);
            p.lineTo (12.0f, 5.5f);
            p.lineTo (17.5f, 11.0f);
            return stroked (p, 2.0f);
        }

        juce::Path noteTools()
        {
            // One long note at the left fanning out into three short ones: the tools reshape notes.
            juce::Path out;
            out.addRoundedRectangle (2.5f, 10.0f, 7.0f, 4.0f, 1.2f);
            out.addRoundedRectangle (14.0f, 4.0f, 7.5f, 3.5f, 1.2f);
            out.addRoundedRectangle (14.0f, 10.25f, 7.5f, 3.5f, 1.2f);
            out.addRoundedRectangle (14.0f, 16.5f, 7.5f, 3.5f, 1.2f);
            juce::Path fan;
            fan.startNewSubPath (9.5f, 12.0f);
            fan.lineTo (13.0f, 5.75f);
            fan.startNewSubPath (9.5f, 12.0f);
            fan.lineTo (13.0f, 12.0f);
            fan.startNewSubPath (9.5f, 12.0f);
            fan.lineTo (13.0f, 18.25f);
            out.addPath (stroked (fan, 1.2f));
            return out;
        }

        juce::Path chords()
        {
            // Three note heads stacked in thirds, sharing one stem: a chord.
            juce::Path out;
            out.addEllipse (5.0f, 15.0f, 8.0f, 6.0f);
            out.addEllipse (5.0f, 9.5f, 8.0f, 6.0f);
            out.addEllipse (5.0f, 4.0f, 8.0f, 6.0f);
            out.addRoundedRectangle (12.0f, 2.0f, 1.8f, 16.5f, 0.9f);
            return out;
        }

        juce::Path lyrics()
        {
            // Three lines of text of falling length inside a speech bubble's outline.
            juce::Path out;
            out.addRoundedRectangle (5.0f, 5.5f, 12.0f, 1.8f, 0.9f);
            out.addRoundedRectangle (5.0f, 9.5f, 10.0f, 1.8f, 0.9f);
            out.addRoundedRectangle (5.0f, 13.5f, 7.0f, 1.8f, 0.9f);
            juce::Path bubble;
            bubble.addRoundedRectangle (2.0f, 2.0f, 18.0f, 15.0f, 3.0f);
            bubble.startNewSubPath (6.0f, 17.0f);
            bubble.lineTo (5.0f, 21.0f);
            bubble.lineTo (10.0f, 17.0f);
            juce::PathStrokeType (1.4f).createStrokedPath (bubble, bubble);
            out.addPath (bubble);
            return out;
        }

        juce::Path noteColour()
        {
            // A note bar with a round colour chip on it.
            juce::Path out;
            out.addRoundedRectangle (2.5f, 13.0f, 15.0f, 5.0f, 1.5f);
            out.addEllipse (13.0f, 3.5f, 8.5f, 8.5f);
            return out;
        }

        juce::Path magnet()
        {
            juce::Path p;
            p.startNewSubPath (6.0f, 5.0f);
            p.lineTo (6.0f, 12.0f);
            p.quadraticTo (6.0f, 18.5f, 12.0f, 18.5f);
            p.quadraticTo (18.0f, 18.5f, 18.0f, 12.0f);
            p.lineTo (18.0f, 5.0f);
            auto out = stroked (p, 3.0f);
            return out;
        }

        // ------------------------------------------------------------- guided workflow icons
        namespace
        {
            /** Line icon from SVG path data on the 24 px grid (drawn for Music Studio, ADR-0077). */
            juce::Path line (const char* svg, float width = 1.6f)
            {
                juce::Path p = juce::Drawable::parseSVGPath (svg);
                juce::Path out;
                juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
                return out;
            }

            juce::Path withCircle (juce::Path p, float cx, float cy, float r, bool filledDot = false, float width = 1.6f)
            {
                juce::Path c;
                c.addEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
                if (filledDot)
                    p.addPath (c);
                else
                {
                    juce::Path s;
                    juce::PathStrokeType (width).createStrokedPath (s, c);
                    p.addPath (s);
                }
                return p;
            }
        }

        juce::Path guide()     { return withCircle (line ("M15.5 8.5 L13.5 13.5 L8.5 15.5 L10.5 10.5 Z"), 12.0f, 12.0f, 9.0f); }
        juce::Path listen()    { return line ("M5 14 V12 A7 7 0 0 1 19 12 V14 M3.5 15 Q3.5 13.5 5 13.5 H6 Q7.5 13.5 7.5 15 V18.5 Q7.5 20 6 20 H5 Q3.5 20 3.5 18.5 Z M16.5 15 Q16.5 13.5 18 13.5 H19 Q20.5 13.5 20.5 15 V18.5 Q20.5 20 19 20 H18 Q16.5 20 16.5 18.5 Z"); }
        juce::Path correct()   { return withCircle (line ("M3 15 C6 15 7 8 10 8 S13 17 16 17 S19 12 21 12"), 10.0f, 8.0f, 1.8f, true); }
        juce::Path control()   { return withCircle (line ("M4 20 V4 M4 20 H20 M4 20 L12 12 C14 10 17 9 20 8.5"), 12.0f, 12.0f, 1.6f, true); }
        juce::Path limit()     { return line ("M3 6 H5.5 M8 6 H10.5 M13 6 H15.5 M18 6 H21 M3 15 L5.5 10 L8 19 L10.5 7 L13 17 L15.5 10 L18 18 L21 12"); }
        juce::Path measure()   { return line ("M5 20 V15 M9.5 20 V9 M14 20 V12 M18.5 20 V6 M3 3.5 H21"); }
        juce::Path verify()    { return line ("M12 3 L19 6 V11 C19 16 16 19 12 21 C8 19 5 16 5 11 V6 Z M8.5 12 L11 14.5 L15.5 9.5"); }
        juce::Path exportFile(){ return line ("M14 3 H7 A2 2 0 0 0 5 5 V19 A2 2 0 0 0 7 21 H17 A2 2 0 0 0 19 19 V8 Z M14 3 V8 H19 M12 11 V17 M9.5 14.5 L12 17 L14.5 14.5"); }
        juce::Path mono()      { return line ("M3 7 L9 12 L3 17 M21 7 L15 12 L21 17 M9 12 H15"); }
        juce::Path reference() { return line ("M3 9 H5 L6.5 6 L8.5 12 L10 9 H11 M13 15 H15 L16.5 12 L18.5 18 L20 15 H21 M12 4 V20"); }
        juce::Path stage()     { return withCircle (line ("M3 18 A9 9 0 0 1 21 18 M7.5 18 A4.5 4.5 0 0 1 16.5 18"), 12.0f, 9.0f, 1.6f, true); }
        juce::Path eqCurve()   { return line ("M2 14 H5 C7.5 14 7.5 6 10 6 S12.5 14 15 14 C16.5 14 16.5 17 18 17 S19.5 14 22 14"); }
        juce::Path clash()     { return line ("M2 18 C4.5 18 5.5 8 8 8 S11 18 14 18 M9 18 C11.5 18 12.5 8 15 8 S18.5 18 22 18"); }
        juce::Path check()     { return line ("M5 12.5 L9.5 17 L19 7.5", 2.0f); }
        juce::Path alert()     { return withCircle (line ("M12 6 V14", 2.2f), 12.0f, 18.0f, 1.3f, true); }
        juce::Path sine()      { return line ("M2 12 C4.5 4 7 4 9.5 12 S14.5 20 17 12 S20.5 7 22 7"); }
        juce::Path triangle()  { return line ("M2 16 L7 7 L12 16 L17 7 L22 16"); }
        juce::Path square()    { return line ("M2 16 H5 V8 H11 V16 H17 V8 H22"); }
        juce::Path saw()       { return line ("M2 16 L10 7 V16 L18 7 V16 H22"); }
        juce::Path pulse()     { return line ("M2 16 H4 V8 H7 V16 H14 V8 H17 V16 H22"); }
        juce::Path noise()     { return line ("M2 12 L3.5 8 L5 15 L6.5 6 L8 16 L9.5 10 L11 14 L12.5 6 L14 15 L15.5 10 L17 16 L18.5 9 L20 14 L22 11", 1.3f); }
        juce::Path envelope()  { return line ("M3 19 L7 6 L11 12 H17 L21 19"); }
        juce::Path lfo()       { return line ("M2 12 C4 7 6 7 8 12 S12 17 14 12 S18 7 20 12 M19 5 L21 7 L19 9"); }
        juce::Path filter()    { return line ("M3 9 H12 C15 9 16 10 17 13 L21 19"); }
        juce::Path tempo()     { return line ("M9 3 H15 L18 21 H6 Z M12 15 L16 7"); }
        juce::Path sections()
        {
            juce::Path out;
            juce::Path boxes;
            boxes.addRoundedRectangle (2.0f, 8.0f, 5.0f, 8.0f, 1.0f);
            boxes.addRoundedRectangle (8.5f, 8.0f, 7.0f, 8.0f, 1.0f);
            boxes.addRoundedRectangle (17.0f, 8.0f, 5.0f, 8.0f, 1.0f);
            juce::PathStrokeType (1.6f).createStrokedPath (out, boxes);
            return out;
        }

        juce::Path fretboard()
        {
            juce::Path p;
            p.addRoundedRectangle (3.0f, 5.0f, 18.0f, 14.0f, 1.5f);
            // Three horizontal strings + two vertical fret wires
            for (float y : { 8.5f, 12.0f, 15.5f })
            {
                p.startNewSubPath (3.0f, y);
                p.lineTo (21.0f, y);
            }
            for (float x : { 9.0f, 15.0f })
            {
                p.startNewSubPath (x, 5.0f);
                p.lineTo (x, 19.0f);
            }
            auto out = stroked (p, 1.35f);
            out.addEllipse (10.5f, 10.5f, 3.0f, 3.0f);   // centre fret dot inlay
            return out;
        }

        juce::Path starter()
        {
            // Four rhythmic pulse bars (kick, snare, hat, groove) with a small top-right accent spark.
            juce::Path out;
            out.addRoundedRectangle (3.0f, 12.0f, 3.2f, 8.5f, 1.2f);
            out.addRoundedRectangle (8.2f, 7.5f, 3.2f, 13.0f, 1.2f);
            out.addRoundedRectangle (13.4f, 10.0f, 3.2f, 10.5f, 1.2f);
            out.addRoundedRectangle (18.6f, 14.0f, 2.8f, 6.5f, 1.2f);
            // Small four-point spark above the groove bars
            out.startNewSubPath (18.0f, 2.5f);
            out.lineTo (19.0f, 5.5f);
            out.lineTo (22.0f, 6.5f);
            out.lineTo (19.0f, 7.5f);
            out.lineTo (18.0f, 10.5f);
            out.lineTo (17.0f, 7.5f);
            out.lineTo (14.0f, 6.5f);
            out.lineTo (17.0f, 5.5f);
            out.closeSubPath();
            return out;
        }

    }

    void drawIcon (juce::Graphics& g, const juce::Path& icon, juce::Rectangle<float> box, juce::Colour c, bool filled)
    {
        const auto transform = juce::RectanglePlacement (juce::RectanglePlacement::centred)
                                   .getTransformToFit ({ 0.0f, 0.0f, 24.0f, 24.0f }, box);
        g.setColour (c);
        if (filled)
            g.fillPath (icon, transform);
        else
            g.strokePath (icon, juce::PathStrokeType (1.6f), transform);
    }

    juce::String gainToDbText (float gain)
    {
        if (gain <= 0.00001f)
            return "-inf";
        const auto db = juce::Decibels::gainToDecibels (gain);
        return (db > 0.05f ? "+" : "") + juce::String (db, 1);
    }

    // ---------------------------------------------------------------------------------
    IconButton::IconButton (const juce::String& name, juce::Path i, const juce::Colour& on)
        : juce::Button (name), icon (std::move (i)), onColour (&on)
    {
        setTooltip (name);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void IconButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();

        juce::Colour fill = flat ? juce::Colours::transparentBlack : colour::control;
        if (on)
            fill = onColour->withAlpha (0.18f);
        if (down)
            fill = on ? onColour->withAlpha (0.28f) : colour::controlDown;
        else if (highlighted)
            fill = on ? onColour->withAlpha (0.24f) : colour::controlHover;

        g.setColour (fill);
        g.fillRoundedRectangle (r, size::radius);
        if (! flat || on)
        {
            g.setColour (on ? onColour->withAlpha (0.55f) : colour::hairline.brighter (0.12f));
            g.drawRoundedRectangle (r, size::radius, 1.0f);
        }

        auto content = getLocalBounds().toFloat();
        const auto iconSize = std::min (18.0f, content.getHeight() - 8.0f);
        auto iconColour = on ? *onColour : (isEnabled() ? colour::text : colour::textFaint);
        if (! on && ! highlighted && isEnabled())
            iconColour = colour::textDim.interpolatedWith (colour::text, 0.4f);

        if (label.isEmpty())
        {
            drawIcon (g, icon, content.withSizeKeepingCentre (iconSize, iconSize), iconColour, filled);
            return;
        }

        const auto f = font (type::label, Weight::medium);
        const auto textWidth = juce::GlyphArrangement::getStringWidth (f, label);
        const auto total = iconSize + 6.0f + textWidth;
        auto row = content.withSizeKeepingCentre (total, content.getHeight());
        drawIcon (g, icon, row.removeFromLeft (iconSize).withSizeKeepingCentre (iconSize, iconSize), iconColour, filled);
        row.removeFromLeft (6.0f);
        g.setColour (on ? colour::text : iconColour);
        g.setFont (f);
        g.drawText (label, row, juce::Justification::centredLeft);
    }

    PillToggle::PillToggle (const juce::String& labelText, const juce::Colour& on) : juce::Button (labelText), onColour (&on)
    {
        setClickingTogglesState (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void PillToggle::paintButton (juce::Graphics& g, bool highlighted, bool down)
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        g.setColour (on ? *onColour : down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
        g.fillRoundedRectangle (r, size::radiusSmall);
        if (! on)
        {
            g.setColour (colour::hairline.brighter (0.12f));
            g.drawRoundedRectangle (r, size::radiusSmall, 1.0f);
        }
        g.setColour (on ? colour::canvas : colour::textDim);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText (getButtonText(), r, juce::Justification::centred);
    }

    // ---------------------------------------------------------------------------------
    PillSwitch::PillSwitch (const juce::String& onLabel, const juce::String& offLabel, const juce::Colour& onColourToken)
        : juce::Button (onLabel),
          labelOn (onLabel),
          labelOff (offLabel.isNotEmpty() ? offLabel : onLabel),
          onColour (&onColourToken)
    {
        setClickingTogglesState (true);
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTitle (onLabel);
    }

    void PillSwitch::setLabels (const juce::String& onText, const juce::String& offText)
    {
        labelOn = onText;
        labelOff = offText.isNotEmpty() ? offText : onText;
        repaint();
    }

    bool PillSwitch::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
        {
            triggerClick();
            return true;
        }
        return juce::Button::keyPressed (k);
    }

    void PillSwitch::paintButton (juce::Graphics& g, bool highlighted, bool down)
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();

        if (framedRightThumb)
        {
            const float cardR = std::min (9.0f, bounds.getHeight() * 0.28f);
            auto cardFill = down ? colour::controlDown : highlighted ? colour::controlHover : colour::control;
            if (! isEnabled())
                cardFill = cardFill.withMultipliedAlpha (0.5f);
            g.setColour (cardFill);
            g.fillRoundedRectangle (bounds, cardR);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (bounds, cardR, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float trackH = std::clamp (bounds.getHeight() * 0.56f, 12.0f, 22.0f);
            const float trackW = trackH * 1.75f;
            const float padX = std::max (6.0f, bounds.getHeight() * 0.22f);
            const auto track = juce::Rectangle<float> (bounds.getRight() - padX - trackW,
                                                       bounds.getCentreY() - trackH * 0.5f,
                                                       trackW, trackH);
            const float trackR = trackH * 0.5f;

            auto trackFill = on ? *onColour : colour::canvas;
            if (! isEnabled())
                trackFill = trackFill.withMultipliedAlpha (0.45f);
            g.setColour (trackFill);
            g.fillRoundedRectangle (track, trackR);
            g.setColour (on ? *onColour : colour::lineStrong);
            g.drawRoundedRectangle (track.reduced (0.5f), trackR, 1.0f);

            const float thumbD = std::max (6.0f, trackH - 6.0f);
            const float thumbX = on ? (track.getRight() - thumbD - 3.0f) : (track.getX() + 3.0f);
            const auto thumb = juce::Rectangle<float> (thumbX, track.getCentreY() - thumbD * 0.5f, thumbD, thumbD);
            g.setColour (on ? colour::onAccent : colour::text);
            g.fillEllipse (thumb);

            const auto labelArea = juce::Rectangle<float> (bounds.getX() + padX, bounds.getY(),
                                                           std::max (8.0f, track.getX() - bounds.getX() - padX - 4.0f),
                                                           bounds.getHeight());
            g.setColour (isEnabled() ? (on ? colour::text : colour::textDim) : colour::textFaint);
            g.setFont (font (std::clamp (bounds.getHeight() * 0.36f, 9.5f, 14.0f), Weight::semibold));
            g.drawText (on ? labelOn : labelOff, labelArea, juce::Justification::centredLeft, true);
            return;
        }

        const auto inner = bounds.reduced (0.5f);
        const float trackH = std::min (inner.getHeight() - 4.0f, 18.0f);
        const float trackW = trackH * 1.85f;
        const auto track = juce::Rectangle<float> (inner.getX() + 4.0f, inner.getCentreY() - trackH * 0.5f, trackW, trackH);
        const float trackR = trackH * 0.5f;

        // Track fill: distinct active fill + visible outline so state is legible even in monochrome
        auto trackFill = on ? *onColour : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::canvas);
        if (! isEnabled())
            trackFill = trackFill.withMultipliedAlpha (0.45f);
        g.setColour (trackFill);
        g.fillRoundedRectangle (track, trackR);
        g.setColour (on ? onColour->brighter (0.18f) : colour::lineStrong);
        g.drawRoundedRectangle (track.reduced (0.5f), trackR, 1.2f);

        // Moving thumb: left = off, right = on
        const float thumbD = trackH - 4.0f;
        const float thumbX = on ? (track.getRight() - thumbD - 2.0f) : (track.getX() + 2.0f);
        const auto thumb = juce::Rectangle<float> (thumbX, track.getY() + 2.0f, thumbD, thumbD);
        g.setColour (on ? colour::onAccent : colour::text);
        g.fillEllipse (thumb);
        g.setColour (on ? colour::canvas.withAlpha (0.25f) : colour::hairline);
        g.drawEllipse (thumb, 1.0f);

        // Label to the right of the pill track
        const auto labelArea = inner.withTrimmedLeft (trackW + 10.0f);
        if (labelArea.getWidth() > 8.0f)
        {
            g.setColour (isEnabled() ? (on ? colour::text : colour::textDim) : colour::textFaint);
            g.setFont (font (type::caption, on ? Weight::semibold : Weight::medium));
            g.drawText (on ? labelOn : labelOff, labelArea, juce::Justification::centredLeft, true);
        }

        // Visible keyboard focus ring
        if (hasKeyboardFocus (false))
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (inner, size::radiusSmall, 1.8f);
        }
    }

    // ---------------------------------------------------------------------------------
    float LevelMeter::toPosition (float gain) noexcept
    {
        // -60 dB .. +6 dB mapped with a gentle curve so the top 20 dB get most of the height.
        if (gain <= 0.001f)
            return 0.0f;
        const auto db = juce::jlimit (-60.0f, 6.0f, juce::Decibels::gainToDecibels (gain));
        const auto x = (db + 60.0f) / 66.0f;
        return std::pow (x, 1.6f);
    }

    void LevelMeter::setLevels (float left, float right)
    {
        constexpr float decay = 0.86f;
        constexpr int holdFrames = 45;

        levelL = std::max (left, levelL * decay);
        levelR = std::max (right, levelR * decay);

        if (left >= holdL) { holdL = left; holdTicksL = holdFrames; } else if (--holdTicksL <= 0) holdL *= 0.95f;
        if (right >= holdR) { holdR = right; holdTicksR = holdFrames; } else if (--holdTicksR <= 0) holdR *= 0.95f;

        clipped = clipped || left > 1.0f || right > 1.0f;
        repaint();
    }

    void LevelMeter::drawBar (juce::Graphics& g, juce::Rectangle<float> r, float level, float hold) const
    {
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (r, 1.5f);

        const auto h = r.getHeight();
        const auto top = r.getBottom() - h * toPosition (level);
        if (top < r.getBottom())
        {
            juce::ColourGradient grad (colour::meterHigh, r.getX(), r.getY(), colour::meterLow, r.getX(), r.getBottom(), false);
            grad.addColour (1.0 - toPosition (juce::Decibels::decibelsToGain (0.0f)), colour::meterHigh);
            grad.addColour (1.0 - toPosition (juce::Decibels::decibelsToGain (-6.0f)), colour::meterMid);
            grad.addColour (1.0 - toPosition (juce::Decibels::decibelsToGain (-18.0f)), colour::meterLow);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r.withTop (top), 1.5f);
        }

        if (hold > 0.001f)
        {
            const auto y = r.getBottom() - h * toPosition (hold);
            g.setColour (hold > 1.0f ? colour::meterHigh : colour::text.withAlpha (0.8f));
            g.fillRect (r.getX(), y, r.getWidth(), 1.5f);
        }
    }

    void LevelMeter::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        auto clipLed = r.removeFromTop (4.0f);
        r.removeFromTop (2.0f);

        g.setColour (clipped ? colour::meterHigh : colour::meterTrack);
        g.fillRoundedRectangle (clipLed, 1.0f);

        if (scale && r.getWidth() > 30.0f)
        {
            auto scaleArea = r.removeFromRight (18.0f);
            g.setFont (monoFont (9.0f));
            for (float db : { 0.0f, -6.0f, -12.0f, -24.0f, -48.0f })
            {
                const auto y = r.getBottom() - r.getHeight() * toPosition (juce::Decibels::decibelsToGain (db));
                g.setColour (colour::textFaint);
                g.drawText (juce::String (static_cast<int> (-db)), scaleArea.withY (y - 5.0f).withHeight (10.0f), juce::Justification::centredRight);
            }
        }

        const auto gap = 2.0f;
        const auto w = (r.getWidth() - gap) * 0.5f;
        drawBar (g, r.withWidth (w), levelL, holdL);
        drawBar (g, r.withX (r.getX() + w + gap).withWidth (w), levelR, holdR);
    }

    // ---------------------------------------------------------------------------------
    Knob::Knob (double min, double max, double defaultValue, const juce::Colour& fillToken)
        : juce::Slider (juce::Slider::RotaryVerticalDrag, juce::Slider::NoTextBox), fill (&fillToken)
    {
        setRange (min, max, 0.0);
        setValue (defaultValue, juce::dontSendNotification);
        setDoubleClickReturnValue (true, defaultValue);
        setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        setMouseDragSensitivity (160);
        setVelocityBasedMode (false);
        setWantsKeyboardFocus (true);
        setColour (juce::Slider::rotarySliderFillColourId, *fill);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    bool Knob::keyPressed (const juce::KeyPress& k)
    {
        const double stepFrac = k.getModifiers().isShiftDown() ? 0.005 : 0.025;
        const double curProp = valueToProportionOfLength (getValue());
        const int code = k.getKeyCode();
        if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
        {
            setValue (proportionOfLengthToValue (juce::jlimit (0.0, 1.0, curProp + stepFrac)), juce::sendNotificationSync);
            return true;
        }
        if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
        {
            setValue (proportionOfLengthToValue (juce::jlimit (0.0, 1.0, curProp - stepFrac)), juce::sendNotificationSync);
            return true;
        }
        if (code == juce::KeyPress::homeKey)
        {
            setValue (getMinimum(), juce::sendNotificationSync);
            return true;
        }
        if (code == juce::KeyPress::endKey)
        {
            setValue (getMaximum(), juce::sendNotificationSync);
            return true;
        }
        if (code == juce::KeyPress::returnKey && isDoubleClickReturnEnabled())
        {
            setValue (getDoubleClickReturnValue(), juce::sendNotificationSync);
            return true;
        }
        return juce::Slider::keyPressed (k);
    }

    // ---------------------------------------------------------------------------------
    DragNumber::DragNumber (double mn, double mx, double st, int dec) : min (mn), max (mx), step (st), decimals (dec)
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        setRepaintsOnMouseActivity (true);
    }

    void DragNumber::setValue (double v, bool notify)
    {
        v = juce::jlimit (min, max, std::round (v / step) * step);
        if (std::abs (v - value) < step * 0.5)
            return;
        value = v;
        repaint();
        if (notify && onChange)
            onChange (value);
    }

    void DragNumber::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        drawSunkenField (g, r);
        if (isMouseOverOrDragging())
        {
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius, 1.0f);
        }

        auto content = r.reduced (8.0f, 2.0f);
        if (caption.isNotEmpty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption - 1.0f, Weight::semibold));
            g.drawText (caption.toUpperCase(), content.removeFromTop (12.0f), juce::Justification::centredLeft);
        }

        g.setColour (colour::text);
        g.setFont (monoFont (caption.isNotEmpty() ? 15.0f : 14.0f));
        g.drawText (juce::String (value, decimals) + suffix, content, juce::Justification::centredLeft);
    }

    void DragNumber::mouseDown (const juce::MouseEvent& e)
    {
        dragStartValue = value;
        gestureStarted = false;
        if (e.mods.isPopupMenu() && onRightClick)
            onRightClick();
    }

    void DragNumber::mouseDrag (const juce::MouseEvent& e)
    {
        if (! e.mouseWasDraggedSinceMouseDown() || e.mods.isPopupMenu())
            return;
        if (! gestureStarted)
        {
            gestureStarted = true;   // one undo step per drag, none for a plain click
            if (onGestureStart)
                onGestureStart();
        }
        const auto fine = e.mods.isShiftDown() ? 0.1 : 1.0;
        setValue (dragStartValue - e.getDistanceFromDragStartY() * step * fine * (decimals > 0 ? 1.0 : 0.5), true);
    }

    void DragNumber::mouseUp (const juce::MouseEvent& e)
    {
        // A click without a drag types the value (ADR-0056): the field is a text box too.
        if (! e.mouseWasDraggedSinceMouseDown() && ! e.mods.isPopupMenu())
            showEditor();
    }

    void DragNumber::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
    {
        if (onGestureStart)
            onGestureStart();
        setValue (value + (w.deltaY > 0 ? step : -step), true);
    }

    void DragNumber::mouseDoubleClick (const juce::MouseEvent&) { showEditor(); }

    std::optional<double> DragNumber::parse (const juce::String& typed)
    {
        // Accepts "128", "128.5", "128,5", " 128 bpm"; anything without a number is not a value.
        const auto text = typed.trim().replaceCharacter (',', '.');
        const auto number = text.initialSectionContainingOnly ("0123456789.-+");
        if (! number.containsAnyOf ("0123456789"))
            return std::nullopt;
        return number.getDoubleValue();
    }

    void DragNumber::showEditor()
    {
        if (editor != nullptr)
        {
            editor->grabKeyboardFocus();
            return;
        }
        editor = std::make_unique<juce::TextEditor>();
        editor->setFont (monoFont (14.0f));
        editor->setJustification (juce::Justification::centredLeft);
        editor->setInputRestrictions (12, "0123456789.,-+ bpmBPM");
        editor->setText (juce::String (value, decimals), false);
        editor->setTitle (caption.isNotEmpty() ? caption : juce::String ("Value"));
        editor->setTooltip ("Type a value and press Enter (Esc cancels)");
        editor->setBounds (getLocalBounds());
        addAndMakeVisible (*editor);
        editor->selectAll();
        editor->grabKeyboardFocus();

        auto finish = [this] (bool apply)
        {
            if (editor == nullptr || closing)
                return;
            closing = true;
            const auto typed = apply ? parse (editor->getText()) : std::nullopt;
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<DragNumber> (this), typed]
            {
                if (safe == nullptr)
                    return;
                if (typed.has_value())
                {
                    const auto next = juce::jlimit (safe->min, safe->max, std::round (*typed / safe->step) * safe->step);
                    if (std::abs (next - safe->value) >= safe->step * 0.5)
                    {
                        if (safe->onGestureStart)
                            safe->onGestureStart();
                        safe->setValue (next, true);
                    }
                }
                safe->editor.reset();
                safe->closing = false;
                safe->repaint();
            });
        };
        editor->onReturnKey = [finish] { finish (true); };
        editor->onFocusLost = [finish] { finish (true); };
        editor->onEscapeKey = [finish] { finish (false); };
    }

    // ---------------------------------------------------------------------------------
    Segmented::Segmented (std::vector<Item> i) : items (std::move (i))
    {
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    bool Segmented::keyPressed (const juce::KeyPress& k)
    {
        if (items.empty())
            return false;
        const int n = static_cast<int> (items.size());
        if (k == juce::KeyPress::rightKey || k == juce::KeyPress::downKey)
        {
            setSelected ((selected + 1) % n, true);
            return true;
        }
        if (k == juce::KeyPress::leftKey || k == juce::KeyPress::upKey)
        {
            setSelected ((selected + n - 1) % n, true);
            return true;
        }
        if (k == juce::KeyPress::homeKey)
        {
            setSelected (0, true);
            return true;
        }
        if (k == juce::KeyPress::endKey)
        {
            setSelected (n - 1, true);
            return true;
        }
        return false;
    }

    void Segmented::setSelected (int index, bool notify)
    {
        index = juce::jlimit (0, static_cast<int> (items.size()) - 1, index);
        if (index == selected)
            return;
        selected = index;
        repaint();
        if (notify && onChange)
            onChange (selected);
    }

    int Segmented::indexAt (juce::Point<int> p) const
    {
        if (items.empty() || ! getLocalBounds().contains (p))
            return -1;
        for (int i = 0; i < static_cast<int> (items.size()); ++i)
            if (cellArea (i).getRight() > static_cast<float> (p.x))
                return i;
        return static_cast<int> (items.size()) - 1;
    }

    juce::Rectangle<float> Segmented::cellArea (int index) const
    {
        const auto r = getLocalBounds().toFloat();
        const auto n = static_cast<int> (items.size());
        if (n == 0)
            return r;
        const auto equal = r.getWidth() / static_cast<float> (n);
        const auto f = font (type::label, Weight::medium);
        std::vector<float> want;
        bool overflow = false;
        for (const auto& item : items)
        {
            const bool textOnly = item.icon.isEmpty();
            const auto w = textOnly ? juce::GlyphArrangement::getStringWidth (f, item.label) + 12.0f : equal;
            overflow = overflow || (textOnly && w > equal);
            want.push_back (w);
        }
        if (! overflow)
            return { r.getX() + equal * static_cast<float> (index), r.getY(), equal, r.getHeight() };
        float total = 0.0f;
        for (auto w : want) total += w;
        const auto scale = r.getWidth() / std::max (1.0f, total);
        float x = r.getX();
        for (int i = 0; i < index; ++i)
            x += want[static_cast<size_t> (i)] * scale;
        return { x, r.getY(), want[static_cast<size_t> (index)] * scale, r.getHeight() };
    }

    void Segmented::mouseDown (const juce::MouseEvent& e)
    {
        if (const auto i = indexAt (e.getPosition()); i >= 0)
            setSelected (i, true);
    }

    void Segmented::mouseMove (const juce::MouseEvent& e)
    {
        const auto i = indexAt (e.getPosition());
        if (i != hover)
        {
            hover = i;
            repaint();
        }
    }

    juce::String Segmented::getTooltip()
    {
        if (hover < 0)
            return {};
        const auto& item = items[static_cast<size_t> (hover)];
        return item.tooltip.isEmpty() && compact && ! item.icon.isEmpty() ? item.label : item.tooltip;
    }

    juce::String Segmented::getTooltipTitle()
    {
        return hover >= 0 && items[static_cast<size_t> (hover)].label.length() > 2 ? items[static_cast<size_t> (hover)].label : juce::String();
    }

    void Segmented::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        if (accentSelected)
        {
            const float trackR = std::min (10.0f, r.getHeight() * 0.28f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, trackR);
            g.setColour (colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), trackR, 1.0f);
        }
        else
        {
            drawSunkenField (g, r);
        }

        const auto n = static_cast<int> (items.size());
        for (int i = 0; i < n; ++i)
        {
            const auto& item = items[static_cast<size_t> (i)];
            auto cell = cellArea (i).reduced (3.0f);
            const bool on = i == selected;
            const float cellR = accentSelected ? std::min (7.0f, cell.getHeight() * 0.25f) : (size::radius - 2.0f);

            if (accentSelected)
            {
                if (on)
                {
                    g.setColour (colour::accent);
                    g.fillRoundedRectangle (cell, cellR);
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (cell.reduced (0.5f), cellR, 1.0f);
                }
                else
                {
                    g.setColour (i == hover ? colour::controlHover : colour::control);
                    g.fillRoundedRectangle (cell, cellR);
                    g.setColour (colour::line);
                    g.drawRoundedRectangle (cell.reduced (0.5f), cellR, 1.0f);
                }
            }
            else if (on)
            {
                g.setColour (colour::control.brighter (0.06f));
                g.fillRoundedRectangle (cell, cellR);
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (cell.reduced (0.5f), cellR, 1.0f);
            }
            else if (i == hover)
            {
                g.setColour (colour::control.withAlpha (0.6f));
                g.fillRoundedRectangle (cell, cellR);
            }

            const auto f = font (accentSelected ? std::clamp (cell.getHeight() * 0.38f, 9.5f, 13.0f) : type::label,
                                 (accentSelected && on) ? Weight::semibold : Weight::medium);
            const bool hasIcon = ! item.icon.isEmpty();   // text-only segments use the whole cell
            const auto label = compact && hasIcon ? juce::String() : item.label;
            const auto textWidth = juce::GlyphArrangement::getStringWidth (f, label);
            const auto iconSize = hasIcon ? 16.0f : 0.0f;
            const auto total = iconSize + (label.isNotEmpty() ? (hasIcon ? 6.0f : 0.0f) + textWidth : 0.0f);
            auto row = cell.withSizeKeepingCentre (std::min (total, cell.getWidth()), cell.getHeight());
            const auto fg = accentSelected ? (on ? colour::onAccent : colour::text)
                                           : (on ? colour::text : colour::textDim);
            if (hasIcon)
                drawIcon (g, item.icon, row.removeFromLeft (iconSize).withSizeKeepingCentre (iconSize, iconSize),
                          (on && ! accentSelected) ? colour::accent : fg);
            if (label.isNotEmpty())
            {
                if (hasIcon)
                    row.removeFromLeft (6.0f);
                g.setColour (fg);
                g.setFont (f);
                g.drawText (label, row, hasIcon ? juce::Justification::centredLeft : juce::Justification::centred, false);
            }
        }
        if (hasKeyboardFocus (false))
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (r.reduced (0.5f), accentSelected ? std::min (10.0f, r.getHeight() * 0.28f) : size::radius, 1.5f);
        }
    }

    void SplitBar::paint (juce::Graphics& g)
    {
        const bool active = isMouseOverOrDragging();
        g.fillAll (colour::canvas);
        g.setColour (colour::hairline);
        g.fillRect (getLocalBounds().withHeight (1).withY (getHeight() / 2));
        // Grip: three dots in the middle, brighter while hovered or dragged.
        g.setColour (active ? colour::accent : colour::textFaint);
        const auto c = getLocalBounds().getCentre().toFloat();
        for (int i = -1; i <= 1; ++i)
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (c.translated (static_cast<float> (i) * 9.0f, 0.0f)));
    }
}
