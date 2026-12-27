#include "RhythmStarterView.h"

#include "../Export.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace rhy = model::rhythm;
    namespace st = model::starter;

    namespace
    {
        constexpr const char* tonicNames[] { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

        struct ModeChoice
        {
            model::scale::Mode mode;
            const char* label;
        };

        constexpr ModeChoice modeChoices[] {
            { model::scale::Mode::major, "Major" },
            { model::scale::Mode::minor, "Minor" },
            { model::scale::Mode::dorian, "Dorian" },
            { model::scale::Mode::mixolydian, "Mixolydian" },
            { model::scale::Mode::harmonicMinor, "Harmonic min" },
            { model::scale::Mode::phrygian, "Phrygian" },
            { model::scale::Mode::lydian, "Lydian" },
            { model::scale::Mode::melodicMinor, "Melodic minor" },
            { model::scale::Mode::locrian, "Locrian" },
            { model::scale::Mode::phrygianDominant, "Phrygian dominant" }
        };

        constexpr int barChoices[] { 1, 2, 4, 8 };

        juce::String middot()
        {
            return juce::String (" ") + juce::String::charToString (0x00b7) + " ";
        }

        juce::String shortVoiceLabel (model::grooves::Voice v)
        {
            return juce::String (model::grooves::voiceName (v));
        }
    }

    // -----------------------------------------------------------------------------------------
    class RhythmStarterView::PreviewCanvas final : public juce::Component
    {
    public:
        explicit PreviewCanvas (RhythmStarterView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds().toFloat();
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (bounds, size::radius);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (bounds.reduced (0.5f), size::radius, 1.0f);

            const auto& cur = owner.pack;
            const auto locks = owner.currentLocks();
            const double totalBeats = std::max (4.0, cur.bars * 4.0);
            const int totalSteps = std::max (16, cur.bars * 16);

            auto r = bounds.reduced (10.0f, 8.0f);
            constexpr float labelColW = 76.0f;

            // --- 1. Chord progression strip -------------------------------------------------
            auto chordBand = r.removeFromTop (50.0f);
            {
                auto header = chordBand.removeFromTop (16.0f);
                g.setFont (font (type::label, Weight::semibold));
                g.setColour (colour::text);
                const auto styleName = juce::String (rhy::styleInfo (cur.spec.style).name);
                const auto title = styleName + middot() + juce::String::fromUTF8 (cur.progressionName.c_str())
                                 + " (" + juce::String::fromUTF8 (cur.progressionNumerals.c_str()) + ")";
                g.drawText (title, header.toNearestInt(), juce::Justification::centredLeft, true);

                if (locks.chords)
                {
                    auto badge = header.removeFromRight (88.0f).reduced (0.0f, 1.0f);
                    g.setColour (colour::warning.withAlpha (0.22f));
                    g.fillRoundedRectangle (badge, size::radiusSmall);
                    g.setColour (colour::warning);
                    g.setFont (font (10.0f, Weight::semibold));
                    g.drawText ("CHORDS LOCKED", badge.toNearestInt(), juce::Justification::centred);
                }

                chordBand.removeFromTop (3.0f);
                auto laneLabel = chordBand.removeFromLeft (labelColW);
                g.setFont (font (type::caption, Weight::semibold));
                g.setColour (colour::textDim);
                g.drawText ("Chords", laneLabel.toNearestInt(), juce::Justification::centredLeft);

                const auto laneRect = chordBand;
                for (const auto& c : cur.chords)
                {
                    const float x0 = laneRect.getX() + static_cast<float> (c.beat / totalBeats) * laneRect.getWidth();
                    const float x1 = laneRect.getX() + static_cast<float> ((c.beat + c.lengthBeats) / totalBeats) * laneRect.getWidth();
                    auto card = juce::Rectangle<float> (x0, laneRect.getY(), std::max (14.0f, x1 - x0), laneRect.getHeight()).reduced (1.5f, 0.0f);

                    const auto fill = ui::contentColour (model::harmony::chordColour (c));
                    g.setColour (locks.chords ? fill.withAlpha (0.72f) : fill);
                    g.fillRoundedRectangle (card, size::radiusSmall);
                    g.setColour (colour::hairline.withAlpha (0.45f));
                    g.drawRoundedRectangle (card, size::radiusSmall, 1.0f);

                    const auto ink = ui::textOnColour (fill);
                    const auto name = juce::String::fromUTF8 (model::harmony::chordName (c, cur.spec.key).c_str());
                    const auto num = juce::String::fromUTF8 (model::harmony::numeral (c, cur.spec.key).text().c_str());

                    auto topText = card.reduced (5.0f, 1.0f);
                    auto botText = topText.removeFromBottom (topText.getHeight() * 0.44f);
                    g.setColour (ink);
                    g.setFont (font (type::label, Weight::semibold));
                    g.drawText (name, topText.toNearestInt(), juce::Justification::centredLeft, true);
                    g.setColour (ink.withAlpha (0.80f));
                    g.setFont (monoFont (10.0f));
                    g.drawText (num, botText.toNearestInt(), juce::Justification::centredLeft, true);
                }
            }

            r.removeFromTop (8.0f);

            // --- 2. Multi-bar drum step grid ------------------------------------------------
            const float drumH = std::max (66.0f, r.getHeight() * 0.46f);
            auto drumBand = r.removeFromTop (drumH);
            {
                auto sectionHdr = drumBand.removeFromTop (15.0f);
                g.setFont (font (type::caption, Weight::semibold));
                g.setColour (colour::textDim);
                g.drawText ("Drums (" + juce::String (cur.drums.totalHits()) + " hits)",
                            sectionHdr.toNearestInt(), juce::Justification::centredLeft);
                if (locks.drums)
                {
                    g.setColour (colour::warning);
                    g.setFont (font (10.0f, Weight::semibold));
                    g.drawText ("LOCKED", sectionHdr.removeFromRight (52.0f).toNearestInt(), juce::Justification::centredRight);
                }
                drumBand.removeFromTop (2.0f);

                // Collect active drum lanes in canonical order
                std::vector<model::grooves::Voice> activeVoices;
                for (const auto& [voice, steps] : cur.drums.grid.rows)
                {
                    if (cur.drums.hitCount (voice) > 0)
                        activeVoices.push_back (voice);
                }
                if (activeVoices.empty())
                    activeVoices.push_back (model::grooves::Voice::kick);

                const int numRows = static_cast<int> (activeVoices.size());
                const float rowH = drumBand.getHeight() / static_cast<float> (std::max (1, numRows));
                const auto gridRect = drumBand.withTrimmedLeft (labelColW);

                // Turnaround bar subtle highlight on final bar (when bars >= 2 and fill enabled)
                if (cur.spec.turnaroundFill && cur.bars >= 2)
                {
                    const float barW = gridRect.getWidth() / static_cast<float> (cur.bars);
                    auto fillZone = juce::Rectangle<float> (gridRect.getRight() - barW * 0.5f, gridRect.getY(),
                                                            barW * 0.5f, gridRect.getHeight());
                    g.setColour (colour::accent.withAlpha (0.07f));
                    g.fillRect (fillZone);
                }

                // Vertical bar / beat dividers
                for (int b = 0; b <= cur.bars * 4; ++b)
                {
                    const float x = gridRect.getX() + (static_cast<float> (b) / static_cast<float> (cur.bars * 4)) * gridRect.getWidth();
                    const bool isBar = (b % 4 == 0);
                    g.setColour (isBar ? colour::hairline.brighter (0.18f) : colour::hairline.withAlpha (0.45f));
                    g.drawVerticalLine (static_cast<int> (std::lround (x)), gridRect.getY(), gridRect.getBottom());
                }

                const float stepW = gridRect.getWidth() / static_cast<float> (totalSteps);
                for (int rowIdx = 0; rowIdx < numRows; ++rowIdx)
                {
                    const auto voice = activeVoices[static_cast<size_t> (rowIdx)];
                    const float y0 = drumBand.getY() + rowIdx * rowH;

                    auto lbl = juce::Rectangle<float> (drumBand.getX(), y0, labelColW - 4.0f, rowH);
                    g.setFont (font (type::caption, Weight::medium));
                    g.setColour (colour::textDim);
                    g.drawText (shortVoiceLabel (voice), lbl.toNearestInt(), juce::Justification::centredLeft, true);

                    if (rowIdx > 0)
                    {
                        g.setColour (colour::hairline.withAlpha (0.35f));
                        g.drawHorizontalLine (static_cast<int> (std::lround (y0)), gridRect.getX(), gridRect.getRight());
                    }

                    const auto* steps = cur.drums.stepsFor (voice);
                    if (steps == nullptr)
                        continue;

                    const auto voiceCol = (voice == model::grooves::Voice::kick) ? colour::accent
                                        : (voice == model::grooves::Voice::snare || voice == model::grooves::Voice::clap) ? colour::record
                                        : colour::success;

                    for (int s = 0; s < totalSteps && s < static_cast<int> (steps->size()); ++s)
                    {
                        const auto vel = (*steps)[static_cast<size_t> (s)];
                        if (vel == 0)
                            continue;
                        const float norm = std::clamp (vel / 127.0f, 0.18f, 1.0f);
                        const float x = gridRect.getX() + s * stepW;
                        const float h = std::max (3.0f, (rowH - 4.0f) * norm);
                        auto cell = juce::Rectangle<float> (x + 0.8f, y0 + rowH - 2.0f - h,
                                                            std::max (2.0f, stepW - 1.6f), h);
                        g.setColour (voiceCol.withAlpha (locks.drums ? 0.45f : (0.45f + norm * 0.55f)));
                        g.fillRoundedRectangle (cell, 1.5f);
                    }
                }
            }

            r.removeFromTop (8.0f);

            // --- 3. Bass, Comp & Melody piano-roll strips -----------------------------------
            auto drawNoteLane = [&] (juce::Rectangle<float> area, const juce::String& title,
                                     const std::vector<model::Note>& notes, juce::Colour noteCol,
                                     bool locked, const juce::String& emptyLabel)
            {
                auto lbl = area.removeFromLeft (labelColW);
                g.setFont (font (type::caption, Weight::semibold));
                g.setColour (locked ? colour::warning : colour::textDim);
                g.drawText (locked ? (title + " *") : title, lbl.toNearestInt(), juce::Justification::centredLeft, true);

                g.setColour (colour::panel.withAlpha (0.65f));
                g.fillRoundedRectangle (area, size::radiusSmall);
                g.setColour (colour::hairline.withAlpha (0.65f));
                g.drawRoundedRectangle (area, size::radiusSmall, 1.0f);

                // Bar dividers
                for (int b = 1; b < cur.bars; ++b)
                {
                    const float x = area.getX() + (static_cast<float> (b) / static_cast<float> (cur.bars)) * area.getWidth();
                    g.setColour (colour::hairline.withAlpha (0.6f));
                    g.drawVerticalLine (static_cast<int> (std::lround (x)), area.getY() + 1.0f, area.getBottom() - 1.0f);
                }

                if (notes.empty())
                {
                    g.setFont (font (type::caption, Weight::regular));
                    g.setColour (colour::textFaint);
                    g.drawText (emptyLabel, area.toNearestInt(), juce::Justification::centred);
                    return;
                }

                int loKey = 127, hiKey = 0;
                for (const auto& n : notes)
                {
                    loKey = std::min (loKey, n.key);
                    hiKey = std::max (hiKey, n.key);
                }
                const int span = std::max (12, hiKey - loKey + 2);
                const float innerH = std::max (6.0f, area.getHeight() - 6.0f);
                const float noteH = std::clamp (innerH / static_cast<float> (std::min (span, 16)), 2.5f, 6.0f);

                for (const auto& n : notes)
                {
                    const float x0 = area.getX() + static_cast<float> (n.startBeat / totalBeats) * area.getWidth();
                    const float w = std::max (3.0f, static_cast<float> (n.lengthBeats / totalBeats) * area.getWidth() - 1.0f);
                    const float normPitch = static_cast<float> (n.key - loKey) / static_cast<float> (span);
                    const float y = area.getBottom() - 3.0f - noteH - normPitch * (innerH - noteH);
                    const float alpha = locked ? 0.42f : std::clamp (0.45f + n.velocity * 0.55f, 0.45f, 1.0f);
                    g.setColour (noteCol.withAlpha (alpha));
                    g.fillRoundedRectangle (juce::Rectangle<float> (x0, y, w, noteH), 1.5f);
                }
            };

            const float gap = 5.0f;
            const float laneH = std::max (20.0f, (r.getHeight() - 2.0f * gap) / 3.0f);

            const auto bassCol = ui::contentColour (model::paletteColour (1));
            const auto compCol = colour::accent;
            const auto melodyCol = colour::success;

            drawNoteLane (r.removeFromTop (laneH), "Bass", cur.bassNotes, bassCol, locks.bass, "No bass notes");
            r.removeFromTop (gap);
            const auto compLabel = juce::String (st::compInstrumentName (cur.spec.compInstrument));
            drawNoteLane (r.removeFromTop (laneH), compLabel, cur.compNotes, compCol, locks.comp, "No comp notes");
            r.removeFromTop (gap);
            drawNoteLane (r, "Melody", cur.melodyNotes, melodyCol, locks.melody,
                          cur.spec.includeMelody ? "No melody notes" : "Melody off");
        }

    private:
        RhythmStarterView& owner;
    };

    // -----------------------------------------------------------------------------------------
    RhythmStarterView::RhythmStarterView (Studio& s) : studio (s)
    {
        studio.addListener (this);

        // Header actions
        listenButton.setTooltip ("Render and preview the current starter pack twice without modifying the song");
        listenButton.onClick = [this] { toggleAudition(); };
        addAndMakeVisible (listenButton);

        regenerateButton.setTooltip ("Generate a fresh variation using the next seed (keeps locked parts untouched)");
        regenerateButton.onClick = [this]
        {
            seed = (seed >= 9999u) ? 1u : (seed + 1u);
            seedNumber.setValue (static_cast<double> (seed), false);
            feedbackText.clear();
            rebuildPack();
        };
        addAndMakeVisible (regenerateButton);

        applyButton.setTooltip ("Write all unlocked starter parts (Chords, Drums, Bass, Comp, Melody) into the active pattern in one undo step");
        applyButton.onClick = [this] { applyPackToSong(); };
        addAndMakeVisible (applyButton);

        buildArrButton.setTooltip ("Expand this starter into a full multi-section arrangement with energy ramps, drop-outs, transition fills and section markers (one undo step)");
        buildArrButton.onClick = [this] { buildArrangementInSong(); };
        addAndMakeVisible (buildArrButton);

        seedNumber.setCaption ("Seed");
        seedNumber.setValue (static_cast<double> (seed), false);
        seedNumber.setTooltip ("Deterministic generation seed: the same seed and settings always produce the same starter");
        seedNumber.onChange = [this] (double v)
        {
            seed = static_cast<std::uint32_t> (std::clamp (std::lround (v), 1l, 9999l));
            feedbackText.clear();
            rebuildPack();
        };
        addAndMakeVisible (seedNumber);

        // Style selector (all 8 RhythmEngine styles)
        int styleId = 1;
        for (const auto& info : rhy::allStyles())
            styleBox.addItem (info.name, styleId++);
        styleBox.setSelectedId (1, juce::dontSendNotification);
        styleBox.setTooltip ("Style: musical genre & rhythmic style preset");
        styleBox.onChange = [this]
        {
            if (updatingControls)
                return;
            const auto style = static_cast<rhy::Style> (std::clamp (styleBox.getSelectedId() - 1, 0, rhy::styleCount - 1));
            const auto& info = rhy::styleInfo (style);
            updatingControls = true;
            if (! bpmOverridden)
                bpmNumber.setValue (info.defaultBpm, false);
            densityKnob.setValue (info.defaultDensity, juce::dontSendNotification);
            syncopationKnob.setValue (info.defaultSyncopation, juce::dontSendNotification);
            swingKnob.setValue (info.defaultSwing, juce::dontSendNotification);
            updatingControls = false;
            feedbackText.clear();
            rebuildPack();
        };
        addAndMakeVisible (styleBox);

        // Key tonic & mode
        for (int i = 0; i < 12; ++i)
            tonicBox.addItem (tonicNames[i], i + 1);
        tonicBox.setSelectedId (1, juce::dontSendNotification);
        tonicBox.setTooltip ("Song key tonic");
        tonicBox.onChange = [this] { if (! updatingControls) { feedbackText.clear(); rebuildPack(); } };
        addAndMakeVisible (tonicBox);

        for (size_t i = 0; i < std::size (modeChoices); ++i)
            modeBox.addItem (modeChoices[i].label, static_cast<int> (i) + 1);
        modeBox.setSelectedId (1, juce::dontSendNotification);
        modeBox.setTooltip ("Scale / mode");
        modeBox.onChange = [this] { if (! updatingControls) { feedbackText.clear(); rebuildPack(); } };
        addAndMakeVisible (modeBox);

        // Bars
        for (size_t i = 0; i < std::size (barChoices); ++i)
            barsBox.addItem (juce::String (barChoices[i]) + (barChoices[i] == 1 ? " bar" : " bars"), static_cast<int> (i) + 1);
        barsBox.setSelectedId (3, juce::dontSendNotification); // 4 bars default
        barsBox.setTooltip ("Pattern length in bars");
        barsBox.onChange = [this] { if (! updatingControls) { feedbackText.clear(); rebuildPack(); } };
        addAndMakeVisible (barsBox);

        // Comp instrument
        for (int i = 0; i < st::compInstrumentCount; ++i)
            compBox.addItem (st::compInstrumentName (static_cast<st::CompInstrument> (i)), i + 1);
        compBox.setSelectedId (1, juce::dontSendNotification);
        compBox.setTooltip ("Harmonic comping instrument (Keys, strummed Guitar, or sustained Pad)");
        compBox.onChange = [this] { if (! updatingControls) { feedbackText.clear(); rebuildPack(); } };
        addAndMakeVisible (compBox);

        // Full-song arrangement form (Milestone 5D)
        for (int i = 0; i < st::arrangementFormCount; ++i)
            formBox.addItem (st::arrangementFormName (static_cast<st::ArrangementForm> (i)), i + 1);
        formBox.setSelectedId (1, juce::dontSendNotification);
        formBox.setTooltip ("Song form: multi-section arrangement template used by Build arrangement");
        addAndMakeVisible (formBox);

        // BPM
        bpmNumber.setSuffix (" BPM");
        bpmNumber.setValue (rhy::styleInfo (rhy::Style::popRock).defaultBpm, false);
        bpmNumber.setTooltip ("Starter tempo (double-click to type, drag vertically to adjust)");
        bpmNumber.onChange = [this] (double)
        {
            if (updatingControls)
                return;
            bpmOverridden = true;
            feedbackText.clear();
            rebuildPack();
        };
        addAndMakeVisible (bpmNumber);

        // Turnaround fill & Melody toggles
        fillToggle.setToggleState (true, juce::dontSendNotification);
        fillToggle.setTooltip ("Add a bar-end drum fill (and 8-bar turnaround) on the final bar");
        fillToggle.onClick = [this] { feedbackText.clear(); rebuildPack(); };
        addAndMakeVisible (fillToggle);

        melodyToggle.setToggleState (true, juce::dontSendNotification);
        melodyToggle.setTooltip ("Generate an in-key melodic motif");
        melodyToggle.onClick = [this] { feedbackText.clear(); rebuildPack(); };
        addAndMakeVisible (melodyToggle);

        // 6 Feel & Groove knobs
        auto wireKnob = [this] (ui::Knob& k, const juce::String& tip)
        {
            k.setTooltip (tip);
            k.onValueChange = [this] { if (! updatingControls) { feedbackText.clear(); rebuildPack(); } };
            addAndMakeVisible (k);
        };
        wireKnob (energyKnob, "Energy: overall velocity, register lift and harmonic drive");
        wireKnob (densityKnob, "Density: sparse minimal groove -> busy full pattern");
        wireKnob (syncopationKnob, "Syncopation: straight on-beats -> pushed off-beats and ghosts");
        wireKnob (complexityKnob, "Complexity: core triads & roots -> 7ths/9ths, passing bass and richer fills");
        wireKnob (swingKnob, "Swing: shuffle / swing amount applied to 16th off-beats");
        wireKnob (humanizeKnob, "Humanize: deterministic velocity humanization");

        // 5 Per-part locks
        auto wireLock = [this] (ui::PillToggle& b, const juce::String& tip)
        {
            b.setTooltip (tip);
            b.onClick = [this] { rebuildPack(); };
            addAndMakeVisible (b);
        };
        wireLock (lockChords, "Lock Chords: preserve the song's Chord Lane and fit regenerated Bass/Comp/Melody to it");
        wireLock (lockDrums, "Lock Drums: leave existing drum steps untouched on Apply");
        wireLock (lockBass, "Lock Bass: leave existing bass notes untouched on Apply");
        wireLock (lockComp, "Lock Comp: leave existing keys/guitar/pad notes untouched on Apply");
        wireLock (lockMelody, "Lock Melody: leave existing melody notes untouched on Apply");

        preview = std::make_unique<PreviewCanvas> (*this);
        addAndMakeVisible (*preview);

        syncFromSongKey();
        rebuildPack();
    }

    RhythmStarterView::~RhythmStarterView()
    {
        stopAudition();
        studio.removeListener (this);
    }

    void RhythmStarterView::configureForPreview (rhy::Style style, model::scale::SongKey key,
                                                 int bars, st::CompInstrument comp,
                                                 std::uint32_t newSeed, bool includeMelody)
    {
        updatingControls = true;
        styleBox.setSelectedId (static_cast<int> (style) + 1, juce::dontSendNotification);
        tonicBox.setSelectedId (((key.tonic % 12) + 12) % 12 + 1, juce::dontSendNotification);
        int modeIdx = 0;
        for (size_t i = 0; i < std::size (modeChoices); ++i)
            if (modeChoices[i].mode == key.mode)
                modeIdx = static_cast<int> (i);
        modeBox.setSelectedId (modeIdx + 1, juce::dontSendNotification);

        int barIdx = 2;
        for (size_t i = 0; i < std::size (barChoices); ++i)
            if (barChoices[i] == bars)
                barIdx = static_cast<int> (i);
        barsBox.setSelectedId (barIdx + 1, juce::dontSendNotification);

        compBox.setSelectedId (static_cast<int> (comp) + 1, juce::dontSendNotification);
        const auto& info = rhy::styleInfo (style);
        bpmOverridden = false;
        bpmNumber.setValue (info.defaultBpm, false);
        densityKnob.setValue (info.defaultDensity, juce::dontSendNotification);
        syncopationKnob.setValue (info.defaultSyncopation, juce::dontSendNotification);
        swingKnob.setValue (info.defaultSwing, juce::dontSendNotification);
        melodyToggle.setToggleState (includeMelody, juce::dontSendNotification);
        seed = std::max<std::uint32_t> (1u, newSeed);
        seedNumber.setValue (static_cast<double> (seed), false);
        updatingControls = false;
        feedbackText.clear();
        rebuildPack();
    }

    void RhythmStarterView::syncFromSongKey()
    {
        lastSongGeneration = studio.songGeneration();
        lastSongKey = studio.songKey();
        if (! lastSongKey)
        {
            tonicBox.setSelectedId (1, juce::dontSendNotification);
            modeBox.setSelectedId (1, juce::dontSendNotification);
        }
        else if (const auto key = lastSongKey)
        {
            updatingControls = true;
            tonicBox.setSelectedId (((key->tonic % 12) + 12) % 12 + 1, juce::dontSendNotification);
            for (size_t i = 0; i < std::size (modeChoices); ++i)
                if (modeChoices[i].mode == key->mode)
                    modeBox.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
            updatingControls = false;
        }
    }

    st::PartLocks RhythmStarterView::currentLocks() const noexcept
    {
        st::PartLocks locks;
        locks.chords = lockChords.getToggleState();
        locks.drums = lockDrums.getToggleState();
        locks.bass = lockBass.getToggleState();
        locks.comp = lockComp.getToggleState();
        locks.melody = lockMelody.getToggleState();
        return locks;
    }

    st::Spec RhythmStarterView::buildSpec() const
    {
        st::Spec spec;
        spec.style = static_cast<rhy::Style> (std::clamp (styleBox.getSelectedId() - 1, 0, rhy::styleCount - 1));
        spec.key.tonic = std::clamp (tonicBox.getSelectedId() - 1, 0, 11);
        const int modeIdx = std::clamp (modeBox.getSelectedId() - 1, 0, static_cast<int> (std::size (modeChoices)) - 1);
        spec.key.mode = modeChoices[modeIdx].mode;
        const int barIdx = std::clamp (barsBox.getSelectedId() - 1, 0, static_cast<int> (std::size (barChoices)) - 1);
        spec.bars = barChoices[barIdx];
        spec.bpm = bpmNumber.getValue();
        spec.compInstrument = static_cast<st::CompInstrument> (std::clamp (compBox.getSelectedId() - 1, 0, st::compInstrumentCount - 1));
        spec.energy = energyKnob.getValue();
        spec.density = densityKnob.getValue();
        spec.syncopation = syncopationKnob.getValue();
        spec.complexity = complexityKnob.getValue();
        spec.swing = swingKnob.getValue();
        spec.humanize = humanizeKnob.getValue();
        spec.turnaroundFill = fillToggle.getToggleState();
        spec.includeMelody = melodyToggle.getToggleState();
        spec.seed = seed;
        return spec;
    }

    st::ApplyOptions RhythmStarterView::buildApplyOptions() const
    {
        st::ApplyOptions opt;
        opt.locks = currentLocks();
        opt.applyKey = ! opt.locks.chords;
        opt.applyBpm = true;
        opt.applySwing = true;
        return opt;
    }

    void RhythmStarterView::rebuildPack()
    {
        pack = st::generateForProject (studio.project(), buildSpec(), currentLocks());
        if (preview != nullptr)
            preview->repaint();
        repaint();
    }

    void RhythmStarterView::visibilityChanged()
    {
        // The dock retains hidden views. Re-enter on the saved tonic even after
        // auditioning a different chord or starter in the previous visit.
        if (isVisible() && studio.songKey())
        {
            lastSongGeneration = -1;
            projectChanged();
        }
    }

    void RhythmStarterView::projectChanged()
    {
        const bool keyChanged = studio.songGeneration() != lastSongGeneration || studio.songKey() != lastSongKey;
        if (keyChanged)
        {
            stopAudition();
            syncFromSongKey();
            feedbackText.clear();
        }
        if (keyChanged || lockChords.getToggleState())
            rebuildPack();
    }

    juce::AudioBuffer<float> RhythmStarterView::renderAudition (double sampleRate)
    {
        auto copy = studio.project();
        const int repeats = pack.bars <= 2 ? 2 : 1;
        const double beats = st::makeAuditionCopy (copy, pack, buildApplyOptions(), repeats);
        juce::AudioBuffer<float> out;
        if (beats <= 0.0)
            return out;

        constexpr double tail = 0.8;
        const int total = static_cast<int> (std::ceil ((copy.secondsAt (beats) + tail) * sampleRate)) + 4096;
        out.setSize (2, total);
        out.clear();
        int written = 0;
        (void) renderSong (copy, 0.0, beats, tail, sampleRate, [&] (juce::AudioBuffer<float>& b, int n)
        {
            const int take = std::min (n, total - written);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, written, b, std::min (ch, b.getNumChannels() - 1), 0, take);
            written += take;
            return written < total;
        });
        out.setSize (2, written, true);
        return out;
    }

    void RhythmStarterView::toggleAudition()
    {
        if (auditioning)
        {
            stopAudition();
            return;
        }
        constexpr double rate = 48000.0;
        const auto audio = renderAudition (rate);
        if (audio.getNumSamples() == 0)
        {
            feedbackText = "Could not render starter preview.";
            repaint();
            return;
        }
        studio.previewBuffer (audio, rate, 0.0, -3.0f);
        auditioning = true;
        listenButton.setButtonText ("Stop");
        feedbackText = "Previewing " + juce::String (rhy::styleInfo (pack.spec.style).name)
                     + " starter. Your song is untouched.";
        startTimer (200);
        repaint();
    }

    void RhythmStarterView::stopAudition()
    {
        stopTimer();
        if (auditioning && studio.isPreviewing())
            studio.stopPreview();
        auditioning = false;
        listenButton.setButtonText ("Listen");
    }

    void RhythmStarterView::timerCallback()
    {
        if (! studio.isPreviewing())
        {
            stopTimer();
            auditioning = false;
            listenButton.setButtonText ("Listen");
            feedbackText.clear();
            repaint();
        }
    }

    void RhythmStarterView::applyPackToSong()
    {
        stopAudition();

        auto& song = studio.project();
        model::Id patId = studio.selectedPattern();
        auto before = song;
        const size_t mixerSizeBefore = song.mixer.size();

        if (song.findPattern (patId) == nullptr)
        {
            patId = song.addPattern ("Starter");
            studio.selectPattern (patId);
        }

        const auto res = st::applyToProject (song, patId, pack, buildApplyOptions());
        studio.checkpointFrom (std::move (before));
        studio.autoChainNewChannels (mixerSizeBefore);
        studio.changed();

        juce::String msg = "Applied " + juce::String (rhy::styleInfo (pack.spec.style).name) + " starter ("
                         + juce::String (res.chordsWritten) + " chords, "
                         + juce::String (res.drumStepsWritten) + " drum hits, "
                         + juce::String (res.bassNotesWritten) + " bass, "
                         + juce::String (res.compNotesWritten) + " comp";
        if (res.melodyNotesWritten > 0)
            msg += ", " + juce::String (res.melodyNotesWritten) + " melody";
        msg += "). Ctrl+Z undoes it.";
        feedbackText = msg;
        studio.setMessage (msg);
        repaint();
    }

    void RhythmStarterView::buildArrangementInSong()
    {
        stopAudition();

        auto& song = studio.project();
        auto before = song;
        const size_t mixerSizeBefore = song.mixer.size();

        st::ArrangementOptions arrOpt;
        arrOpt.form = static_cast<st::ArrangementForm> (std::clamp (formBox.getSelectedId() - 1, 0, st::arrangementFormCount - 1));
        arrOpt.startBeat = 0.0;
        arrOpt.apply = buildApplyOptions();

        const auto res = st::buildArrangement (song, buildSpec(), arrOpt);
        studio.checkpointFrom (std::move (before));
        studio.autoChainNewChannels (mixerSizeBefore);
        studio.setPatternMode (false);
        studio.changed();

        const int totalBars = st::arrangementTotalBars (arrOpt.form);
        juce::String msg = "Built " + juce::String (res.sectionsBuilt) + " sections ("
                         + juce::String (totalBars) + " bars, "
                         + juce::String (res.tracksCreated) + " tracks, "
                         + juce::String (res.clipsPlaced) + " clips, "
                         + juce::String (res.markersAdded) + " markers). Ctrl+Z undoes it.";
        feedbackText = msg;
        studio.setMessage (msg);
        repaint();
    }

    juce::String RhythmStarterView::summaryLine() const
    {
        if (feedbackText.isNotEmpty())
            return feedbackText;
        const auto sep = middot();
        juce::String line = juce::String (pack.bars) + (pack.bars == 1 ? " bar" : " bars")
                          + sep + juce::String (static_cast<int> (std::lround (pack.bpm))) + " BPM"
                          + sep + juce::String::fromUTF8 (model::scale::songKeyName (pack.spec.key).c_str())
                          + sep + juce::String (pack.drums.totalHits()) + " drum hits"
                          + sep + juce::String (static_cast<int> (pack.bassNotes.size())) + " bass"
                          + sep + juce::String (static_cast<int> (pack.compNotes.size())) + " "
                          + juce::String (st::compInstrumentName (pack.spec.compInstrument)).toLowerCase();
        if (pack.spec.includeMelody)
            line += sep + juce::String (static_cast<int> (pack.melodyNotes.size())) + " melody";
        return line;
    }

    void RhythmStarterView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // Top header bar
        auto header = getLocalBounds().removeFromTop (size::panelHeaderHeight + 4);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (header.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));

        // Left control card background
        if (! controlPanelArea.isEmpty())
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (controlPanelArea.toFloat(), size::radius);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (controlPanelArea.toFloat().reduced (0.5f), size::radius, 1.0f);
        }

        // Section labels in left control panel
        if (! selectorLabelArea.isEmpty())
        {
            g.setFont (font (10.0f, Weight::semibold));
            g.setColour (colour::textDim);
            g.drawText ("STYLE & HARMONY", selectorLabelArea, juce::Justification::centredLeft);
        }

        // Knob captions + live percentage values
        if (! knobArea.isEmpty())
        {
            struct KnobCaption { const ui::Knob* knob; const char* name; };
            const std::array<KnobCaption, 6> items { {
                { &energyKnob, "Energy" },
                { &densityKnob, "Density" },
                { &syncopationKnob, "Syncop." },
                { &complexityKnob, "Complex." },
                { &swingKnob, "Swing" },
                { &humanizeKnob, "Humanize" }
            } };

            g.setFont (font (10.0f, Weight::medium));
            for (const auto& item : items)
            {
                const auto kb = item.knob->getBounds();
                if (kb.isEmpty())
                    continue;
                const auto pct = static_cast<int> (std::lround (item.knob->getValue() * 100.0));
                auto labelRect = juce::Rectangle<int> (kb.getX() - 12, kb.getBottom() - 2, kb.getWidth() + 24, 14);
                g.setColour (colour::textDim);
                g.drawText (juce::String (item.name) + " " + juce::String (pct) + "%",
                            labelRect, juce::Justification::centred, false);
            }
        }

        if (! formHeaderArea.isEmpty())
        {
            g.setFont (font (10.0f, Weight::semibold));
            g.setColour (colour::textDim);
            g.drawText ("ARRANGEMENT FORM", formHeaderArea, juce::Justification::centredLeft);
        }

        if (! locksHeaderArea.isEmpty())
        {
            g.setFont (font (10.0f, Weight::semibold));
            g.setColour (colour::textDim);
            g.drawText ("LOCK PARTS (KEEP ON REGENERATE / APPLY)", locksHeaderArea, juce::Justification::centredLeft);
        }

        // Bottom status strip
        if (! statusArea.isEmpty())
        {
            g.setFont (font (type::caption, Weight::regular));
            g.setColour (feedbackText.isNotEmpty() ? colour::accent : colour::textDim);
            g.drawText (summaryLine(), statusArea, juce::Justification::centredLeft, true);
        }
    }

    void RhythmStarterView::resized()
    {
        auto area = getLocalBounds();

        // Top header bar (buttons sit right of MainComponent's dockTabs + maximiseDock)
        auto header = area.removeFromTop (size::panelHeaderHeight + 4);
        const int leftReserved = dockTabsWidthFor (getWidth()) + 40;
        auto actions = header.withTrimmedLeft (std::min (leftReserved, std::max (0, getWidth() - 480))).reduced (6, 3);

        buildArrButton.setBounds (actions.removeFromRight (122));
        actions.removeFromRight (6);
        applyButton.setBounds (actions.removeFromRight (100));
        actions.removeFromRight (6);
        regenerateButton.setBounds (actions.removeFromRight (88));
        actions.removeFromRight (6);
        listenButton.setBounds (actions.removeFromRight (64));
        actions.removeFromRight (8);
        seedNumber.setBounds (actions.removeFromRight (70));

        // Bottom status line
        statusArea = area.removeFromBottom (22).reduced (10, 0);

        auto body = area.reduced (8, 6);
        const int leftW = std::clamp (static_cast<int> (body.getWidth() * 0.25), 296, 344);
        controlPanelArea = body.removeFromLeft (leftW);
        body.removeFromLeft (8);

        if (preview != nullptr)
            preview->setBounds (body);

        // Lay out left control panel
        auto cp = controlPanelArea.reduced (10, 8);
        selectorLabelArea = cp.removeFromTop (14);
        cp.removeFromTop (4);

        const int rowH = 24;
        const int gap = 5;

        // Row 1: Style + BPM
        auto row1 = cp.removeFromTop (rowH);
        bpmNumber.setBounds (row1.removeFromRight (84));
        row1.removeFromRight (6);
        styleBox.setBounds (row1);
        cp.removeFromTop (gap);

        // Row 2: Tonic + Mode + Bars
        auto row2 = cp.removeFromTop (rowH);
        tonicBox.setBounds (row2.removeFromLeft (56));
        row2.removeFromLeft (5);
        barsBox.setBounds (row2.removeFromRight (72));
        row2.removeFromRight (5);
        modeBox.setBounds (row2);
        cp.removeFromTop (gap);

        // Row 3: Comp + Turnaround fill + Melody
        auto row3 = cp.removeFromTop (rowH);
        compBox.setBounds (row3.removeFromLeft (84));
        row3.removeFromLeft (6);
        melodyToggle.setBounds (row3.removeFromRight (66));
        row3.removeFromRight (5);
        fillToggle.setBounds (row3);
        cp.removeFromTop (8);

        // Bottom section of left panel: Per-part locks + Arrangement form
        auto locksRow = cp.removeFromBottom (24);
        cp.removeFromBottom (3);
        locksHeaderArea = cp.removeFromBottom (13);
        cp.removeFromBottom (6);
        auto formRow = cp.removeFromBottom (24);
        cp.removeFromBottom (2);
        formHeaderArea = cp.removeFromBottom (13);
        cp.removeFromBottom (4);
        formBox.setBounds (formRow);

        const int lockGap = 4;
        const int lockW = (locksRow.getWidth() - lockGap * 4) / 5;
        ui::PillToggle* lockButtons[] { &lockChords, &lockDrums, &lockBass, &lockComp, &lockMelody };
        for (int i = 0; i < 5; ++i)
        {
            lockButtons[i]->setBounds (locksRow.removeFromLeft (i == 4 ? locksRow.getWidth() : lockW));
            if (i < 4)
                locksRow.removeFromLeft (lockGap);
        }

        // Middle section of left panel: 2x3 rotary knobs grid
        knobArea = cp;
        const int cellW = knobArea.getWidth() / 3;
        const int cellH = knobArea.getHeight() / 2;
        const int knobSize = std::clamp (std::min (cellW - 14, cellH - 18), 30, 52);

        ui::Knob* knobs[] { &energyKnob, &densityKnob, &syncopationKnob,
                            &complexityKnob, &swingKnob, &humanizeKnob };
        for (int idx = 0; idx < 6; ++idx)
        {
            const int col = idx % 3;
            const int row = idx / 3;
            auto cell = juce::Rectangle<int> (knobArea.getX() + col * cellW,
                                              knobArea.getY() + row * cellH,
                                              cellW, cellH);
            const int kx = cell.getCentreX() - knobSize / 2;
            const int ky = cell.getY() + std::max (0, (cellH - 14 - knobSize) / 2);
            knobs[idx]->setBounds (kx, ky, knobSize, knobSize);
        }
    }
}
