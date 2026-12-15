#include "StudioEqView.h"

#include "EffectPresetView.h"

#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace eq = dsp::studioEq;

    namespace
    {
        constexpr double lowHz = 20.0, highHz = 20000.0;
        constexpr int headerHeight = 52, resBarHeight = 36, stripHeight = 64, gutter = 36, freqRow = 18;
        constexpr int amountLabelWidth = 104;
        constexpr float spectrumFloor = -96.0f;
        constexpr float ranges[] { 3.0f, 6.0f, 12.0f, 24.0f };
        constexpr double holdSeconds = 3.0;

        double pointHz (int i) { return dsp::spectrum::pointFrequency (i, 360, lowHz, highHz); }

        juce::String hzText (double hz)
        {
            if (hz >= 1000.0)
                return juce::String (hz / 1000.0, hz >= 10000.0 ? 1 : 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " kHz";
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        /** The note nearest a frequency ("C#4", middle C = C4). */
        juce::String noteFor (double hz)
        {
            static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const auto midi = juce::roundToInt (69.0 + 12.0 * std::log2 (std::max (hz, 1.0) / 440.0));
            if (midi < 0 || midi > 135)
                return {};
            return juce::String (names[midi % 12]) + juce::String (midi / 12 - 1);
        }

        /** The frequency-band colour (the app's seven band colours) a frequency falls in. */
        int bandOf (double hz)
        {
            constexpr double edges[] { 60.0, 250.0, 500.0, 2000.0, 4000.0, 6000.0 };
            int b = 0;
            while (b < 6 && hz >= edges[b])
                ++b;
            return b;
        }

        juce::String dbText (float db, int decimals = 1)
        {
            return (db > 0.0f ? "+" : "") + juce::String (db, decimals);
        }

    }

    // ---------------------------------------------------------------------------------
    StudioEqView::StudioEqView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setWantsKeyboardFocus (true);

        watchButton.setTooltip ("Shows what comes into the EQ while the song plays, holds peaks for 3 seconds and marks the spots that stick out");
        watchButton.onClick = [this] { setWatching (watchButton.getToggleState()); };
        watchButton.setClickingTogglesState (true);
        addAndMakeVisible (watchButton);

        hearButton.setTooltip ("Plays only what the EQ adds or removes, so you can hear exactly what a band does");
        hearButton.setClickingTogglesState (true);
        hearButton.onClick = [this] { setValue (eq::hearChangeIndex, hearButton.getToggleState() ? 1.0f : 0.0f); edited (true); };
        addAndMakeVisible (hearButton);

        matchButton.setTooltip ("Keeps the loudness about the same while you boost or cut, so louder never fools your ears");
        matchButton.setClickingTogglesState (true);
        matchButton.onClick = [this] { setValue (eq::matchLevelIndex, matchButton.getToggleState() ? 1.0f : 0.0f); edited (true); };
        addAndMakeVisible (matchButton);

        linearButton.setTooltip ("Linear phase: the stereo bands change level without shifting timing, at the cost of about 90 ms of delay "
                                 "(the mixer makes up for it). Mid, side, hits and tails bands stay as they are");
        linearButton.setClickingTogglesState (true);
        linearButton.onClick = [this] { studio.checkpoint(); setValue (eq::linearPhaseIndex, linearButton.getToggleState() ? 1.0f : 0.0f); edited (true); };
        addAndMakeVisible (linearButton);

        resonanceButton.setTooltip ("Adaptive Resonance Control (F06): dynamically suppresses moving narrow peaks while protecting consonants, "
                                    "pick attacks and vibrato (adds 1024-sample APDC when enabled; off by default)");
        resonanceButton.setClickingTogglesState (true);
        resonanceButton.onClick = [this]
        {
            studio.checkpoint();
            setValue (eq::resEnabledIndex, resonanceButton.getToggleState() ? 1.0f : 0.0f);
            edited (true);
            resized();
        };
        addAndMakeVisible (resonanceButton);

        auto setupResBox = [this] (juce::ComboBox& box, const juce::String& tip, int paramIdx, const std::vector<std::pair<juce::String, int>>& opts)
        {
            for (const auto& [label, id] : opts)
                box.addItem (label, id);
            box.setTooltip (tip);
            box.setWantsKeyboardFocus (false);
            box.onChange = [this, &box, paramIdx]
            {
                const int sel = box.getSelectedId();
                if (sel > 0)
                {
                    studio.checkpoint();
                    setValue (paramIdx, static_cast<float> (sel - 1));
                    edited (true);
                }
            };
            addAndMakeVisible (box);
        };
        // Store exact values as (val + 1) IDs so 0% is valid JUCE ComboBox ID 1
        setupResBox (resLowBox,   "Lower frequency limit for adaptive resonance tracking", eq::resLowHzIndex,
                     { { "Low: 200 Hz", 201 }, { "Low: 350 Hz", 351 }, { "Low: 500 Hz", 501 },
                       { "Low: 800 Hz", 801 }, { "Low: 1.5 kHz", 1501 }, { "Low: 3 kHz", 3001 } });
        setupResBox (resHighBox,  "Upper frequency limit for adaptive resonance tracking", eq::resHighHzIndex,
                     { { "High: 4 kHz", 4001 }, { "High: 6 kHz", 6001 }, { "High: 8 kHz", 8001 },
                       { "High: 10 kHz", 10001 }, { "High: 14 kHz", 14001 }, { "High: 18 kHz", 18001 } });
        setupResBox (resSensBox,  "Sensitivity to narrow spectral resonances", eq::resSensIndex,
                     { { "Sens: 20%", 21 }, { "Sens: 40%", 41 }, { "Sens: 50%", 51 },
                       { "Sens: 70%", 71 }, { "Sens: 85%", 86 }, { "Sens: 100%", 101 } });
        setupResBox (resCapBox,   "Maximum attenuation cap per resonance bin (strictly bounded)", eq::resMaxCutIndex,
                     { { "Cap: 3 dB", 4 }, { "Cap: 6 dB", 7 }, { "Cap: 9 dB", 10 },
                       { "Cap: 12 dB", 13 }, { "Cap: 15 dB", 16 }, { "Cap: 18 dB", 19 } });
        setupResBox (resAtkBox,   "Attack time for tracking narrow resonances", eq::resAttackIndex,
                     { { "Atk: 5 ms", 6 }, { "Atk: 15 ms", 16 }, { "Atk: 25 ms", 26 },
                       { "Atk: 50 ms", 51 }, { "Atk: 100 ms", 101 } });
        setupResBox (resRelBox,   "Release time when resonance subsides", eq::resReleaseIndex,
                     { { "Rel: 40 ms", 41 }, { "Rel: 80 ms", 81 }, { "Rel: 140 ms", 141 },
                       { "Rel: 250 ms", 251 }, { "Rel: 400 ms", 401 } });
        setupResBox (resTransBox, "Transient protection preserving consonants and guitar pick attacks", eq::resTransientIndex,
                     { { "Trans: 0%", 1 }, { "Trans: 40%", 41 }, { "Trans: 70%", 71 }, { "Trans: 100%", 101 } });

        resListenButton.setTooltip ("Audition ONLY the narrow resonance energy being removed (dry - wet)");
        resListenButton.setClickingTogglesState (true);
        resListenButton.onClick = [this]
        {
            studio.checkpoint();
            setValue (eq::resListenIndex, resListenButton.getToggleState() ? 1.0f : 0.0f);
            edited (true);
        };
        addAndMakeVisible (resListenButton);

        std::vector<ui::Segmented::Item> items;
        for (const auto r : ranges)
            items.push_back ({ juce::String::fromUTF8 ("\xc2\xb1") + juce::String (juce::roundToInt (r)), {}, "Shows " + juce::String (juce::roundToInt (r)) + " dB above and below" });
        rangeBar = std::make_unique<ui::Segmented> (items);
        rangeBar->setSelected (2);
        rangeBar->onChange = [this] (int i) { setRange (i); };
        addAndMakeVisible (*rangeBar);

        amountSlider.setRange (0.0, 200.0, 1.0);
        amountSlider.setDoubleClickReturnValue (true, 100.0);
        amountSlider.setTooltip ("Amount: scales every band, from none (0%) to twice as much (200%). Double-click for 100%");
        amountSlider.onDragStart = [this] { studio.checkpoint(); };
        amountSlider.onValueChange = [this]
        {
            setValue (eq::amountIndex, static_cast<float> (amountSlider.getValue()));
            edited (false);
        };
        addAndMakeVisible (amountSlider);

        presetsButton.setTooltip ("Browse presets, hear them on the playing track, and save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        studio.addListener (this);
        refresh();
        setSize (defaultWidth, defaultHeight);
    }

    StudioEqView::~StudioEqView()
    {
        studio.removeListener (this);
    }

    model::Effect* StudioEqView::effect() { return studio.project().findEffect (effectId); }

    float StudioEqView::value (int index)
    {
        const auto& spec = eq::specs()[static_cast<size_t> (index)];
        if (const auto* e = effect())
            if (const auto it = e->params.find (spec.id); it != e->params.end())
                return juce::jlimit (spec.min, spec.max, it->second);
        return spec.defaultValue;
    }

    void StudioEqView::setValue (int index, float v)
    {
        if (index < 0)
            return;
        const auto& spec = eq::specs()[static_cast<size_t> (index)];
        if (auto* e = effect())
            e->params[spec.id] = juce::jlimit (spec.min, spec.max, v);
    }

    void StudioEqView::edited (bool checkpointFirst)
    {
        (void) checkpointFirst;   // callers that need an undo step take it before changing values
        studio.changed();
    }

    void StudioEqView::projectChanged() { refresh(); }

    void StudioEqView::refresh()
    {
        std::vector<float> values;
        for (size_t i = 0; i < eq::specs().size(); ++i)
            values.push_back (value (static_cast<int> (i)));
        settings = eq::Settings::fromValues (values);

        const auto previous = selected >= 0 && selected < static_cast<int> (visible.size()) ? std::optional<Slot> (visible[static_cast<size_t> (selected)]) : std::nullopt;
        visible.clear();
        if (settings.lowCutOn())
            visible.push_back ({ Slot::Kind::classicLowCut, 0 });
        for (int b = 0; b < eq::bandCount; ++b)
            if (std::abs (settings.gain[static_cast<size_t> (b)]) > 0.01f)
                visible.push_back ({ Slot::Kind::classicBand, b });
        if (settings.highCutOn())
            visible.push_back ({ Slot::Kind::classicHighCut, 0 });
        for (int b = 0; b < eq::freeBandCount; ++b)
            if (settings.free[static_cast<size_t> (b)].shape != eq::Shape::off)
                visible.push_back ({ Slot::Kind::freeBand, b });
        // Nodes in frequency order, so Tab walks them from low to high.
        std::stable_sort (visible.begin(), visible.end(), [this] (const Slot& a, const Slot& b) { return value (freqParam (a)) < value (freqParam (b)); });
        selected = -1;
        if (previous)
            for (size_t i = 0; i < visible.size(); ++i)
                if (visible[i] == *previous)
                    selected = static_cast<int> (i);
        if (dragging >= static_cast<int> (visible.size()))
            dragging = -1;

        hearButton.setToggleState (settings.hearChange, juce::dontSendNotification);
        matchButton.setToggleState (settings.matchLevel, juce::dontSendNotification);
        linearButton.setToggleState (settings.linearPhase, juce::dontSendNotification);
        const bool wasResVisible = resLowBox.isVisible();
        resonanceButton.setToggleState (settings.resEnabled, juce::dontSendNotification);
        resListenButton.setToggleState (settings.resListen, juce::dontSendNotification);

        auto selectNearestId = [] (juce::ComboBox& box, float val)
        {
            const int target = juce::roundToInt (val) + 1;
            int bestId = box.getItemId (0);
            int bestDist = std::abs (bestId - target);
            for (int i = 1; i < box.getNumItems(); ++i)
            {
                const int id = box.getItemId (i);
                const int d = std::abs (id - target);
                if (d < bestDist) { bestDist = d; bestId = id; }
            }
            box.setSelectedId (bestId, juce::dontSendNotification);
        };
        selectNearestId (resLowBox, settings.resLowHz);
        selectNearestId (resHighBox, settings.resHighHz);
        selectNearestId (resSensBox, settings.resSens);
        selectNearestId (resCapBox, settings.resMaxCutDb);
        selectNearestId (resAtkBox, settings.resAttackMs);
        selectNearestId (resRelBox, settings.resReleaseMs);
        selectNearestId (resTransBox, settings.resTransientProtect);

        for (auto* comp : std::initializer_list<juce::Component*> { &resLowBox, &resHighBox, &resSensBox, &resCapBox,
                                                                    &resAtkBox, &resRelBox, &resTransBox, &resListenButton })
            comp->setVisible (settings.resEnabled);
        if (settings.resEnabled && ! isTimerRunning())
            startTimerHz (30);
        if (wasResVisible != settings.resEnabled)
            resized();
        if (! amountSlider.isMouseButtonDown())
            amountSlider.setValue (settings.amount * 100.0, juce::dontSendNotification);
        rebuildCurves();
        repaint();
    }

    void StudioEqView::rebuildCurves()
    {
        totalCurve.assign (points, 0.0f);
        for (int i = 0; i < points; ++i)
            totalCurve[static_cast<size_t> (i)] = eq::responseDb (settings, pointHz (i));
        bandCurves.assign (visible.size(), std::vector<float> (points, 0.0f));
        for (size_t v = 0; v < visible.size(); ++v)
        {
            const auto& slot = visible[v];
            auto& curve = bandCurves[v];
            if (slot.kind == Slot::Kind::freeBand)
            {
                for (int i = 0; i < points; ++i)
                    curve[static_cast<size_t> (i)] = eq::freeBandResponseDb (settings, slot.index, pointHz (i));
                continue;
            }
            // A classic band alone: everything else flat.
            auto only = settings;
            only.outputDb = 0.0f;
            only.matchLevel = false;
            only.dynRange = 0.0f;
            only.gain.fill (0.0f);
            for (auto& f : only.free)
                f.shape = eq::Shape::off;
            if (slot.kind != Slot::Kind::classicLowCut) only.lowCut = eq::cutOffLowHz;
            if (slot.kind != Slot::Kind::classicHighCut) only.highCut = eq::cutOffHighHz;
            if (slot.kind == Slot::Kind::classicBand)
                only.gain[static_cast<size_t> (slot.index)] = settings.gain[static_cast<size_t> (slot.index)];
            for (int i = 0; i < points; ++i)
                curve[static_cast<size_t> (i)] = eq::responseDb (only, pointHz (i));
        }
    }

    // ---------------------------------------------------------------------------------
    int StudioEqView::freqParam (const Slot& s) const
    {
        switch (s.kind)
        {
            case Slot::Kind::freeBand:       return eq::freeFreqIndex (s.index);
            case Slot::Kind::classicLowCut:  return eq::lowCutIndex;
            case Slot::Kind::classicHighCut: return eq::highCutIndex;
            case Slot::Kind::classicBand:    return eq::freqIndex (s.index);
        }
        return -1;
    }

    int StudioEqView::gainParam (const Slot& s) const
    {
        if (s.kind == Slot::Kind::classicBand)
            return eq::gainIndex (s.index);
        if (s.kind == Slot::Kind::freeBand)
        {
            const auto shape = settings.free[static_cast<size_t> (s.index)].shape;
            return shape == eq::Shape::bell || shape == eq::Shape::lowShelf || shape == eq::Shape::highShelf ? eq::freeGainIndex (s.index) : -1;
        }
        return -1;
    }

    int StudioEqView::qParam (const Slot& s) const
    {
        if (s.kind == Slot::Kind::classicBand)
            return eq::qIndex (s.index);
        if (s.kind == Slot::Kind::freeBand)
        {
            const auto shape = settings.free[static_cast<size_t> (s.index)].shape;
            return shape == eq::Shape::bell || shape == eq::Shape::notch ? eq::freeQIndex (s.index) : -1;
        }
        return -1;
    }

    juce::Colour StudioEqView::slotColour (const Slot& s)
    {
        if (s.kind != Slot::Kind::freeBand)
            return colour::textDim;
        return bandColour (bandOf (value (freqParam (s))));
    }

    juce::String StudioEqView::slotBadge (const Slot& s) const
    {
        switch (s.kind)
        {
            case Slot::Kind::freeBand:       return juce::String (s.index + 1);
            case Slot::Kind::classicLowCut:  return "L";
            case Slot::Kind::classicHighCut: return "H";
            case Slot::Kind::classicBand:    return "C";
        }
        return {};
    }

    juce::String StudioEqView::slotTitle (const Slot& s)
    {
        switch (s.kind)
        {
            case Slot::Kind::freeBand:
                return juce::String (s.index + 1) + "  " + eq::shapeName (settings.free[static_cast<size_t> (s.index)].shape);
            case Slot::Kind::classicLowCut:  return "Low cut (classic)";
            case Slot::Kind::classicHighCut: return "High cut (classic)";
            case Slot::Kind::classicBand:
                return juce::String (s.index == 0 ? "Low shelf" : s.index == eq::bandCount - 1 ? "High shelf" : "Bell") + " (classic)";
        }
        return {};
    }

    juce::String StudioEqView::slotDetail (const Slot& s)
    {
        juce::String t = hzText (value (freqParam (s)));
        if (const auto g = gainParam (s); g >= 0)
            t << "  " << dbText (value (g)) << " dB";
        if (const auto q = qParam (s); q >= 0)
            t << "  Q " << juce::String (value (q), 1);
        if (s.kind == Slot::Kind::freeBand)
        {
            const auto& b = settings.free[static_cast<size_t> (s.index)];
            if (b.shape == eq::Shape::lowCut || b.shape == eq::Shape::highCut)
                t << "  " << eq::cutSlopes[std::clamp (b.slope, 0, 2)] << " dB/oct";
        }
        else if (s.kind != Slot::Kind::classicBand)
            t << "  " << (settings.steep ? 24 : 12) << " dB/oct";
        return t;
    }

    // ---------------------------------------------------------------------------------
    juce::Rectangle<int> StudioEqView::resonanceBarArea() const
    {
        if (! settings.resEnabled)
            return {};
        return getLocalBounds().reduced (space::lg, 0).withTrimmedTop (headerHeight).removeFromTop (resBarHeight);
    }

    juce::Rectangle<float> StudioEqView::plotArea() const
    {
        auto r = getLocalBounds().reduced (space::lg, 0);
        r.removeFromTop (headerHeight + (settings.resEnabled ? resBarHeight : 0));
        r.removeFromBottom (stripHeight + space::sm);
        r.removeFromBottom (freqRow);
        r.removeFromRight (gutter);
        return r.toFloat();
    }

    juce::Rectangle<int> StudioEqView::stripArea() const
    {
        return getLocalBounds().reduced (space::lg, 0).removeFromBottom (stripHeight + space::sm).withTrimmedBottom (space::sm);
    }

    float StudioEqView::xFor (double hz) const
    {
        const auto p = plotArea();
        const auto t = std::log (std::clamp (hz, lowHz, highHz) / lowHz) / std::log (highHz / lowHz);
        return p.getX() + static_cast<float> (t) * p.getWidth();
    }

    double StudioEqView::hzFor (float x) const
    {
        const auto p = plotArea();
        const auto t = std::clamp ((x - p.getX()) / std::max (1.0f, p.getWidth()), 0.0f, 1.0f);
        return lowHz * std::pow (highHz / lowHz, static_cast<double> (t));
    }

    float StudioEqView::yFor (float db) const
    {
        const auto p = plotArea();
        return p.getCentreY() - juce::jlimit (-1.0f, 1.0f, db / rangeDb) * (p.getHeight() * 0.5f - 6.0f);
    }

    float StudioEqView::dbFor (float y) const
    {
        const auto p = plotArea();
        return (p.getCentreY() - y) / std::max (1.0f, p.getHeight() * 0.5f - 6.0f) * rangeDb;
    }

    float StudioEqView::ySpectrum (float dbfs) const
    {
        const auto p = plotArea();
        const auto t = juce::jlimit (0.0f, 1.0f, (dbfs - spectrumFloor) / -spectrumFloor);
        return p.getBottom() - t * p.getHeight();
    }

    juce::Point<float> StudioEqView::nodePoint (size_t v)
    {
        const auto& slot = visible[v];
        const auto hz = static_cast<double> (value (freqParam (slot)));
        float db = 0.0f;
        if (const auto g = gainParam (slot); g >= 0)
            db = value (g) * settings.amount;
        else if (v < bandCurves.size())
        {
            // Cuts and notches: on their own curve at their frequency (-3 dB for a cut).
            const auto i = static_cast<size_t> (std::clamp (juce::roundToInt (std::log (hz / lowHz) / std::log (highHz / lowHz) * (points - 1)), 0, points - 1));
            db = std::max (-rangeDb, bandCurves[v][i]);
        }
        return { xFor (hz), yFor (db) };
    }

    int StudioEqView::nodeAt (juce::Point<float> p)
    {
        int best = -1;
        float bestDistance = 14.0f;
        for (size_t v = 0; v < visible.size(); ++v)
            if (const auto d = nodePoint (v).getDistanceFrom (p); d < bestDistance)
            {
                bestDistance = d;
                best = static_cast<int> (v);
            }
        return best;
    }

    int StudioEqView::cardAt (juce::Point<int> p) const
    {
        const auto strip = stripArea();
        if (! strip.contains (p))
            return -2;
        const auto count = static_cast<int> (visible.size()) + 1;
        const auto w = (strip.getWidth() - (count - 1) * space::sm) / std::max (1, count);
        const auto i = (p.x - strip.getX()) / std::max (1, w + space::sm);
        return i >= static_cast<int> (visible.size()) ? -1 : i;   // -1: the "+ band" card
    }

    int StudioEqView::spotAt (juce::Point<float> p) const
    {
        for (size_t i = 0; i < spotBoxes.size(); ++i)
            if (spotBoxes[i].contains (p))
                return static_cast<int> (i);
        return -1;
    }

    int StudioEqView::freeSlotForNewBand()
    {
        for (int b = 0; b < eq::freeBandCount; ++b)
            if (settings.free[static_cast<size_t> (b)].shape == eq::Shape::off)
                return b;
        return -1;
    }

    int StudioEqView::addBand (eq::Shape shape, double hz, float gainDb, float q)
    {
        const auto b = freeSlotForNewBand();
        if (b < 0)
        {
            studio.setMessage ("All eight bands are in use: remove one (double-click its dot) to add another.");
            return -1;
        }
        studio.checkpoint();
        setValue (eq::freeShapeIndex (b), static_cast<float> (shape));
        setValue (eq::freeFreqIndex (b), static_cast<float> (hz));
        setValue (eq::freeGainIndex (b), gainDb);
        setValue (eq::freeQIndex (b), q);
        setValue (eq::freeSlopeIndex (b), 1.0f);
        setValue (eq::freePlaceIndex (b), 0.0f);
        studio.changed();
        for (size_t v = 0; v < visible.size(); ++v)
            if (visible[v] == Slot { Slot::Kind::freeBand, b })
                selected = static_cast<int> (v);
        repaint();
        return b;
    }

    void StudioEqView::removeBand (const Slot& s)
    {
        studio.checkpoint();
        switch (s.kind)
        {
            case Slot::Kind::freeBand:       setValue (eq::freeShapeIndex (s.index), 0.0f); setValue (eq::freeGainIndex (s.index), 0.0f); break;
            case Slot::Kind::classicLowCut:  setValue (eq::lowCutIndex, eq::cutOffLowHz); break;
            case Slot::Kind::classicHighCut: setValue (eq::highCutIndex, eq::cutOffHighHz); break;
            case Slot::Kind::classicBand:    setValue (eq::gainIndex (s.index), 0.0f); break;
        }
        selected = -1;
        studio.changed();
    }

    bool StudioEqView::addDipAt (const HotSpot& spot)
    {
        const auto depth = -std::clamp (spot.excessDb * 0.6f, 2.0f, 9.0f);
        return addBand (eq::Shape::bell, spot.hz, depth, spot.narrow ? 6.0f : 2.5f) >= 0;
    }

    void StudioEqView::setRange (int index)
    {
        rangeDb = ranges[std::clamp (index, 0, 3)];
        rangeBar->setSelected (std::clamp (index, 0, 3));
        repaint();
    }

    void StudioEqView::setWatching (bool on)
    {
        watching = on;
        watchButton.setToggleState (on, juce::dontSendNotification);
        if (on)
            startTimerHz (30);
        else
        {
            stopTimer();
            spots.clear();
            spotBoxes.clear();
        }
        repaint();
    }

    // ---------------------------------------------------------------------------------
    void StudioEqView::takeSpectrum (const std::vector<float>& mono, double rate)
    {
        const auto levels = dsp::spectrum::logLevels (dsp::spectrum::binLevels (mono), rate, points, lowHz, highHz);
        spectrumRate = rate;
        const auto now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (spectrumDb.size() != levels.size())
        {
            spectrumDb = levels;
            holdDb = levels;
            holdUntil.assign (levels.size(), now + holdSeconds);
        }
        else
            for (size_t i = 0; i < levels.size(); ++i)
            {
                // Rises at once, falls about 36 dB a second; peaks hold for three seconds, then fall.
                spectrumDb[i] = std::max (levels[i], spectrumDb[i] - 1.2f);
                if (levels[i] >= holdDb[i] || now > holdUntil[i])
                {
                    holdDb[i] = std::max (levels[i], now > holdUntil[i] ? holdDb[i] - 1.5f : holdDb[i]);
                    if (levels[i] >= holdDb[i] - 0.01f)
                        holdUntil[i] = now + holdSeconds;
                }
            }
        spots.clear();
        for (const auto& found : dsp::spectrum::findHotSpots (spectrumDb, 3, lowHz, highHz))
            spots.push_back ({ found.hz, found.levelDb, found.excessDb, found.narrow, juce::String (found.name), -1 });
        for (auto& spot : spots)
        {
            // Already dipped by a band within a sixth of an octave?
            for (size_t v = 0; v < visible.size(); ++v)
            {
                const auto g = gainParam (visible[v]);
                const auto hz = static_cast<double> (value (freqParam (visible[v])));
                if (g >= 0 && value (g) < -0.5f && std::abs (std::log2 (hz / spot.hz)) < 1.0 / 6.0)
                    spot.dippedBy = visible[v].kind == Slot::Kind::freeBand ? visible[v].index + 1 : 0;
            }
        }
    }

    void StudioEqView::holdSpectrum (const std::vector<float>& mono, double rate)
    {
        spectrumDb.clear();
        takeSpectrum (mono, rate);
        spectrumLive = false;
        repaint();
    }

    void StudioEqView::setPreviewResonanceCurve (const std::vector<float>& curveDb)
    {
        resCurveDb.fill (0.0f);
        for (size_t i = 0; i < resCurveDb.size() && i < curveDb.size(); ++i)
            resCurveDb[i] = curveDb[i];
        resPreviewOverride = true;
        repaint();
    }

    void StudioEqView::timerCallback()
    {
        bool anyRepaint = false;
        if (settings.resEnabled && ! resPreviewOverride && studio.isPlaying())
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                if (eq::readResonanceCurve (*fx, resCurveDb.data(), static_cast<int> (resCurveDb.size())) > 0)
                    anyRepaint = true;
            }
        }
        if (! watching)
        {
            if (anyRepaint)
                repaint (plotArea().expanded (4.0f).toNearestInt());
            return;
        }
        if (studio.isPlaying())
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                std::vector<float> mono (static_cast<size_t> (dsp::spectrum::fftSize));
                const auto got = eq::readInput (*fx, mono.data(), static_cast<int> (mono.size()));
                if (got >= 1024)
                {
                    mono.resize (static_cast<size_t> (got));
                    takeSpectrum (mono, studio.player().sampleRateInUse() > 0.0 ? studio.player().sampleRateInUse() : 48000.0);
                    spectrumLive = true;
                    repaint (plotArea().expanded (4.0f).toNearestInt());
                    return;
                }
            }
        if (spectrumLive)
        {
            spectrumLive = false;   // keeps the last picture
            repaint();
        }
    }

    // ---------------------------------------------------------------------------------
    void StudioEqView::resized()
    {
        auto header = getLocalBounds().reduced (space::lg, 0).removeFromTop (headerHeight).withSizeKeepingCentre (getWidth() - 2 * space::lg, size::controlHeight);
        // The title takes what the controls leave, up to 190 px; the Amount slider narrows first.
        const auto controls = 76 + 116 + 102 + 94 + 160 + amountLabelWidth + 96 + 82 + 5 * space::sm + 2 * space::md;
        const auto sliderWidth = std::clamp (header.getWidth() - controls - 110, 76, 130);
        header.removeFromLeft (std::clamp (header.getWidth() - controls - sliderWidth, 0, 190));   // title
        presetsButton.setBounds (header.removeFromRight (82));
        header.removeFromRight (space::sm);
        matchButton.setBounds (header.removeFromRight (96));
        header.removeFromRight (space::sm);
        amountSlider.setBounds (header.removeFromRight (sliderWidth));
        header.removeFromRight (amountLabelWidth);   // "AMOUNT 100%" label
        header.removeFromRight (space::md);
        rangeBar->setBounds (header.removeFromRight (160));
        header.removeFromRight (space::md);
        resonanceButton.setBounds (header.removeFromRight (94));
        header.removeFromRight (space::sm);
        linearButton.setBounds (header.removeFromRight (102));
        header.removeFromRight (space::sm);
        hearButton.setBounds (header.removeFromRight (116));
        header.removeFromRight (space::sm);
        watchButton.setBounds (header.removeFromRight (76));

        if (settings.resEnabled)
        {
            auto rbar = resonanceBarArea().reduced (0, 4);
            const auto placeR = [&rbar] (juce::Component& comp, int width)
            {
                comp.setBounds (rbar.removeFromLeft (width));
                rbar.removeFromLeft (space::xs);
            };
            placeR (resLowBox,   118);
            placeR (resHighBox,  122);
            placeR (resSensBox,  106);
            placeR (resCapBox,   104);
            placeR (resAtkBox,   104);
            placeR (resRelBox,   108);
            placeR (resTransBox, 114);
            resListenButton.setBounds (rbar.removeFromRight (122));
        }
    }

    void StudioEqView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        paintHeader (g, getLocalBounds().reduced (space::lg, 0).removeFromTop (headerHeight));
        paintPlot (g, plotArea());
        paintStrip (g, stripArea());
    }

    void StudioEqView::paintHeader (juce::Graphics& g, juce::Rectangle<int> r)
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        const auto& mixer = studio.project().mixer;
        const auto where = ch == 0 ? juce::String ("Master")
                                   : ch > 0 && ch < static_cast<int> (mixer.size()) ? juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()) : juce::String();
        auto title = r.withRight (std::max (r.getX(), watchButton.getX() - space::md));
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        g.drawText ("Studio EQ", title.removeFromLeft (84), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (where, title, juce::Justification::centredLeft, true);

        // "Amount 100%" left of the slider.
        const auto s = amountSlider.getBounds();
        g.setColour (colour::textDim);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText ("AMOUNT", juce::Rectangle<int> (s.getX() - amountLabelWidth, s.getY(), 56, s.getHeight()), juce::Justification::centredLeft);
        g.setColour (colour::text);
        g.setFont (monoFont (type::label));
        g.drawText (juce::String (juce::roundToInt (settings.amount * 100.0f)) + "%",
                    juce::Rectangle<int> (s.getX() - amountLabelWidth + 56, s.getY(), amountLabelWidth - 56 - space::xs, s.getHeight()),
                    juce::Justification::centredRight);

        g.setColour (colour::hairline);
        g.fillRect (getLocalBounds().getX(), r.getBottom() - 1, getWidth(), 1);
    }

    void StudioEqView::paintPlot (juce::Graphics& g, juce::Rectangle<float> p)
    {
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (p.expanded (2.0f), size::radius);

        // Grid: decades and their 2 and 5, dB lines at quarters of the range.
        for (const double decade : { 10.0, 100.0, 1000.0, 10000.0 })
            for (const double m : { 1.0, 2.0, 5.0 })
            {
                const auto hz = decade * m;
                if (hz < lowHz || hz > highHz)
                    continue;
                const auto x = xFor (hz);
                g.setColour (m == 1.0 ? colour::gridBar : colour::gridBeat);
                g.fillRect (x, p.getY(), 1.0f, p.getHeight());
                if (m != 5.0 || decade >= 1000.0)
                {
                    g.setColour (colour::textFaint);
                    g.setFont (monoFont (type::caption));
                    g.drawText (hzText (hz).replace (" Hz", "").replace (" kHz", "k"), juce::Rectangle<float> (x - 24.0f, p.getBottom() + 2.0f, 48.0f, static_cast<float> (freqRow - 2)),
                                juce::Justification::centred);
                }
            }
        for (int k = -2; k <= 2; ++k)
        {
            const auto db = rangeDb * static_cast<float> (k) * 0.5f;
            const auto y = yFor (db);
            g.setColour (k == 0 ? colour::lineStrong : colour::gridBeat);
            g.fillRect (p.getX(), y, p.getWidth(), 1.0f);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText (k == 0 ? juce::String ("0") : dbText (db, rangeDb < 6.0f ? 1 : 0), juce::Rectangle<float> (p.getRight() + 4.0f, y - 8.0f, static_cast<float> (gutter - 4), 16.0f),
                        juce::Justification::centredLeft);
        }

        const auto step = p.getWidth() / static_cast<float> (points - 1);
        auto xAt = [&p, step] (int i) { return p.getX() + step * static_cast<float> (i); };

        // Watch mode: the live input, filled, with its peak hold dotted above.
        if (watching && spectrumDb.size() == static_cast<size_t> (points))
        {
            juce::Path fill, hold;
            fill.startNewSubPath (p.getX(), p.getBottom());
            for (int i = 0; i < points; ++i)
                fill.lineTo (xAt (i), ySpectrum (spectrumDb[static_cast<size_t> (i)]));
            fill.lineTo (p.getRight(), p.getBottom());
            fill.closeSubPath();
            g.setColour (colour::accent.withAlpha (0.16f));
            g.fillPath (fill);
            for (int i = 0; i < points; ++i)
                if (i == 0) hold.startNewSubPath (xAt (i), ySpectrum (holdDb[static_cast<size_t> (i)]));
                else hold.lineTo (xAt (i), ySpectrum (holdDb[static_cast<size_t> (i)]));
            juce::Path dashed;
            const float dashes[] { 2.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, hold, dashes, 2);
            g.setColour (colour::textDim.withAlpha (0.7f));
            g.fillPath (dashed);
        }

        // Each band's own shape, filled in its colour.
        for (size_t v = 0; v < visible.size() && v < bandCurves.size(); ++v)
        {
            const auto c = slotColour (visible[v]);
            juce::Path shape;
            shape.startNewSubPath (p.getX(), yFor (0.0f));
            for (int i = 0; i < points; ++i)
                shape.lineTo (xAt (i), yFor (bandCurves[v][static_cast<size_t> (i)]));
            shape.lineTo (p.getRight(), yFor (0.0f));
            shape.closeSubPath();
            const bool sel = static_cast<int> (v) == selected;
            g.setColour (c.withAlpha (sel ? 0.34f : 0.2f));
            g.fillPath (shape);
            g.setColour (c.withAlpha (sel ? 0.9f : 0.5f));
            g.strokePath (shape, juce::PathStrokeType (1.0f));
        }

        // The whole EQ.
        {
            juce::Path curve;
            for (int i = 0; i < points; ++i)
                if (i == 0) curve.startNewSubPath (xAt (i), yFor (totalCurve[static_cast<size_t> (i)]));
                else curve.lineTo (xAt (i), yFor (totalCurve[static_cast<size_t> (i)]));
            g.setColour (colour::text);
            g.strokePath (curve, juce::PathStrokeType (2.0f));
        }

        // F06 · Adaptive Resonance Control: frequency window limits + live attenuation curve
        if (settings.resEnabled)
        {
            const float xLo = xFor (std::min (settings.resLowHz, settings.resHighHz));
            const float xHi = xFor (std::max (settings.resLowHz, settings.resHighHz));
            g.setColour (colour::canvas.withAlpha (0.42f));
            if (xLo > p.getX())
                g.fillRect (juce::Rectangle<float> (p.getX(), p.getY(), xLo - p.getX(), p.getHeight()));
            if (xHi < p.getRight())
                g.fillRect (juce::Rectangle<float> (xHi, p.getY(), p.getRight() - xHi, p.getHeight()));
            g.setColour (juce::Colour (0xff38bdf8).withAlpha (0.55f));
            g.drawVerticalLine (juce::roundToInt (xLo), p.getY(), p.getBottom());
            g.drawVerticalLine (juce::roundToInt (xHi), p.getY(), p.getBottom());

            juce::Path resFill, resStroke;
            resFill.startNewSubPath (p.getX(), yFor (0.0f));
            for (int i = 0; i < eq::resCurvePoints; ++i)
            {
                const double frac = static_cast<double> (i) / static_cast<double> (eq::resCurvePoints - 1);
                const double hz = lowHz * std::pow (highHz / lowHz, frac);
                const float x = xFor (hz);
                const float y = yFor (resCurveDb[static_cast<size_t> (i)]);
                resFill.lineTo (x, y);
                if (i == 0) resStroke.startNewSubPath (x, y);
                else resStroke.lineTo (x, y);
            }
            resFill.lineTo (p.getRight(), yFor (0.0f));
            resFill.closeSubPath();
            const juce::Colour resCol = settings.resListen ? colour::warning : juce::Colour (0xff38bdf8);
            g.setColour (resCol.withAlpha (0.24f));
            g.fillPath (resFill);
            g.setColour (resCol.withAlpha (0.95f));
            g.strokePath (resStroke, juce::PathStrokeType (1.8f));
        }

        // Nodes.
        for (size_t v = 0; v < visible.size(); ++v)
        {
            const auto pt = nodePoint (v);
            const auto c = slotColour (visible[v]);
            const bool sel = static_cast<int> (v) == selected;
            const auto radius = sel ? 10.0f : 8.5f;
            g.setColour (colour::canvas);
            g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (pt));
            g.setColour (sel ? c : c.withAlpha (0.85f));
            g.drawEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (pt).reduced (0.75f), sel ? 2.0f : 1.5f);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (slotBadge (visible[v]), juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (pt), juce::Justification::centred);
            if (visible[v].kind == Slot::Kind::freeBand)
            {
                const auto place = settings.free[static_cast<size_t> (visible[v].index)].place;
                if (place != eq::Place::stereo)
                {
                    g.setColour (c);
                    g.setFont (font (type::caption - 1.0f, Weight::semibold));
                    g.drawText (place == eq::Place::mid ? "M" : "S", juce::Rectangle<float> (14.0f, 12.0f).withCentre (pt.translated (radius + 6.0f, -radius)), juce::Justification::centred);
                }
            }
        }

        // Watch mode labels.
        spotBoxes.clear();
        if (watching)
            for (const auto& spot : spots)
            {
                const auto x = xFor (spot.hz);
                const auto y = ySpectrum (spot.levelDb);
                const auto c = bandColour (bandOf (spot.hz));
                const juce::String dot (juce::CharPointer_UTF8 (" \xc2\xb7 "));
                const auto line1 = spot.name + " " + hzText (spot.hz) + dot + noteFor (spot.hz) + dot
                                 + juce::String (juce::roundToInt (spot.excessDb)) + " dB over its neighbours";
                const auto line2 = spot.dippedBy > 0 ? "Dipped by band " + juce::String (spot.dippedBy)
                                 : spot.dippedBy == 0 ? juce::String ("Dipped by a classic band") : juce::String ("+ Add a dip here");
                const auto w = static_cast<float> (std::max (juce::GlyphArrangement::getStringWidthInt (font (type::label, Weight::semibold), line1),
                                                             juce::GlyphArrangement::getStringWidthInt (font (type::label), line2)) + 3 * space::sm + 12);
                auto box = juce::Rectangle<float> (w, 40.0f).withCentre ({ x, y - 34.0f });
                box = box.withX (juce::jlimit (p.getX() + 2.0f, p.getRight() - w - 2.0f, box.getX())).withY (std::max (p.getY() + 20.0f, box.getY()));
                // Labels never cover each other: step up, then down, until this one is clear.
                const auto clear = [this] (juce::Rectangle<float> r)
                {
                    return std::none_of (spotBoxes.begin(), spotBoxes.end(), [r] (const auto& b) { return b.expanded (2.0f).intersects (r); });
                };
                for (const auto dy : { 0.0f, -46.0f, -92.0f, 46.0f, 92.0f, 138.0f })
                    if (const auto shifted = box.translated (0.0f, dy); shifted.getY() >= p.getY() + 20.0f && shifted.getBottom() <= p.getBottom() && clear (shifted))
                    {
                        box = shifted;
                        break;
                    }
                g.setColour (colour::panel.withAlpha (0.94f));
                g.fillRoundedRectangle (box, size::radiusSmall);
                g.setColour (c);
                g.drawRoundedRectangle (box.reduced (0.5f), size::radiusSmall, 1.0f);
                if (y > box.getBottom())
                    g.fillRect (juce::Rectangle<float> (1.0f, y - box.getBottom()).withPosition (x, box.getBottom()));
                else if (y < box.getY())
                    g.fillRect (juce::Rectangle<float> (1.0f, box.getY() - y).withPosition (x, y));
                auto inner = box.reduced (static_cast<float> (space::sm), 3.0f);
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::semibold));
                g.drawText (line1, inner.removeFromTop (17.0f), juce::Justification::centredLeft);
                g.setColour (spot.dippedBy >= 0 ? colour::textDim : c);
                g.setFont (font (type::label));
                g.drawText (line2, inner, juce::Justification::centredLeft);
                spotBoxes.push_back (box);
            }

        // Legend and cursor readout.
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        const auto legend = watching ? juce::String ("Live input, dotted: peak hold 3 s.  ") : juce::String();
        g.drawText (legend + "Drag a dot, wheel for width, double-click the curve for a new band, right-click a dot for its shape.",
                    p.reduced (static_cast<float> (space::sm)).removeFromTop (16.0f), juce::Justification::centredLeft, true);
        if (p.contains (hoverPoint))
        {
            const auto hz = hzFor (hoverPoint.x);
            g.setColour (colour::lineStrong);
            g.fillRect (hoverPoint.x, p.getY(), 1.0f, p.getHeight());
            auto text = hzText (hz) + "  " + noteFor (hz);
            if (watching && spectrumDb.size() == static_cast<size_t> (points))
            {
                const auto i = static_cast<size_t> (std::clamp (juce::roundToInt ((hoverPoint.x - p.getX()) / step), 0, points - 1));
                text << "  " << juce::String (juce::roundToInt (spectrumDb[i])) << " dB";
            }
            else
                text << "  EQ " << dbText (eq::responseDb (settings, hz)) << " dB";
            const auto w = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (monoFont (type::label), text) + 2 * space::sm);
            const auto box = juce::Rectangle<float> (w, 20.0f).withCentre ({ juce::jlimit (p.getX() + w * 0.5f, p.getRight() - w * 0.5f, hoverPoint.x), p.getBottom() - 14.0f });
            g.setColour (colour::raised);
            g.fillRoundedRectangle (box, size::radiusSmall);
            g.setColour (colour::text);
            g.setFont (monoFont (type::label));
            g.drawText (text, box, juce::Justification::centred);
        }
        if (settings.hearChange)
        {
            g.setColour (colour::warning);
            g.setFont (font (type::label, Weight::semibold));
            g.drawText ("Hearing only the change", p.reduced (static_cast<float> (space::sm)).removeFromTop (34.0f).removeFromBottom (16.0f), juce::Justification::centredRight);
        }
    }

    void StudioEqView::paintStrip (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto count = static_cast<int> (visible.size()) + 1;
        const auto w = (r.getWidth() - (count - 1) * space::sm) / std::max (1, count);
        for (int i = 0; i < count; ++i)
        {
            auto card = juce::Rectangle<int> (r.getX() + i * (w + space::sm), r.getY(), w, r.getHeight());
            if (i == count - 1)
            {
                const bool full = freeSlotForNewBand() < 0;
                g.setColour (colour::control);
                g.fillRoundedRectangle (card.toFloat(), size::radius);
                g.setColour (full ? colour::textFaint : colour::textDim);
                g.setFont (font (type::label));
                g.drawText (full ? juce::String ("All 8 bands in use") : juce::String ("+ band (up to 8)"), card, juce::Justification::centred);
                break;
            }
            const auto& slot = visible[static_cast<size_t> (i)];
            const auto c = slotColour (slot);
            const bool sel = i == selected;
            g.setColour (sel ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (card.toFloat(), size::radius);
            g.setColour (c);
            g.fillRoundedRectangle (card.removeFromTop (3).toFloat(), 1.5f);
            if (sel)
            {
                g.setColour (c);
                g.drawRoundedRectangle (card.toFloat().withTop (static_cast<float> (r.getY())).reduced (0.5f), size::radius, 1.5f);
            }
            auto inner = card.reduced (space::md, space::xs);
            auto top = inner.removeFromTop (22);
            if (slot.kind == Slot::Kind::freeBand)
            {
                const auto place = settings.free[static_cast<size_t> (slot.index)].place;
                auto chipArea = top.removeFromRight (60).withSizeKeepingCentre (56, 16).toFloat();
                g.setColour (colour::line);
                g.drawRoundedRectangle (chipArea, 8.0f, 1.0f);
                g.setColour (place == eq::Place::stereo ? colour::textDim : c);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (juce::String (eq::placeName (place)).toUpperCase(), chipArea, juce::Justification::centred);
                if (const auto timing = settings.free[static_cast<size_t> (slot.index)].timing; timing != eq::Timing::always)
                {
                    top.removeFromRight (space::xs);
                    const auto timingArea = top.removeFromRight (52).withSizeKeepingCentre (48, 16).toFloat();
                    g.setColour (c);
                    g.drawRoundedRectangle (timingArea, 8.0f, 1.0f);
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (juce::String (eq::timingName (timing)).toUpperCase(), timingArea, juce::Justification::centred);
                }
            }
            g.setColour (colour::text);
            g.setFont (font (type::body, Weight::semibold));
            g.drawText (slotTitle (slot), top, juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (monoFont (type::label));
            g.drawText (slotDetail (slot), inner.removeFromTop (18), juce::Justification::centredLeft, true);
        }
    }

    // ---------------------------------------------------------------------------------
    void StudioEqView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        dragging = -1;
        moved = false;
        if (const auto s = spotAt (e.position); s >= 0)
        {
            if (spots[static_cast<size_t> (s)].dippedBy < 0)
                (void) addDipAt (spots[static_cast<size_t> (s)]);
            return;
        }
        if (const auto card = cardAt (e.getPosition()); card != -2)
        {
            if (card == -1)
            {
                // A new bell where the next free band sits by default, flat, ready to drag.
                const auto b = freeSlotForNewBand();
                if (b >= 0)
                    (void) addBand (eq::Shape::bell, eq::specs()[static_cast<size_t> (eq::freeFreqIndex (b))].defaultValue, 0.0f, 1.0f);
                else
                    studio.setMessage ("All eight bands are in use: remove one (double-click its dot) to add another.");
                return;
            }
            selected = card;
            if (e.mods.isPopupMenu())
                showBandMenu (static_cast<size_t> (card));
            repaint();
            return;
        }
        const auto node = nodeAt (e.position);
        selected = node;
        if (node >= 0 && e.mods.isPopupMenu())
        {
            showBandMenu (static_cast<size_t> (node));
            return;
        }
        dragging = node;
        dragStart = e.position;
        repaint();
    }

    void StudioEqView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragging < 0 || dragging >= static_cast<int> (visible.size()) || e.getDistanceFromDragStart() < 2)
            return;
        if (! moved)
        {
            studio.checkpoint();   // the whole drag is one undo step
            moved = true;
        }
        const auto slot = visible[static_cast<size_t> (dragging)];
        auto hz = hzFor (e.position.x);
        if (slot.kind == Slot::Kind::classicBand)
            hz = juce::jlimit (static_cast<double> (eq::minFreq (slot.index)), static_cast<double> (eq::maxFreq (slot.index)), hz);
        if (e.mods.isShiftDown())
            hz = value (freqParam (slot));   // Shift: gain only
        setValue (freqParam (slot), static_cast<float> (hz));
        if (const auto g = gainParam (slot); g >= 0 && ! e.mods.isAltDown())   // Alt: frequency only
            setValue (g, dbFor (e.position.y) / std::max (0.05f, settings.amount));
        studio.changed();
    }

    void StudioEqView::mouseUp (const juce::MouseEvent&)
    {
        dragging = -1;
        moved = false;
    }

    void StudioEqView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (! plotArea().contains (e.position))
            return;
        if (const auto node = nodeAt (e.position); node >= 0)
        {
            removeBand (visible[static_cast<size_t> (node)]);
            return;
        }
        auto gain = dbFor (e.position.y);
        if (std::abs (gain) < 0.5f)
            gain = 0.0f;
        (void) addBand (eq::Shape::bell, hzFor (e.position.x), juce::jlimit (-24.0f, 24.0f, gain), 1.0f);
    }

    void StudioEqView::mouseMove (const juce::MouseEvent& e)
    {
        hoverPoint = e.position;
        repaint (plotArea().expanded (4.0f).toNearestInt());
    }

    void StudioEqView::mouseExit (const juce::MouseEvent&)
    {
        hoverPoint = { -1.0f, -1.0f };
        repaint();
    }

    void StudioEqView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        auto node = nodeAt (e.position);
        if (node < 0)
            node = selected;
        if (node < 0 || node >= static_cast<int> (visible.size()))
            return;
        const auto q = qParam (visible[static_cast<size_t> (node)]);
        if (q < 0)
            return;
        studio.checkpoint();
        setValue (q, value (q) * std::pow (1.15f, w.deltaY * 4.0f));
        selected = node;
        studio.changed();
    }

    bool StudioEqView::keyPressed (const juce::KeyPress& key)
    {
        const auto count = static_cast<int> (visible.size());
        if (key == juce::KeyPress::tabKey && count > 0)
        {
            selected = (selected + (key.getModifiers().isShiftDown() ? count - 1 : 1)) % count;
            repaint();
            return true;
        }
        if (selected < 0 || selected >= count)
            return false;
        const auto slot = visible[static_cast<size_t> (selected)];
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            removeBand (slot);
            return true;
        }
        const bool fine = key.getModifiers().isShiftDown();
        if (key == juce::KeyPress::leftKey || key == juce::KeyPress::rightKey)
        {
            studio.checkpoint();
            const auto f = freqParam (slot);
            const auto factor = std::pow (2.0f, (fine ? 1.0f / 24.0f : 1.0f / 6.0f) * (key == juce::KeyPress::rightKey ? 1.0f : -1.0f));
            setValue (f, value (f) * factor);
            studio.changed();
            return true;
        }
        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            if (const auto g = gainParam (slot); g >= 0)
            {
                studio.checkpoint();
                setValue (g, value (g) + (fine ? 0.1f : 0.5f) * (key == juce::KeyPress::upKey ? 1.0f : -1.0f));
                studio.changed();
                return true;
            }
        }
        return false;
    }

    juce::String StudioEqView::getTooltip()
    {
        const auto pos = getMouseXYRelative().toFloat();
        if (const auto node = nodeAt (pos); node >= 0)
            return slotTitle (visible[static_cast<size_t> (node)]) + ": " + slotDetail (visible[static_cast<size_t> (node)])
                   + (visible[static_cast<size_t> (node)].kind == Slot::Kind::freeBand ? "" : ". A band from the classic layout; it keeps its shape");
        if (spotAt (pos) >= 0)
            return "Click to add a dip here";
        return {};
    }

    void StudioEqView::showBandMenu (size_t v)
    {
        if (v >= visible.size())
            return;
        const auto slot = visible[v];
        juce::PopupMenu m;
        if (slot.kind == Slot::Kind::freeBand)
        {
            const auto& band = settings.free[static_cast<size_t> (slot.index)];
            juce::PopupMenu shapes, places, slopes, timings;
            for (int s = 1; s <= 6; ++s)
                shapes.addItem (100 + s, eq::shapeName (static_cast<eq::Shape> (s)), true, static_cast<int> (band.shape) == s);
            m.addSubMenu ("Shape", shapes);
            for (int p = 0; p < 3; ++p)
                places.addItem (200 + p, juce::String (eq::placeName (static_cast<eq::Place> (p)))
                                             + (p == 0 ? " (the whole sound)" : p == 1 ? " (the centre)" : " (the width)"),
                                true, static_cast<int> (band.place) == p);
            m.addSubMenu ("Works on", places);
            for (int t = 0; t < 3; ++t)
                timings.addItem (400 + t, juce::String (eq::timingName (static_cast<eq::Timing> (t)))
                                              + (t == 0 ? " (every moment)" : t == 1 ? " (the start of each sound)" : " (what rings on after)"),
                                 true, static_cast<int> (band.timing) == t);
            m.addSubMenu ("When", timings);
            if (band.shape == eq::Shape::lowCut || band.shape == eq::Shape::highCut)
            {
                for (int s = 0; s < 3; ++s)
                    slopes.addItem (300 + s, juce::String (eq::cutSlopes[s]) + " dB per octave", true, band.slope == s);
                m.addSubMenu ("Slope", slopes);
            }
        }
        else
            m.addItem (-1, "A classic band keeps its shape", false);
        m.addSeparator();
        m.addItem (1, "Remove");
        juce::Component::SafePointer<StudioEqView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (juce::Rectangle<int> (1, 1).withPosition (localPointToGlobal (nodePoint (v).toInt()))),
                         [safe, slot] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& view = *safe;
            if (r == 1)
            {
                view.removeBand (slot);
                return;
            }
            view.studio.checkpoint();
            if (r > 100 && r <= 106) view.setValue (eq::freeShapeIndex (slot.index), static_cast<float> (r - 100));
            else if (r >= 200 && r < 203) view.setValue (eq::freePlaceIndex (slot.index), static_cast<float> (r - 200));
            else if (r >= 300 && r < 303) view.setValue (eq::freeSlopeIndex (slot.index), static_cast<float> (r - 300));
            else if (r >= 400 && r < 403) view.setValue (eq::freeTimingIndex (slot.index), static_cast<float> (r - 400));
            view.studio.changed();
        });
    }
}
