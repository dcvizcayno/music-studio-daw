#include "FretboardView.h"
#include "InstrumentBrand.h"

#include <ms/dsp/PluckedString.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace ms::app
{
    using namespace ui;
    namespace fb = model::fretboard;

    namespace
    {
        constexpr int topBarHeight = size::panelHeaderHeight + 4;
        constexpr int subBarHeight = 34;
        constexpr int visibleFrets = 24;

        constexpr std::array<const char*, 12> rootLabels {
            "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"
        };

        struct QualityOption
        {
            const char* name;
            model::harmony::Quality quality;
            std::vector<int> intervals;
        };

        const std::vector<QualityOption>& manualQualities()
        {
            static const std::vector<QualityOption> list {
                { "Major",  model::harmony::Quality::major,          { 0, 4, 7 } },
                { "Minor",  model::harmony::Quality::minor,          { 0, 3, 7 } },
                { "7",      model::harmony::Quality::dominant,       { 0, 4, 7, 10 } },
                { "maj7",   model::harmony::Quality::major,          { 0, 4, 7, 11 } },
                { "m7",     model::harmony::Quality::minor,          { 0, 3, 7, 10 } },
                { "sus2",   model::harmony::Quality::major,          { 0, 2, 7 } },
                { "sus4",   model::harmony::Quality::major,          { 0, 5, 7 } },
                { "dim",    model::harmony::Quality::diminished,     { 0, 3, 6 } },
                { "5 (Pwr)",model::harmony::Quality::major,          { 0, 7 } },
            };
            return list;
        }

        // Authentic tapered fret geometry: blend between equal-temperament (1 - 2^(-f/12))
        // and linear spacing so low frets are generous while frets 15..24 stay clickable.
        float fretFraction (int fret, int maxFrets) noexcept
        {
            if (fret <= 0)
                return 0.0f;
            if (fret >= maxFrets)
                return 1.0f;
            const double lin = static_cast<double> (fret) / static_cast<double> (maxFrets);
            const double scaleMax = 1.0 - std::pow (2.0, -static_cast<double> (maxFrets) / 12.0);
            const double phys = (1.0 - std::pow (2.0, -static_cast<double> (fret) / 12.0)) / scaleMax;
            return static_cast<float> (0.58 * phys + 0.42 * lin);
        }

        bool isSingleInlay (int fret) noexcept
        {
            return fret == 3 || fret == 5 || fret == 7 || fret == 9 || fret == 15 || fret == 17 || fret == 19 || fret == 21;
        }

        bool isDoubleInlay (int fret) noexcept
        {
            return fret == 12 || fret == 24;
        }
    }

    // =================================================================================
    class FretboardView::NeckCanvas final : public juce::Component
    {
    public:
        explicit NeckCanvas (FretboardView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setWantsKeyboardFocus (false);
        }

        void paint (juce::Graphics& g) override
        {
            const auto& tuning = fb::builtInTunings()[static_cast<size_t> (owner.tuningIndex)];
            const int strings = tuning.stringCount();
            const auto key = owner.activeSongKey();
            const auto bounds = getLocalBounds().toFloat().reduced (space::sm, space::xs);
            if (bounds.getWidth() < 120.0f || bounds.getHeight() < 40.0f || strings <= 0)
                return;

            const auto layout = computeLayout (bounds, strings);
            const auto neckRect = layout.neck;

            // Sunken neck bed
            g.setColour (colour::raised);
            g.fillRoundedRectangle (neckRect, size::radiusSmall);
            g.setColour (colour::line);
            g.drawRoundedRectangle (neckRect.reduced (0.5f), size::radiusSmall, 1.0f);

            // Subtle fretboard inlay dots (3, 5, 7, 9, 12x2, 15, 17, 19, 21, 24x2)
            g.setColour (colour::lineStrong.withAlpha (currentLook().dark ? 0.55f : 0.40f));
            for (int f = 1; f <= visibleFrets; ++f)
            {
                const float xMid = 0.5f * (layout.fretX (f - 1) + layout.fretX (f));
                if (isSingleInlay (f))
                    g.fillEllipse (xMid - 4.0f, neckRect.getCentreY() - 4.0f, 8.0f, 8.0f);
                else if (isDoubleInlay (f))
                {
                    const float dy = neckRect.getHeight() * 0.24f;
                    g.fillEllipse (xMid - 3.8f, neckRect.getCentreY() - dy - 3.8f, 7.6f, 7.6f);
                    g.fillEllipse (xMid - 3.8f, neckRect.getCentreY() + dy - 3.8f, 7.6f, 7.6f);
                }
            }

            // Fret wires (nut / capo bar thicker at fret 0)
            for (int f = 1; f <= visibleFrets; ++f)
            {
                const float x = layout.fretX (f);
                g.setColour (f == 12 ? colour::lineStrong : colour::line);
                g.fillRect (x - 0.5f, neckRect.getY() + 1.0f, f == 12 ? 1.8f : 1.0f, neckRect.getHeight() - 2.0f);
            }
            // Nut or Capo bar at fret 0
            g.setColour (owner.capo > 0 ? colour::accent : colour::textDim);
            g.fillRoundedRectangle (layout.nutX - 2.5f, neckRect.getY() + 1.0f, 5.0f, neckRect.getHeight() - 2.0f, 1.5f);

            // Fret numbers along bottom rail
            g.setFont (monoFont (type::caption * 0.92f));
            for (int f = 0; f <= visibleFrets; ++f)
            {
                const float cx = f == 0 ? layout.openColX : 0.5f * (layout.fretX (f - 1) + layout.fretX (f));
                const bool marker = f == 0 || isSingleInlay (f) || isDoubleInlay (f);
                g.setColour (marker ? colour::textDim : colour::textFaint);
                const auto label = f == 0 ? (owner.capo > 0 ? ("C" + juce::String (owner.capo)) : juce::String ("0"))
                                          : juce::String (f);
                g.drawText (label, juce::Rectangle<float> (cx - 14.0f, layout.fretNumY, 28.0f, 16.0f),
                            juce::Justification::centred, false);
            }

            // Strings (standard TAB order: top row = highest string index N-1, bottom row = lowest string 0)
            for (int s = 0; s < strings; ++s)
            {
                const float y = layout.stringY (s, strings);
                const float weight = 1.0f + (1.0f - static_cast<float> (s) / static_cast<float> (std::max (1, strings - 1))) * (tuning.isBass ? 2.4f : 1.6f);
                g.setColour (colour::lineStrong.withAlpha (0.85f));
                g.fillRect (neckRect.getX(), y - weight * 0.5f, neckRect.getWidth(), weight);

                // Left headstock open-string label
                const int openMidi = fb::midiAt (tuning, s, 0, owner.capo);
                g.setFont (monoFont (type::caption));
                g.setColour (colour::textDim);
                g.drawText (juce::String (fb::noteName (openMidi, key)),
                            juce::Rectangle<float> (bounds.getX(), y - 9.0f, layout.headstockW - 4.0f, 18.0f),
                            juce::Justification::centredRight, false);
            }

            const float dotR = std::clamp (layout.stringStep * 0.37f, 6.5f, 11.5f);

            // Layer 1: Song-key scale overlay
            const auto activeVoicing = owner.effectiveVoicing();
            if (owner.showScale && key)
            {
                for (int s = 0; s < strings; ++s)
                {
                    const bool mutedOpen = activeVoicing && s < static_cast<int> (activeVoicing->frets.size())
                                           && activeVoicing->frets[static_cast<size_t> (s)] < 0;
                    const float y = layout.stringY (s, strings);
                    for (int f = 0; f <= visibleFrets; ++f)
                    {
                        if (f == 0 && mutedOpen)
                            continue;   // keep the muted 'x' marker completely unobstructed
                        const int midi = fb::midiAt (tuning, s, f, owner.capo);
                        if (midi < 0 || ! model::scale::inKey (midi, *key))
                            continue;
                        const bool tonic = model::scale::isTonic (midi, *key);
                        const float cx = layout.dotX (f);
                        const float r = tonic ? dotR : (dotR * 0.86f);
                        const auto fill = (tonic ? colour::band6 : colour::band3).withAlpha (tonic ? 0.30f : 0.16f);
                        const auto ring = (tonic ? colour::band6 : colour::band3).withAlpha (tonic ? 0.92f : 0.55f);
                        g.setColour (fill);
                        g.fillEllipse (cx - r, y - r, r * 2.0f, r * 2.0f);
                        g.setColour (ring);
                        g.drawEllipse (cx - r, y - r, r * 2.0f, r * 2.0f, tonic ? 1.5f : 1.0f);
                        drawDotLabel (g, midi, cx, y, r, colour::text.withAlpha (tonic ? 0.92f : 0.72f), key);
                    }
                }
            }

            // Layer 2: Active chord voicing (or user custom grip)
            if (const auto& voicing = activeVoicing)
            {
                // Draw subtle barre bar if >= 2 strings share the lowest fretted position
                if (voicing->baseFret > 0)
                {
                    int lowS = strings, highS = -1, count = 0;
                    for (int s = 0; s < strings && s < static_cast<int> (voicing->frets.size()); ++s)
                        if (voicing->frets[static_cast<size_t> (s)] == voicing->baseFret)
                        {
                            lowS = std::min (lowS, s);
                            highS = std::max (highS, s);
                            ++count;
                        }
                    if (count >= 2 && highS > lowS)
                    {
                        const float bx = layout.dotX (voicing->baseFret);
                        const float yTop = layout.stringY (highS, strings);
                        const float yBot = layout.stringY (lowS, strings);
                        g.setColour (colour::band5.withAlpha (0.28f));
                        g.fillRoundedRectangle (bx - dotR * 0.65f, yTop - dotR * 0.5f,
                                                dotR * 1.3f, (yBot - yTop) + dotR, dotR * 0.65f);
                    }
                }

                // Muted/open string marks and fretted chord dots
                const int rootPc = activeRootPitchClass();
                for (int s = 0; s < strings && s < static_cast<int> (voicing->frets.size()); ++s)
                {
                    const int f = voicing->frets[static_cast<size_t> (s)];
                    const float y = layout.stringY (s, strings);
                    if (f < 0)
                    {
                        g.setColour (colour::textDim);
                        g.setFont (monoFont (type::label));
                        g.drawText ("x", juce::Rectangle<float> (layout.openColX - 9.0f, y - 9.0f, 18.0f, 18.0f),
                                    juce::Justification::centred, false);
                        continue;
                    }
                    const int midi = fb::midiAt (tuning, s, f, owner.capo);
                    const bool isRoot = (midi >= 0 && ((midi % 12) == rootPc));
                    const float cx = layout.dotX (f);
                    const auto fill = owner.customGrip ? colour::band4 : (isRoot ? colour::accent : colour::band5);
                    g.setColour (fill);
                    g.fillEllipse (cx - dotR, y - dotR, dotR * 2.0f, dotR * 2.0f);
                    g.setColour (colour::canvas.withAlpha (0.7f));
                    g.drawEllipse (cx - dotR, y - dotR, dotR * 2.0f, dotR * 2.0f, 1.0f);
                    drawDotLabel (g, midi, cx, y, dotR, textOnColour (fill), key);
                }
            }

            // Layer 3: Live sounding notes (from active pattern playback OR click/strum audition)
            const auto livePos = owner.liveSoundingPositions();
            for (const auto& pos : livePos)
            {
                if (pos.string < 0 || pos.string >= strings || pos.fret < 0 || pos.fret > visibleFrets)
                    continue;
                const float cx = layout.dotX (pos.fret);
                const float y = layout.stringY (pos.string, strings);
                const float r = dotR + 1.5f;
                g.setColour (colour::accent.withAlpha (0.30f));
                g.fillEllipse (cx - r - 3.0f, y - r - 3.0f, (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);
                g.setColour (colour::accent);
                g.fillEllipse (cx - r, y - r, r * 2.0f, r * 2.0f);
                drawDotLabel (g, pos.midi, cx, y, r, colour::onAccent, key);
            }

            // Layer 4: Hover preview dot
            if (hoverString >= 0 && hoverString < strings && hoverFret >= 0 && hoverFret <= visibleFrets)
            {
                const int midi = fb::midiAt (tuning, hoverString, hoverFret, owner.capo);
                const float cx = layout.dotX (hoverFret);
                const float y = layout.stringY (hoverString, strings);
                g.setColour (colour::accent.withAlpha (0.28f));
                g.fillEllipse (cx - dotR, y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (colour::accent);
                g.drawEllipse (cx - dotR, y - dotR, dotR * 2.0f, dotR * 2.0f, 1.5f);
                if (midi >= 0)
                    drawDotLabel (g, midi, cx, y, dotR, colour::text, key);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            updateHover (e.position);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverString != -1 || hoverFret != -1)
            {
                hoverString = hoverFret = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            owner.grabKeyboardFocus();
            const auto hit = hitFret (e.position);
            if (hit.string < 0)
                return;

            const auto& tuning = fb::builtInTunings()[static_cast<size_t> (owner.tuningIndex)];
            if (e.mods.isPopupMenu())
            {
                // Right-click toggles a custom grip note on this string.
                auto grip = owner.customGrip.value_or (owner.effectiveVoicing().value_or (fb::Voicing {}));
                if (static_cast<int> (grip.frets.size()) != tuning.stringCount())
                    grip.frets.assign (static_cast<size_t> (tuning.stringCount()), -1);
                auto& slot = grip.frets[static_cast<size_t> (hit.string)];
                slot = (slot == hit.fret) ? -1 : hit.fret;
                int minF = 999;
                bool any = false;
                for (int f : grip.frets)
                {
                    if (f >= 0) any = true;
                    if (f > 0) minF = std::min (minF, f);
                }
                if (any)
                {
                    grip.baseFret = minF < 999 ? minF : 0;
                    grip.label = "Custom (" + grip.fretString() + ")";
                    owner.customGrip = std::move (grip);
                }
                else
                {
                    owner.customGrip.reset();
                }
                owner.clearGripButton.setEnabled (owner.customGrip.has_value());
                owner.repaint();
                repaint();
                return;
            }

            // Only a primary (left) press plays or writes a note (ADR-0201). A wheel-button press,
            // the back/forward buttons or a stray non-primary press from a trackpad used to reach
            // this code and audition the fret under the pointer while the user was scrolling.
            if (! isPrimaryPress (e))
                return;
            const int midi = fb::midiAt (tuning, hit.string, hit.fret, owner.capo);
            if (midi < 0)
                return;
            lastDragString = hit.string;
            lastDragFret = hit.fret;
            owner.auditionNote (midi, true);
            if (owner.writeMode)
                owner.writeSingleNoteToPattern (midi);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || ! isPrimaryPress (e))
                return;
            const auto hit = hitFret (e.position);
            updateHover (e.position);
            if (hit.string < 0 || (hit.string == lastDragString && hit.fret == lastDragFret))
                return;
            // Dragging across strings strums them smoothly!
            const auto& tuning = fb::builtInTunings()[static_cast<size_t> (owner.tuningIndex)];
            const int midi = fb::midiAt (tuning, hit.string, hit.fret, owner.capo);
            if (midi < 0)
                return;
            lastDragString = hit.string;
            lastDragFret = hit.fret;
            owner.auditionNote (midi, true);
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            lastDragString = lastDragFret = -1;
            owner.releaseAuditionedNotes();
            repaint();
        }

        /** The wheel never plays, seeks or starts anything here (ADR-0201). The neck has nothing
            to scroll, so the event goes on to the parent exactly as before, after releasing any
            note a drag left sounding. */
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            ++wheelEvents;
            if (lastDragString >= 0)
            {
                lastDragString = lastDragFret = -1;
                owner.releaseAuditionedNotes();
                repaint();
            }
            juce::Component::mouseWheelMove (e, w);
        }

        int wheelEvents = 0;

        static bool isPrimaryPress (const juce::MouseEvent& e) noexcept
        {
            if (e.source.isTouch() || e.source.isPen())
                return ! e.mods.isPopupMenu();
            return e.mods.isLeftButtonDown() && ! e.mods.isMiddleButtonDown() && ! e.mods.isPopupMenu();
        }

    private:
        struct Layout
        {
            float headstockW = 42.0f;
            float openColW = 28.0f;
            float openColX = 0.0f;
            float nutX = 0.0f;
            float fretSpanW = 100.0f;
            float fretNumY = 0.0f;
            float stringStep = 24.0f;
            juce::Rectangle<float> neck;

            float fretX (int fret) const noexcept { return nutX + fretFraction (fret, visibleFrets) * fretSpanW; }
            float dotX (int fret) const noexcept
            {
                return fret == 0 ? openColX : 0.5f * (fretX (fret - 1) + fretX (fret));
            }
            float stringY (int s, int total) const noexcept
            {
                // High string (total - 1) at top, low string (0) at bottom (standard TAB layout)
                const int row = (total - 1) - s;
                return neck.getY() + stringStep * (0.5f + static_cast<float> (row));
            }
        };

        Layout computeLayout (juce::Rectangle<float> bounds, int strings) const noexcept
        {
            Layout l;
            l.headstockW = 44.0f;
            l.openColW = 30.0f;
            const float fretNumH = 18.0f;
            const float neckX = bounds.getX() + l.headstockW;
            // The neck takes its measured size (ADR-0201), not whatever height the dock has, so
            // drawing and hit-testing share one geometry and the space below stays free.
            const float wanted = fb::neckHeight (owner.neckSizeValue, strings);
            const float neckH = std::max (40.0f, std::min (wanted, bounds.getHeight() - fretNumH - 2.0f));
            l.neck = { neckX, bounds.getY(), std::max (80.0f, bounds.getWidth() - l.headstockW), neckH };
            l.openColX = neckX + l.openColW * 0.5f;
            l.nutX = neckX + l.openColW;
            l.fretSpanW = std::max (40.0f, l.neck.getRight() - l.nutX - 4.0f);
            l.stringStep = neckH / static_cast<float> (std::max (1, strings));
            l.fretNumY = l.neck.getBottom() + 2.0f;
            return l;
        }

        fb::Position hitFret (juce::Point<float> pt) const
        {
            const auto& tuning = fb::builtInTunings()[static_cast<size_t> (owner.tuningIndex)];
            const int strings = tuning.stringCount();
            const auto bounds = getLocalBounds().toFloat().reduced (space::sm, space::xs);
            const auto layout = computeLayout (bounds, strings);
            if (! layout.neck.expanded (4.0f, 4.0f).contains (pt))
                return { -1, -1, -1 };

            const int row = std::clamp (static_cast<int> (std::floor ((pt.y - layout.neck.getY()) / layout.stringStep)), 0, strings - 1);
            const int stringIdx = (strings - 1) - row;

            int fret = 0;
            if (pt.x > layout.nutX)
            {
                fret = visibleFrets;
                for (int f = 1; f <= visibleFrets; ++f)
                {
                    if (pt.x <= layout.fretX (f))
                    {
                        fret = f;
                        break;
                    }
                }
            }
            return { stringIdx, fret, fb::midiAt (tuning, stringIdx, fret, owner.capo) };
        }

        void updateHover (juce::Point<float> pt)
        {
            const auto h = hitFret (pt);
            if (h.string != hoverString || h.fret != hoverFret)
            {
                hoverString = h.string;
                hoverFret = h.fret;
                if (h.string >= 0 && h.midi >= 0)
                {
                    const auto key = owner.activeSongKey();
                    const auto deg = key ? fb::degreeLabel (h.midi, *key) : std::string();
                    const auto sep = juce::String ("  ") + juce::String::charToString (0x00b7) + "  ";
                    juce::String msg = "String " + juce::String (fb::builtInTunings()[static_cast<size_t> (owner.tuningIndex)].stringCount() - h.string)
                                       + sep + "Fret " + juce::String (h.fret)
                                       + sep + juce::String (fb::noteName (h.midi, key));
                    if (! deg.empty())
                        msg += " (" + juce::String (deg) + ")";
                    msg += "  -  click to play, drag to strum, right-click to toggle custom chord grip";
                    owner.studio.setMessage (msg);
                }
                repaint();
            }
        }

        int activeRootPitchClass() const noexcept
        {
            const auto& song = owner.studio.project();
            if (const auto key = owner.activeSongKey(); key && ! song.chords.empty())
            {
                const auto beat = owner.studio.playhead();
                const model::ChordSymbol* active = nullptr;
                for (const auto& c : song.chords)
                    if (c.id == owner.studio.selectedChord())
                        active = &c;
                if (active == nullptr)
                    for (const auto& c : song.chords)
                        if (beat >= c.beat && beat < c.beat + c.lengthBeats)
                            active = &c;
                if (active == nullptr)
                    active = &song.chords.front();
                if (active != nullptr)
                    return model::harmony::rootOf (*active, *key);
            }
            return owner.manualRootPc;
        }

        void drawDotLabel (juce::Graphics& g, int midi, float cx, float cy, float r,
                           juce::Colour ink, std::optional<model::scale::SongKey> key) const
        {
            if (owner.labelMode == LabelMode::off || r < 7.0f)
                return;
            std::string txt;
            if (owner.labelMode == LabelMode::degrees && key)
                txt = fb::degreeLabel (midi, *key);
            if (txt.empty())
                txt = fb::pitchName (midi, key);
            g.setColour (ink);
            g.setFont (monoFont (std::min (type::caption * 0.90f, r * 1.15f)));
            g.drawText (juce::String (txt), juce::Rectangle<float> (cx - r, cy - r, r * 2.0f, r * 2.0f),
                        juce::Justification::centred, false);
        }

        FretboardView& owner;
        int hoverString = -1, hoverFret = -1;
        int lastDragString = -1, lastDragFret = -1;
    };

    // =================================================================================
    FretboardView::FretboardView (Studio& s) : studio (s)
    {
        setWantsKeyboardFocus (true);

        // Tuning selector
        const auto& tunings = fb::builtInTunings();
        for (size_t i = 0; i < tunings.size(); ++i)
            tuningBox.addItem (juce::String (tunings[i].name), static_cast<int> (i) + 1);
        tuningBox.setSelectedId (1, juce::dontSendNotification);
        tuningBox.setTooltip ("Tuning: guitar, bass or ukulele tuning");
        tuningBox.onChange = [this]
        {
            tuningIndex = std::clamp (tuningBox.getSelectedId() - 1, 0, static_cast<int> (fb::builtInTunings().size()) - 1);
            customGrip.reset();
            clearGripButton.setEnabled (false);
            refreshChordAndVoicings();
            resized();
            repaint();
        };
        addAndMakeVisible (tuningBox);

        // Capo selector
        for (int c = 0; c <= fb::maxCapo; ++c)
            capoBox.addItem (c == 0 ? "Capo 0" : ("Capo " + juce::String (c)), c + 1);
        capoBox.setSelectedId (1, juce::dontSendNotification);
        capoBox.setTooltip ("Capo fret (transposes open strings up by 0..12 semitones)");
        capoBox.onChange = [this]
        {
            capo = std::clamp (capoBox.getSelectedId() - 1, 0, fb::maxCapo);
            refreshChordAndVoicings();
            repaint();
        };
        addAndMakeVisible (capoBox);

        // Label mode
        labelBox.addItem ("Notes", 1);
        labelBox.addItem ("Degrees", 2);
        labelBox.addItem ("No labels", 3);
        labelBox.setSelectedId (1, juce::dontSendNotification);
        labelBox.setTooltip ("Dot labels: show pitch names or scale degrees on fretboard dots");
        labelBox.onChange = [this]
        {
            labelMode = static_cast<LabelMode> (std::clamp (labelBox.getSelectedId() - 1, 0, 2));
            if (neck != nullptr) neck->repaint();
        };
        addAndMakeVisible (labelBox);

        // Scale toggle
        scaleToggle.setToggleState (true, juce::dontSendNotification);
        scaleToggle.setTooltip ("Highlight the song key's scale tones and roots across the neck");
        scaleToggle.onClick = [this]
        {
            showScale = scaleToggle.getToggleState();
            if (neck != nullptr) neck->repaint();
        };
        addAndMakeVisible (scaleToggle);

        // Step-write toggle
        writeToggle.setToggleState (false, juce::dontSendNotification);
        writeToggle.setTooltip ("Step-write mode: clicking frets inserts notes into the selected pattern at the cursor");
        writeToggle.onClick = [this]
        {
            writeMode = writeToggle.getToggleState();
            writeCursorBeat = std::max (0.0, studio.playhead());
            repaint();
        };
        addAndMakeVisible (writeToggle);

        // Step length
        stepBox.addItem ("1/16", 1);
        stepBox.addItem ("1/8", 2);
        stepBox.addItem ("1/4", 3);
        stepBox.addItem ("1/2", 4);
        stepBox.addItem ("1 bar", 5);
        stepBox.setSelectedId (3, juce::dontSendNotification);
        stepBox.setTooltip ("Step length: note length for step-writing and chord stamps");
        addAndMakeVisible (stepBox);

        // Strum feel
        strumBox.addItem ("Block", 1);
        strumBox.addItem ("Strum 15 ms", 2);
        strumBox.addItem ("Strum 30 ms", 3);
        strumBox.setSelectedId (2, juce::dontSendNotification);
        strumBox.setTooltip ("Strum speed: strum stagger timing between strings");
        addAndMakeVisible (strumBox);

        // Neck size (ADR-0201)
        sizeBox.addItem ("Small", 1);
        sizeBox.addItem ("Medium", 2);
        sizeBox.addItem ("Large", 3);
        sizeBox.setSelectedId (2, juce::dontSendNotification);
        sizeBox.setTitle ("Neck size");
        sizeBox.setTooltip ("Neck size: Small, Medium or Large (remembered)");
        sizeBox.onChange = [this]
        {
            setNeckSize (static_cast<fb::NeckSize> (std::clamp (sizeBox.getSelectedId() - 1, 0, 2)));
            if (onNeckSizeChanged)
                onNeckSizeChanged (neckSizeValue);
        };
        addAndMakeVisible (sizeBox);

        pluckedButton.setTooltip ("Add or edit " + juce::String (instrumentBrand::pluck) + " for this fretboard (F14)");
        pluckedButton.onClick = [this]
        {
            auto& song = studio.project();
            model::Id id = model::invalidId;
            if (const auto* sel = song.findInstrument (studio.selectedInstrument()); sel != nullptr && sel->kind == model::InstrumentKind::plucked)
                id = sel->id;
            if (id == model::invalidId)
                for (const auto& inst : song.instruments)
                    if (inst.kind == model::InstrumentKind::plucked) { id = inst.id; break; }
            if (id == model::invalidId)
            {
                studio.checkpoint();
                id = studio.project().addInstrument ("Acoustic Steel", model::InstrumentKind::plucked);
                if (auto* inst = studio.project().findInstrument (id))
                {
                    const auto p = dsp::plucked::presetParams ("steel");
                    inst->preset = "steel";
                    inst->plucked = { p.excitationPosition, p.damping, p.velocityResponse, p.tuningCents, p.release, p.bodyResonance };
                }
                studio.changed();
            }
            studio.selectInstrument (id);
            if (onOpenPluckedEditor)
                onOpenPluckedEditor (id);
        };
        addAndMakeVisible (pluckedButton);

        // Manual chord pickers (used when the song has no chords on the chord lane, or to override temporarily)
        for (size_t i = 0; i < rootLabels.size(); ++i)
            chordRootBox.addItem (rootLabels[i], static_cast<int> (i) + 1);
        chordRootBox.setSelectedId (1, juce::dontSendNotification);
        chordRootBox.setTooltip ("Chord root for voicing lookup");
        chordRootBox.onChange = [this]
        {
            manualRootPc = std::clamp (chordRootBox.getSelectedId() - 1, 0, 11);
            customGrip.reset();
            clearGripButton.setEnabled (false);
            refreshChordAndVoicings();
        };
        addAndMakeVisible (chordRootBox);

        const auto& quals = manualQualities();
        for (size_t i = 0; i < quals.size(); ++i)
            chordQualBox.addItem (quals[i].name, static_cast<int> (i) + 1);
        chordQualBox.setSelectedId (1, juce::dontSendNotification);
        chordQualBox.setTooltip ("Chord quality for voicing lookup");
        chordQualBox.onChange = [this]
        {
            const int idx = std::clamp (chordQualBox.getSelectedId() - 1, 0, static_cast<int> (manualQualities().size()) - 1);
            manualQuality = manualQualities()[static_cast<size_t> (idx)].quality;
            customGrip.reset();
            clearGripButton.setEnabled (false);
            refreshChordAndVoicings();
        };
        addAndMakeVisible (chordQualBox);

        strumDownButton.setTooltip ("Audition the active voicing as a downstroke (Enter)");
        strumDownButton.onClick = [this] { strumActiveVoicing (true); };
        addAndMakeVisible (strumDownButton);

        strumUpButton.setTooltip ("Audition the active voicing as an upstroke");
        strumUpButton.onClick = [this] { strumActiveVoicing (false); };
        addAndMakeVisible (strumUpButton);

        writeChordButton.setTooltip ("Write the active voicing (or custom grip) into the selected pattern at the cursor (1 undo step)");
        writeChordButton.onClick = [this] { writeActiveVoicingToPattern (true); };
        addAndMakeVisible (writeChordButton);

        clearGripButton.setTooltip ("Clear custom right-clicked fret grip and return to chord voicings");
        clearGripButton.setEnabled (false);
        clearGripButton.onClick = [this]
        {
            customGrip.reset();
            clearGripButton.setEnabled (false);
            repaint();
            if (neck != nullptr) neck->repaint();
        };
        addAndMakeVisible (clearGripButton);

        neck = std::make_unique<NeckCanvas> (*this);
        addAndMakeVisible (*neck);

        tab = std::make_unique<TabEditor> (studio, [this]
        {
            TabEditor::Context c;
            c.tuning = &fb::builtInTunings()[static_cast<size_t> (tuningIndex)];
            c.capo = capo;
            c.instrument = targetInstrumentId();
            c.stepBeats = currentStepBeats();
            return c;
        });
        tab->onPrint = [this] { showPrintOptions(); };
        addAndMakeVisible (*tab);

        studio.addListener (this);
        projectChanged();
        startTimerHz (30);
    }

    FretboardView::~FretboardView()
    {
        stopTimer();
        releaseAuditionedNotes();
        studio.removeListener (this);
    }

    void FretboardView::setTuningById (const std::string& id)
    {
        const auto& tunings = fb::builtInTunings();
        for (size_t i = 0; i < tunings.size(); ++i)
            if (tunings[i].id == id)
            {
                tuningIndex = static_cast<int> (i);
                tuningBox.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
                refreshChordAndVoicings();
                resized();
                return;
            }
    }

    void FretboardView::setCapo (int frets)
    {
        capo = std::clamp (frets, 0, fb::maxCapo);
        capoBox.setSelectedId (capo + 1, juce::dontSendNotification);
        refreshChordAndVoicings();
    }

    void FretboardView::setShowScale (bool on)
    {
        showScale = on;
        scaleToggle.setToggleState (on, juce::dontSendNotification);
        if (neck != nullptr) neck->repaint();
    }

    void FretboardView::setNeckSize (fb::NeckSize s)
    {
        neckSizeValue = s;
        sizeBox.setSelectedId (static_cast<int> (s) + 1, juce::dontSendNotification);
        resized();
        repaint();
    }

    juce::Component* FretboardView::neckComponent() const noexcept { return neck.get(); }

    int FretboardView::neckCanvasHeight() const noexcept
    {
        const auto& tuning = fb::builtInTunings()[static_cast<size_t> (tuningIndex)];
        // strings + fret number rail + the canvas padding (see NeckCanvas::computeLayout)
        return static_cast<int> (std::ceil (fb::neckHeight (neckSizeValue, tuning.stringCount()))) + 18 + 4 + 2 * space::xs;
    }

    void FretboardView::setManualChord (int rootPitchClass, model::harmony::Quality quality)
    {
        manualRootPc = ((rootPitchClass % 12) + 12) % 12;
        chordRootBox.setSelectedId (manualRootPc + 1, juce::dontSendNotification);
        manualQuality = quality;
        const auto& quals = manualQualities();
        for (size_t i = 0; i < quals.size(); ++i)
            if (quals[i].quality == quality)
            {
                chordQualBox.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
                break;
            }
        customGrip.reset();
        clearGripButton.setEnabled (false);
        refreshChordAndVoicings();
    }

    void FretboardView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // Top bar hairline
        g.setColour (colour::hairline);
        g.fillRect (0, topBarHeight - 1, getWidth(), 1);

        // Sub-bar background (chord & voicing ribbon)
        g.setColour (colour::raised);
        g.fillRect (0, topBarHeight, getWidth(), subBarHeight);
        g.setColour (colour::hairline);
        g.fillRect (0, topBarHeight + subBarHeight - 1, getWidth(), 1);

        // Status text at right edge of sub-bar (selected instrument + key + write cursor)
        const auto& song = studio.project();
        const auto* inst = song.findInstrument (targetInstrumentId());
        const auto sep = juce::String ("  ") + juce::String::charToString (0x00b7) + "  ";
        juce::String info = inst != nullptr ? juce::String::fromUTF8 (inst->name.c_str()) : juce::String ("No instrument");
        if (const auto key = activeSongKey())
            info += sep + juce::String (model::scale::songKeyName (*key));
        if (writeMode)
            info += sep + "Cursor " + juce::String (writeCursorBeat + 1.0, 2);

        g.setFont (font (type::caption));
        g.setColour (writeMode ? colour::record : colour::textDim);
        g.drawText (info, juce::Rectangle<int> (getWidth() - 260, topBarHeight, 250, subBarHeight),
                    juce::Justification::centredRight, true);
    }

    void FretboardView::resized()
    {
        auto area = getLocalBounds();
        auto bar = area.removeFromTop (topBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);

        const auto place = [&bar] (juce::Component& c, int w)
        {
            if (bar.getWidth() >= w)
            {
                c.setVisible (true);
                c.setBounds (bar.removeFromLeft (w));
                bar.removeFromLeft (space::xs);
            }
            else
            {
                c.setVisible (false);
            }
        };

        place (tuningBox, 184);
        place (capoBox, 78);
        place (labelBox, 82);
        place (scaleToggle, 54);
        place (writeToggle, 54);
        place (stepBox, 66);
        place (strumBox, 94);
        place (sizeBox, 84);
        place (pluckedButton, 114);

        auto sub = area.removeFromTop (subBarHeight).reduced (space::sm, 4);
        const int rightReserve = std::min (260, sub.getWidth() / 4);
        sub.removeFromRight (rightReserve);

        chordRootBox.setBounds (sub.removeFromLeft (58));
        sub.removeFromLeft (space::xs);
        chordQualBox.setBounds (sub.removeFromLeft (78));
        sub.removeFromLeft (space::sm);

        // Voicing chips
        for (auto& btn : voicingButtons)
        {
            const int w = std::max (66, static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), btn->getButtonText())) + 16);
            if (sub.getWidth() >= w + 280)
            {
                btn->setVisible (true);
                btn->setBounds (sub.removeFromLeft (w));
                sub.removeFromLeft (space::xs);
            }
            else
            {
                btn->setVisible (false);
            }
        }

        sub.removeFromLeft (space::xs);
        const auto placeSub = [&sub] (juce::Component& c, int w)
        {
            if (sub.getWidth() >= w)
            {
                c.setVisible (true);
                c.setBounds (sub.removeFromLeft (w));
                sub.removeFromLeft (space::xs);
            }
            else
            {
                c.setVisible (false);
            }
        };
        placeSub (strumDownButton, 82);
        placeSub (strumUpButton, 72);
        placeSub (writeChordButton, 86);
        placeSub (clearGripButton, 76);

        // The neck keeps its measured height at the top; the room below is reserved for the
        // tablature and notation staves (ADR-0201).
        if (neck != nullptr)
            neck->setBounds (area.removeFromTop (std::min (area.getHeight(), neckCanvasHeight())));
        if (tab != nullptr)
        {
            const auto strings = fb::builtInTunings()[static_cast<size_t> (tuningIndex)].stringCount();
            tab->setBounds (area.removeFromTop (std::min (area.getHeight(), TabEditor::preferredHeight (strings))));
        }
    }

    bool FretboardView::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::returnKey)
        {
            strumActiveVoicing (true);
            return true;
        }
        if (key == juce::KeyPress::leftKey)
        {
            writeCursorBeat = std::max (0.0, writeCursorBeat - currentStepBeats());
            repaint();
            return true;
        }
        if (key == juce::KeyPress::rightKey)
        {
            writeCursorBeat += currentStepBeats();
            repaint();
            return true;
        }
        return false;
    }

    void FretboardView::visibilityChanged()
    {
        // The dock retains hidden views. Re-enter on the saved tonic even after
        // auditioning a different chord or starter in the previous visit.
        if (isVisible() && studio.songKey())
        {
            lastSongGeneration = -1;
            projectChanged();
        }
    }

    void FretboardView::projectChanged()
    {
        const auto key = studio.songKey();
        const bool changedKey = key != lastSongKey || lastSongGeneration != studio.songGeneration();
        lastSongGeneration = studio.songGeneration();
        lastSongKey = key;
        if (changedKey && key)
        {
            using Q = model::harmony::Quality;
            setManualChord (key->tonic, key->mode == model::scale::Mode::locrian ? Q::diminished
                                        : model::scale::hasMinorThird (key->mode) ? Q::minor : Q::major);
        }
        else if (changedKey)
            setManualChord (0, model::harmony::Quality::major);
        else
            refreshChordAndVoicings();
        if (tab != nullptr) tab->repaint();
        repaint();
    }

    void FretboardView::selectionChanged()
    {
        adoptSavedTabContext();
        refreshChordAndVoicings();
        if (tab != nullptr) tab->repaint();
        repaint();
    }

    void FretboardView::adoptSavedTabContext()
    {
        // When the target instrument changes and it has a saved tab tuning and capo, show those,
        // so a saved fingering reopens as it was written. Viewing never edits the song.
        const auto id = targetInstrumentId();
        if (id == lastContextInstrument)
            return;
        lastContextInstrument = id;
        if (const auto* inst = studio.project().findInstrument (id); inst != nullptr && ! inst->tabTuning.empty())
        {
            setTuningById (inst->tabTuning);
            setCapo (inst->tabCapo);
        }
    }

    void FretboardView::showPrintOptions()
    {
        auto* w = new juce::AlertWindow ("Print", "Choose what to print. The PDF opens in your viewer, ready to print.", juce::MessageBoxIconType::NoIcon, this);
        auto opts = std::make_shared<GuitarPrintOptions>();
        auto* notation = new juce::ToggleButton ("Notation (not available yet)");
        notation->setEnabled (false);
        auto* tabBox = new juce::ToggleButton ("Tablature");
        tabBox->setToggleState (true, juce::dontSendNotification);
        auto* lyricsBox = new juce::ToggleButton ("Lyrics");
        lyricsBox->setToggleState (! studio.project().lyricsSheet.text.empty(), juce::dontSendNotification);
        lyricsBox->setEnabled (! studio.project().lyricsSheet.text.empty());
        for (auto* b : { notation, tabBox, lyricsBox })
        {
            b->setSize (300, 26);
            w->addCustomComponent (b);
        }
        w->addButton ("Save PDF...", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        auto updateSave = [w, tabBox, lyricsBox]
        {
            if (auto* save = w->getButton ("Save PDF..."))
                save->setEnabled (tabBox->getToggleState() || lyricsBox->getToggleState());   // all off: nothing to print
        };
        tabBox->onClick = updateSave;
        lyricsBox->onClick = updateSave;
        updateSave();
        w->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<FretboardView> (this), w, tabBox, lyricsBox] (int result)
            {
                const GuitarPrintOptions o { false, tabBox->getToggleState(), lyricsBox->getToggleState() };
                std::unique_ptr<juce::AlertWindow> owned (w);
                if (safe == nullptr || result != 1 || ! o.any())
                    return;
                auto& view = *safe;
                const auto& song = view.studio.project();
                auto pages = renderGuitarPrint (song, song.findPattern (view.studio.selectedPattern()), view.targetInstrumentId(),
                                                fb::builtInTunings()[static_cast<size_t> (view.tuningIndex)], view.capo, o);
                auto chooser = std::make_shared<juce::FileChooser> ("Save the printout as PDF", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                                       .getChildFile ("Guitar tab.pdf"), "*.pdf");
                chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                      [safe, chooser, pages = std::move (pages)] (const juce::FileChooser& fc)
                                      {
                                          const auto file = fc.getResult();
                                          if (safe == nullptr || file == juce::File())
                                              return;   // cancelled: nothing written
                                          if (const auto r = writeGuitarPrintPdf (file.withFileExtension ("pdf"), pages); r.ok())
                                          {
                                              safe->studio.setMessage ("Saved " + file.getFileName() + ". Opening it for printing.");
                                              file.withFileExtension ("pdf").startAsProcess();
                                          }
                                          else
                                              safe->studio.setMessage ("Could not save the PDF: " + juce::String (r.message()));
                                      });
            }), false);
    }

    void FretboardView::transportChanged()
    {
        if (! writeMode)
            writeCursorBeat = std::max (0.0, studio.playhead());
        repaint();
    }

    void FretboardView::timerCallback()
    {
        // Service scheduled strum audition note-on / note-off events.
        if (! pendingPreviews.empty())
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            const auto instId = targetInstrumentId();
            bool changed = false;
            for (auto it = pendingPreviews.begin(); it != pendingPreviews.end();)
            {
                if (now >= it->fireTimeMs)
                {
                    if (instId != model::invalidId)
                    {
                        studio.player().previewNote (instId, it->midiKey, 0.82f, it->noteOn);
                        ++previewEvents;
                    }
                    if (it->noteOn)
                    {
                        if (std::find (heldAuditionNotes.begin(), heldAuditionNotes.end(), it->midiKey) == heldAuditionNotes.end())
                            heldAuditionNotes.push_back (it->midiKey);
                    }
                    else
                    {
                        heldAuditionNotes.erase (std::remove (heldAuditionNotes.begin(), heldAuditionNotes.end(), it->midiKey),
                                                 heldAuditionNotes.end());
                    }
                    it = pendingPreviews.erase (it);
                    changed = true;
                }
                else
                {
                    ++it;
                }
            }
            if (changed && neck != nullptr)
                neck->repaint();
        }

        if (isVisible() && studio.isPlaying() && neck != nullptr)
            neck->repaint();
    }

    void FretboardView::refreshChordAndVoicings()
    {
        const auto& tuning = fb::builtInTunings()[static_cast<size_t> (tuningIndex)];
        const auto& song = studio.project();
        const auto key = activeSongKey();

        std::vector<fb::Voicing> next;
        bool fromLane = false;
        if (key && ! song.chords.empty())
        {
            const model::ChordSymbol* chord = nullptr;
            for (const auto& c : song.chords)
                if (c.id == studio.selectedChord())
                    chord = &c;
            if (chord == nullptr)
            {
                const double beat = studio.playhead();
                for (const auto& c : song.chords)
                    if (beat >= c.beat && beat < c.beat + c.lengthBeats)
                        chord = &c;
            }
            if (chord != nullptr)
            {
                fromLane = true;
                activeChordTitle = juce::String (model::harmony::chordName (*chord, *key));
                next = fb::chordVoicings (tuning, *chord, *key, capo, 15, 5);
            }
        }

        if (! fromLane)
        {
            const int qIdx = std::clamp (chordQualBox.getSelectedId() - 1, 0, static_cast<int> (manualQualities().size()) - 1);
            const auto& q = manualQualities()[static_cast<size_t> (qIdx)];
            std::vector<int> pcs;
            for (int iv : q.intervals)
                pcs.push_back ((manualRootPc + iv) % 12);
            activeChordTitle = juce::String (rootLabels[static_cast<size_t> (manualRootPc)]) + " " + q.name;
            next = fb::chordVoicings (tuning, pcs, manualRootPc, manualRootPc, capo, 15, 5);
        }

        if (next != voicings)
        {
            voicings = std::move (next);
            selectedVoicingIndex = std::clamp (selectedVoicingIndex, 0, std::max (0, static_cast<int> (voicings.size()) - 1));
            rebuildVoicingChips();
            resized();
        }
        if (neck != nullptr)
            neck->repaint();
    }

    void FretboardView::rebuildVoicingChips()
    {
        for (auto& b : voicingButtons)
            removeChildComponent (b.get());
        voicingButtons.clear();

        for (size_t i = 0; i < voicings.size(); ++i)
        {
            const auto& v = voicings[i];
            auto btn = std::make_unique<juce::TextButton> (juce::String (v.label) + " (" + juce::String (v.fretString()) + ")");
            btn->setClickingTogglesState (true);
            btn->setToggleState (static_cast<int> (i) == selectedVoicingIndex && ! customGrip, juce::dontSendNotification);
            btn->setTooltip ("Select voicing " + juce::String (v.label) + " - " + juce::String (v.fretString()));
            btn->onClick = [this, idx = static_cast<int> (i)]
            {
                selectedVoicingIndex = idx;
                customGrip.reset();
                clearGripButton.setEnabled (false);
                for (size_t j = 0; j < voicingButtons.size(); ++j)
                    voicingButtons[j]->setToggleState (static_cast<int> (j) == idx, juce::dontSendNotification);
                strumActiveVoicing (true);
                if (neck != nullptr) neck->repaint();
            };
            addAndMakeVisible (*btn);
            voicingButtons.push_back (std::move (btn));
        }
    }

    void FretboardView::auditionNote (int midiKey, bool noteOn, float velocity)
    {
        const auto instId = targetInstrumentId();
        if (instId == model::invalidId || midiKey < 0 || midiKey > 127)
            return;
        studio.player().previewNote (instId, midiKey, velocity, noteOn);
        ++previewEvents;
        if (noteOn)
        {
            if (std::find (heldAuditionNotes.begin(), heldAuditionNotes.end(), midiKey) == heldAuditionNotes.end())
                heldAuditionNotes.push_back (midiKey);
        }
        else
        {
            heldAuditionNotes.erase (std::remove (heldAuditionNotes.begin(), heldAuditionNotes.end(), midiKey),
                                     heldAuditionNotes.end());
        }
    }

    void FretboardView::releaseAuditionedNotes()
    {
        const auto instId = targetInstrumentId();
        if (instId != model::invalidId)
            for (int k : heldAuditionNotes)
            {
                studio.player().previewNote (instId, k, 0.0f, false);
                ++previewEvents;
            }
        heldAuditionNotes.clear();
        pendingPreviews.clear();
    }

    void FretboardView::strumActiveVoicing (bool downstroke)
    {
        const auto v = effectiveVoicing();
        if (! v)
            return;
        releaseAuditionedNotes();
        const auto& tuning = fb::builtInTunings()[static_cast<size_t> (tuningIndex)];
        auto keys = v->midiNotes (tuning, capo);
        if (keys.empty())
            return;
        if (! downstroke)
            std::reverse (keys.begin(), keys.end());

        const double now = juce::Time::getMillisecondCounterHiRes();
        const double stepMs = std::max (8.0, currentStrumMs());
        const double ringMs = 650.0;
        for (size_t i = 0; i < keys.size(); ++i)
        {
            const double onAt = now + static_cast<double> (i) * stepMs;
            pendingPreviews.push_back ({ onAt, keys[i], true });
            pendingPreviews.push_back ({ onAt + ringMs, keys[i], false });
        }
    }

    void FretboardView::writeActiveVoicingToPattern (bool downstroke)
    {
        const auto v = effectiveVoicing();
        if (! v)
            return;
        auto& song = studio.project();
        auto* pattern = song.findPattern (studio.selectedPattern());
        const auto instId = targetInstrumentId();
        if (pattern == nullptr || instId == model::invalidId)
        {
            studio.setMessage ("Select an instrument and pattern to write chords.");
            return;
        }
        const auto& tuning = fb::builtInTunings()[static_cast<size_t> (tuningIndex)];
        const double step = currentStepBeats();
        const double at = writeMode ? writeCursorBeat : std::max (0.0, std::floor (studio.playhead() / step) * step);
        auto notes = fb::strumNotes (tuning, *v, at, step, currentStrumMs(), song.bpm, downstroke, 0.82f, capo);
        if (notes.empty())
            return;

        studio.checkpoint();
        auto& list = pattern->notes[instId];
        for (auto& n : notes)
        {
            n.id = song.newId();
            list.push_back (n);
        }
        if (at + step > pattern->lengthBeats())
            pattern->lengthSteps = std::min (model::maxPatternSteps, static_cast<int> (std::ceil ((at + step) / model::beatsPerStep)));
        writeCursorBeat = at + step;
        studio.changed();
        strumActiveVoicing (downstroke);
        studio.setMessage ("Wrote " + juce::String (static_cast<int> (notes.size())) + " notes (" + v->label + ") to pattern at beat " + juce::String (at + 1.0, 2) + ".");
    }

    void FretboardView::writeSingleNoteToPattern (int midiKey)
    {
        auto& song = studio.project();
        auto* pattern = song.findPattern (studio.selectedPattern());
        const auto instId = targetInstrumentId();
        if (pattern == nullptr || instId == model::invalidId || midiKey < 0 || midiKey > 127)
            return;
        const double step = currentStepBeats();
        const double at = std::max (0.0, writeCursorBeat);

        studio.checkpoint();
        model::Note n;
        n.id = song.newId();
        n.key = midiKey;
        n.startBeat = at;
        n.lengthBeats = step;
        n.velocity = 0.85f;
        pattern->notes[instId].push_back (n);
        if (at + step > pattern->lengthBeats())
            pattern->lengthSteps = std::min (model::maxPatternSteps, static_cast<int> (std::ceil ((at + step) / model::beatsPerStep)));
        writeCursorBeat = at + step;
        studio.changed();
    }

    model::Id FretboardView::targetInstrumentId() const
    {
        const auto& song = studio.project();
        if (song.findInstrument (studio.selectedInstrument()) != nullptr)
            return studio.selectedInstrument();
        for (const auto& inst : song.instruments)
            if (inst.kind == model::InstrumentKind::plucked || inst.kind == model::InstrumentKind::synth
                || inst.kind == model::InstrumentKind::plugin || inst.kind == model::InstrumentKind::soundfont
                || inst.kind == model::InstrumentKind::sampler)
                return inst.id;
        return song.instruments.empty() ? model::invalidId : song.instruments.front().id;
    }

    double FretboardView::currentStepBeats() const noexcept
    {
        switch (stepBox.getSelectedId())
        {
            case 1: return 0.25;
            case 2: return 0.5;
            case 3: return 1.0;
            case 4: return 2.0;
            case 5: return 4.0;
            default: return 1.0;
        }
    }

    double FretboardView::currentStrumMs() const noexcept
    {
        switch (strumBox.getSelectedId())
        {
            case 1: return 0.0;
            case 2: return 15.0;
            case 3: return 30.0;
            default: return 15.0;
        }
    }

    std::optional<fb::Voicing> FretboardView::effectiveVoicing() const
    {
        if (customGrip)
            return customGrip;
        if (selectedVoicingIndex >= 0 && selectedVoicingIndex < static_cast<int> (voicings.size()))
            return voicings[static_cast<size_t> (selectedVoicingIndex)];
        return std::nullopt;
    }

    std::optional<model::scale::SongKey> FretboardView::activeSongKey() const
    {
        if (const auto k = model::scale::songKeyOf (studio.project()))
            return k;
        return model::scale::SongKey { 0, model::scale::Mode::major };
    }

    std::vector<fb::Position> FretboardView::liveSoundingPositions() const
    {
        std::vector<int> keys = heldAuditionNotes;
        const auto& song = studio.project();
        const auto instId = targetInstrumentId();
        if (studio.isPlaying() && instId != model::invalidId)
        {
            const double beat = studio.playhead();
            if (studio.patternMode())
            {
                if (const auto* pat = song.findPattern (studio.selectedPattern()))
                    if (const auto it = pat->notes.find (instId); it != pat->notes.end())
                    {
                        const double len = std::max (0.25, pat->lengthBeats());
                        const double local = std::fmod (std::max (0.0, beat), len);
                        for (const auto& n : it->second)
                            if (! n.muted && local >= n.startBeat && local < n.startBeat + n.lengthBeats)
                                keys.push_back (n.key);
                    }
            }
            else
            {
                for (const auto& track : song.tracks)
                {
                    if (! song.isTrackAudible (track))
                        continue;
                    for (const auto& clip : track.clips)
                    {
                        if (clip.muted || clip.kind != model::ClipKind::pattern)
                            continue;
                        if (beat < clip.startBeat || beat >= clip.endBeat())
                            continue;
                        const auto* pat = song.findPattern (clip.patternId);
                        if (pat == nullptr)
                            continue;
                        const auto it = pat->notes.find (instId);
                        if (it == pat->notes.end())
                            continue;
                        const double len = std::max (0.25, pat->lengthBeats());
                        const double local = std::fmod (beat - clip.startBeat + clip.patternOffsetBeats, len);
                        for (const auto& n : it->second)
                            if (! n.muted && local >= n.startBeat && local < n.startBeat + n.lengthBeats)
                                keys.push_back (n.key);
                    }
                }
            }
        }
        if (keys.empty())
            return {};
        const auto& tuning = fb::builtInTunings()[static_cast<size_t> (tuningIndex)];
        const int preferred = effectiveVoicing() ? std::max (2, effectiveVoicing()->baseFret + 1) : 5;
        return fb::assignPositions (tuning, keys, capo, preferred, visibleFrets);
    }
}
