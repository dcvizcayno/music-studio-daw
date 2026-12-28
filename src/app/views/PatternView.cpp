#include "PatternView.h"
#include "InstrumentBrand.h"
#include "PatternActions.h"
#include "InstrumentPicker.h"
#include "GrooveView.h"
#include "../ui/InstrumentIcons.h"
#include "SynthEditor.h"
#include "../ArticulationMapFile.h"

#include <ms/model/DrumStyles.h>
#include <ms/model/Groove.h>
#include <ms/model/LyricAlign.h>
#include <ms/model/Rack.h>
#include <ms/model/Routing.h>

#include <ms/core/Paths.h>
#include <ms/dsp/PluckedString.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/GeneralMidi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int rowHeight = size::rackRowHeight;
        constexpr int nameWidth = 132;
        constexpr int pianoButtonWidth = 24;   ///< the row's Piano Roll button (ADR-0204)
        constexpr int controlsWidth = 4 + 24 + nameWidth + pianoButtonWidth + 2 * 30 + 34 + 12;
        constexpr int patternListWidth = 184;
        constexpr int patternRowHeight = 30;
        constexpr int stepWidth = 24;
        constexpr int stepGap = 3;
        constexpr int groupGap = 6;

        juce::Path iconFor (model::InstrumentKind k)
        {
            if (k == model::InstrumentKind::plugin) return icons::plug();
            if (k == model::InstrumentKind::synth) return icons::keys();
            if (k == model::InstrumentKind::mrInstrument) return icons::keys();
            if (k == model::InstrumentKind::plucked) return icons::wave();
            if (k == model::InstrumentKind::sampler) return icons::wave();
            return icons::drum();
        }

        /** A step's x: steps sit in groups of a beat of the pattern's meter (ADR-0075). */
        int stepX (int step, int group) { return step * (stepWidth + stepGap) + (step / std::max (1, group)) * groupGap; }

        /** Right edge of the last step: where the pattern-length handle sits (ADR-0065). */
        int stepsEndX (int steps, int group) { return controlsWidth + stepX (std::max (1, steps) - 1, group) + stepWidth; }
        constexpr int lengthHandleWidth = 12;
        constexpr int maxDragSteps = 512;   // FL's pattern length range is 1 to 512 steps

        bool anySolo (const model::Project& song)
        {
            return std::any_of (song.instruments.begin(), song.instruments.end(), [] (const model::Instrument& i) { return i.solo; });
        }
    }

    // =================================================================================
    class PatternView::Row final : public juce::Component
    {
    public:
        Row (PatternView& o, model::Id id) : owner (o), instrumentId (id)
        {
            muteButton.setTooltip ("Mute. Right-click or Ctrl-click: solo");
            muteButton.onClick = [this] { edit ([] (model::Instrument& i) { i.muted = ! i.muted; }); };   // keyboard
            muteButton.setInterceptsMouseClicks (false, false);   // the row handles clicks: mute or solo
            addAndMakeVisible (muteButton);

            volume.setTooltip ("Volume (double-click resets)");
            pan.setTooltip ("Pan (double-click centres)");
            for (auto* k : { &volume, &pan })
            {
                addAndMakeVisible (*k);
                k->onDragStart = [this] { owner.studio.checkpoint(); };
            }
            // Always-visible Piano Roll button (ADR-0204): opens this pattern's notes for this row, even when empty.
            pianoButton.setLabel ({});
            pianoButton.setFlat (true);
            pianoButton.onClick = [this]
            {
                // Guard against a stale row: act only when this instrument still shows in the selected pattern.
                const auto visible = model::patterns::visibleInstruments (owner.studio.project(), owner.studio.selectedPattern());
                if (std::find (visible.begin(), visible.end(), instrumentId) == visible.end())
                    return;
                owner.selectOnly (instrumentId);
                if (owner.onOpenPianoRoll)
                    owner.onOpenPianoRoll (instrumentId);
            };
            addAndMakeVisible (pianoButton);
            volume.onValueChange = [this] { liveEdit ([this] (model::Instrument& i) { i.volume = static_cast<float> (volume.getValue()); }); };
            pan.onValueChange = [this] { liveEdit ([this] (model::Instrument& i) { i.pan = static_cast<float> (pan.getValue()); }); };
            refresh();
        }

        void refresh()
        {
            const auto* inst = owner.studio.project().findInstrument (instrumentId);
            if (inst == nullptr)
                return;
            muteButton.setToggleState (! inst->muted, juce::dontSendNotification);
            {
                const auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
                const auto where = pattern != nullptr ? juce::String::fromUTF8 (pattern->name.c_str()) : juce::String ("this pattern");
                pianoButton.setTitle ("Piano Roll: " + juce::String::fromUTF8 (inst->name.c_str()));
                pianoButton.setTooltip ("Open " + juce::String::fromUTF8 (inst->name.c_str()) + " in the Piano Roll for " + where);
            }
            volume.setValue (inst->volume, juce::dontSendNotification);
            pan.setValue (inst->pan, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto& song = owner.studio.project();
            const auto* inst = song.findInstrument (instrumentId);
            const auto* pattern = song.findPattern (owner.studio.selectedPattern());
            if (inst == nullptr)
                return;

            const bool selected = owner.studio.selectedInstrument() == instrumentId || owner.isChosen (instrumentId);
            const bool silencedBySolo = ! inst->solo && anySolo (song);
            const auto c = contentColour (inst->colour);
            auto r = getLocalBounds();

            g.setColour (selected ? colour::control.withAlpha (0.55f) : colour::panel);
            g.fillRect (r);
            g.setColour (colour::hairline);
            g.fillRect (r.removeFromBottom (1));

            g.setColour (c);
            g.fillRect (r.removeFromLeft (4));

            // Name button
            auto nameArea = nameBounds().toFloat();
            g.setColour (selected ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (nameArea, size::radiusSmall);
            g.setColour (selected ? c.withAlpha (0.8f) : colour::hairline.brighter (0.1f));
            g.drawRoundedRectangle (nameArea.reduced (0.5f), size::radiusSmall, 1.0f);
            auto content = nameArea.reduced (6.0f, 0.0f);
            {
                // The owner's instrument icon (ADR-0097) when the name or sound matches one, else the kind icon.
                const auto box = content.removeFromLeft (14.0f).withSizeKeepingCentre (14.0f, 14.0f);
                if (! ui::drawInstrumentIcon (g, model::icons::forInstrument (*inst, song.roleRules), box.expanded (1.0f)))
                    drawIcon (g, iconFor (inst->kind), box, c);
            }
            content.removeFromLeft (6.0f);
            g.setColour (inst->muted || silencedBySolo ? colour::textFaint : colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (juce::String::fromUTF8 (inst->name.c_str()), content, juce::Justification::centredLeft, true);

            // Mixer channel
            auto chArea = juce::Rectangle<int> (volume.getRight() + 30 + 4, 0, 30, getHeight() - 1).reduced (0, 9);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (chArea.toFloat(), 3.0f);
            g.setColour (colour::textDim);
            g.setFont (monoFont (type::caption));
            g.drawText (inst->mixerChannel > 0 ? juce::String (inst->mixerChannel) : "M", chArea, juce::Justification::centred);

            if (pattern == nullptr)
                return;

            // Pattern length handle: drag to change the length (ADR-0065)
            {
                const auto x = stepsEndX (pattern->lengthSteps, owner.groupSteps) + (lengthHandleWidth - 2) / 2;
                g.setColour (lengthDrag ? colour::accent : colour::hairline.brighter (0.25f));
                g.fillRoundedRectangle (juce::Rectangle<float> (static_cast<float> (x), 8.0f, 2.0f, static_cast<float> (getHeight() - 17)), 1.0f);
            }

            // Steps or note preview
            auto stepsArea = getLocalBounds().withTrimmedLeft (controlsWidth).withTrimmedBottom (1).reduced (0, 6);
            const auto notesIt = pattern->notes.find (instrumentId);
            const bool hasNotes = notesIt != pattern->notes.end() && ! notesIt->second.empty();

            if (hasNotes)
            {
                const auto width = stepX (pattern->lengthSteps, owner.groupSteps) - groupGap;
                auto preview = stepsArea.withWidth (width).toFloat();
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (preview, size::radiusSmall);
                g.setColour (c.withAlpha (0.35f));
                g.drawRoundedRectangle (preview.reduced (0.5f), size::radiusSmall, 1.0f);

                int lo = 127, hi = 0;
                for (const auto& n : notesIt->second)
                {
                    lo = std::min (lo, n.key);
                    hi = std::max (hi, n.key);
                }
                const auto range = std::max (8, hi - lo + 1);
                const auto inner = preview.reduced (3.0f);
                const auto rowH = inner.getHeight() / static_cast<float> (range);
                const auto pxPerBeat = inner.getWidth() / static_cast<float> (pattern->lengthBeats());
                g.setColour (c.brighter (0.3f));
                for (const auto& n : notesIt->second)
                {
                    const auto x = inner.getX() + static_cast<float> (n.startBeat) * pxPerBeat;
                    const auto y = inner.getBottom() - (static_cast<float> (n.key - lo) + 1.0f + static_cast<float> (range - (hi - lo + 1)) * 0.5f) * rowH;
                    g.fillRoundedRectangle (x, y, std::max (2.0f, static_cast<float> (n.lengthBeats) * pxPerBeat - 1.0f), std::max (2.0f, rowH - 0.5f), 1.0f);
                }

                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("Piano roll", preview.reduced (6.0f, 0.0f), juce::Justification::topRight);
                return;
            }

            const auto laneIt = pattern->steps.find (instrumentId);
            for (int s = 0; s < pattern->lengthSteps; ++s)
            {
                const auto box = juce::Rectangle<int> (stepsArea.getX() + stepX (s, owner.groupSteps), stepsArea.getY(), stepWidth, stepsArea.getHeight()).toFloat();
                const bool darkGroup = (s / std::max (1, owner.groupSteps)) % 2 == 1;
                const auto velocity = laneIt != pattern->steps.end() && static_cast<size_t> (s) < laneIt->second.size()
                                          ? laneIt->second[static_cast<size_t> (s)] : 0;

                g.setColour (darkGroup ? colour::control.interpolatedWith (colour::accent, 0.10f) : colour::control);
                g.fillRoundedRectangle (box, 3.0f);

                if (velocity > 0)
                {
                    const auto amount = 0.45f + 0.55f * (static_cast<float> (velocity) / 127.0f);
                    g.setColour (c.withAlpha (amount));
                    g.fillRoundedRectangle (box, 3.0f);
                    // Velocity bar along the bottom
                    g.setColour (juce::Colours::white.withAlpha (0.55f));
                    g.fillRoundedRectangle (box.reduced (4.0f, 0.0f).removeFromBottom (3.0f).withTrimmedBottom (2.0f)
                                                .withWidth ((box.getWidth() - 8.0f) * static_cast<float> (velocity) / 127.0f), 1.0f);
                }

                if (s == owner.currentStep)
                {
                    g.setColour (colour::playhead);
                    g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.5f);
                }
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            const auto* inst = owner.studio.project().findInstrument (instrumentId);
            if (inst == nullptr || ! inst->solo)
                return;
            g.setColour (colour::solo);
            g.drawRoundedRectangle (muteButton.getBounds().toFloat().expanded (3.0f), 5.0f, 1.5f);
        }

        void resized() override
        {
            auto r = getLocalBounds().withTrimmedLeft (4).withTrimmedBottom (1);
            muteButton.setBounds (r.removeFromLeft (24).withSizeKeepingCentre (14, 14));
            r.removeFromLeft (nameWidth + 4);
            pianoButton.setBounds (r.removeFromLeft (pianoButtonWidth).withSizeKeepingCentre (pianoButtonWidth - 2, pianoButtonWidth - 2));
            volume.setBounds (r.removeFromLeft (30).reduced (2, 4));
            pan.setBounds (r.removeFromLeft (30).reduced (2, 4));
        }

        juce::Rectangle<int> nameBounds() const { return { 28, 6, nameWidth, getHeight() - 13 }; }

        int stepAt (juce::Point<int> p) const
        {
            const auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (pattern == nullptr)
                return -1;
            const auto x = p.x - controlsWidth;
            for (int s = 0; s < pattern->lengthSteps; ++s)
                if (x >= stepX (s, owner.groupSteps) && x < stepX (s, owner.groupSteps) + stepWidth + stepGap)
                    return s;
            return -1;
        }

        bool hasNotesInPattern() const
        {
            const auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (pattern == nullptr)
                return false;
            const auto it = pattern->notes.find (instrumentId);
            return it != pattern->notes.end() && ! it->second.empty();
        }

        bool onLengthHandle (juce::Point<int> p) const
        {
            const auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (pattern == nullptr)
                return false;
            const auto x = stepsEndX (pattern->lengthSteps, owner.groupSteps);
            return p.x >= x && p.x < x + lengthHandleWidth;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (onLengthHandle (e.getPosition()) ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto& song = owner.studio.project();

            // Mute pill: click mutes; right-click or Ctrl-click solos (FL's Channel rack).
            if (muteButton.getBounds().expanded (4).contains (e.getPosition()))
            {
                if (e.mods.isPopupMenu() || e.mods.isCommandDown())
                    owner.toggleSolo (instrumentId);
                else
                    edit ([] (model::Instrument& i) { i.muted = ! i.muted; });
                return;
            }

            if (nameBounds().contains (e.getPosition()))
            {
                if (e.mods.isPopupMenu())
                {
                    if (! owner.isChosen (instrumentId))
                        owner.selectOnly (instrumentId);
                    showMenu();
                    return;
                }
                if (e.mods.isShiftDown())   // add to or take out of the selection
                {
                    owner.toggleChosen (instrumentId);
                    return;
                }
                if (! e.mods.isCommandDown())   // Ctrl-click only listens (FL's preview click)
                    owner.selectOnly (instrumentId);
                previewKey = 60;
                owner.studio.player().previewNote (instrumentId, previewKey, 0.85f, true);
                return;
            }

            if (e.x < controlsWidth)
            {
                owner.selectOnly (instrumentId);
                return;
            }

            if (onLengthHandle (e.getPosition()))
            {
                if (const auto* pattern = song.findPattern (owner.studio.selectedPattern()))
                {
                    owner.studio.checkpoint();
                    lengthDrag = true;
                    lengthDragMax = std::max (maxDragSteps, pattern->lengthSteps);
                    repaint();
                }
                return;
            }

            owner.selectOnly (instrumentId);
            owner.selectPlayingTrack();   // a click on a channel's steps selects the track that plays them (ADR-0087)

            if (hasNotesInPattern())
            {
                if (owner.onOpenPianoRoll)
                    owner.onOpenPianoRoll (instrumentId);
                return;
            }

            const auto step = stepAt (e.getPosition());
            auto* pattern = song.findPattern (owner.studio.selectedPattern());
            if (step < 0 || pattern == nullptr)
                return;

            owner.studio.checkpoint();
            auto& lane = pattern->steps[instrumentId];
            lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
            const bool turnOn = ! e.mods.isPopupMenu() && lane[static_cast<size_t> (step)] == 0;
            paintValue = turnOn ? static_cast<std::uint8_t> (100) : static_cast<std::uint8_t> (0);
            lane[static_cast<size_t> (step)] = paintValue;
            lastPaintedStep = step;
            painting = true;
            owner.studio.changed();
            if (turnOn)
            {
                owner.studio.player().previewNote (instrumentId, 60, 0.8f, true);
                owner.studio.player().previewNote (instrumentId, 60, 0.0f, false);
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (lengthDrag)
            {
                auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
                if (pattern == nullptr)
                    return;
                // The step count whose end is nearest the pointer.
                int steps = 1;
                for (int n = 1; n <= lengthDragMax; ++n)
                    if (stepsEndX (n, owner.groupSteps) <= e.x)
                        steps = n;
                    else
                        break;
                if (steps != pattern->lengthSteps)
                {
                    pattern->lengthSteps = steps;
                    for (auto& [inst, lane] : pattern->steps)
                        lane.resize (static_cast<size_t> (steps), 0);
                    owner.studio.changed();
                    owner.studio.setMessage ("Pattern length: " + juce::String (steps) + (steps == 1 ? " step" : " steps"));
                }
                return;
            }
            if (! painting)
                return;
            const auto step = stepAt (e.getPosition());
            auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (step < 0 || step == lastPaintedStep || pattern == nullptr)
                return;
            auto& lane = pattern->steps[instrumentId];
            lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
            lane[static_cast<size_t> (step)] = paintValue;
            lastPaintedStep = step;
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            painting = false;
            if (lengthDrag)
            {
                lengthDrag = false;
                repaint();
            }
            if (previewKey >= 0)
            {
                owner.studio.player().previewNote (instrumentId, previewKey, 0.0f, false);
                previewKey = -1;
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! nameBounds().contains (e.getPosition()))
                return;
            const auto* inst = owner.studio.project().findInstrument (instrumentId);
            if (inst != nullptr && inst->drummer && owner.onOpenDrummer)
                owner.onOpenDrummer (instrumentId);   // its pads; the menu still has the piano roll
            else if (owner.onOpenPianoRoll)
                owner.onOpenPianoRoll (instrumentId);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto step = stepAt (e.getPosition());
            auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (step < 0 || pattern == nullptr)
            {
                Component::mouseWheelMove (e, w);
                return;
            }
            auto& lane = pattern->steps[instrumentId];
            lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
            auto& v = lane[static_cast<size_t> (step)];
            if (v == 0)
                return;
            owner.studio.checkpoint();
            v = static_cast<std::uint8_t> (juce::jlimit (1, 127, static_cast<int> (v) + (w.deltaY > 0 ? 8 : -8)));
            owner.studio.changed();
        }

    private:
        template <typename Fn>
        void edit (Fn&& fn)
        {
            if (auto* inst = owner.studio.project().findInstrument (instrumentId))
            {
                owner.studio.checkpoint();
                fn (*inst);
                owner.studio.changed();
            }
        }

        template <typename Fn>
        void liveEdit (Fn&& fn)
        {
            if (auto* inst = owner.studio.project().findInstrument (instrumentId))
            {
                fn (*inst);
                owner.studio.changed();
            }
        }

        static constexpr int synthPresetItem = 10, maxSynthPresetItems = 20, synthEditItem = 32, drumStyleItem = 950,
                             articulationLoadItem = 33, articulationRemoveItem = 34,
                             pluckedEditItem = 35, pluckedPresetItem = 850,
                             mrEditItem = 36, mrPresetItem = 860, drummerEditItem = 37;

        void showMenu()
        {
            auto& song = owner.studio.project();
            const auto* inst = song.findInstrument (instrumentId);
            if (inst == nullptr)
                return;

            juce::PopupMenu m;
            m.addItem (1, "Rename...");
            if (inst->kind == model::InstrumentKind::synth)
            {
                juce::PopupMenu sounds;
                const auto all = model::synth::presets();
                for (size_t n = 0; n < all.size() && n < maxSynthPresetItems; ++n)
                {
                    if (n == 4)
                        sounds.addSeparator();   // the four original sounds, then the starting points
                    sounds.addItem (synthPresetItem + static_cast<int> (n), all[n].name, true,
                                    inst->preset == all[n].id && ! inst->synth.has_value());
                }
                m.addSubMenu (juce::String (instrumentBrand::poly) + " presets", sounds);
                m.addItem (synthEditItem, juce::String ("Edit ") + instrumentBrand::poly + (inst->synth.has_value() ? " (changed)..." : "..."));
            }
            if (inst->kind == model::InstrumentKind::plucked)
            {
                juce::PopupMenu plMenu;
                const auto& plPresets = dsp::plucked::presets();
                for (size_t n = 0; n < plPresets.size(); ++n)
                    plMenu.addItem (pluckedPresetItem + static_cast<int> (n), plPresets[n].name, true, inst->preset == plPresets[n].id);
                m.addSubMenu (juce::String (instrumentBrand::pluck) + " presets", plMenu);
                m.addItem (pluckedEditItem, juce::String ("Edit ") + instrumentBrand::pluck + "...");
            }
            if (inst->kind == model::InstrumentKind::mrInstrument)
            {
                const auto famId = inst->mrInstrument ? inst->mrInstrument->familyId : inst->preset;
                const auto* def = model::instruments::findLeadByFamily (famId);
                const auto presets = model::instruments::presetsForFamily (famId);
                if (! presets.empty())
                {
                    juce::PopupMenu mrMenu;
                    for (size_t n = 0; n < presets.size() && n < 16; ++n)
                        mrMenu.addItem (mrPresetItem + static_cast<int> (n),
                                        juce::String::fromUTF8 (presets[n].name.c_str()), true,
                                        inst->mrInstrument && inst->mrInstrument->patchId == presets[n].patchId);
                    m.addSubMenu (juce::String (def != nullptr ? def->displayName : instrumentBrand::collection) + " presets", mrMenu);
                }
                m.addItem (mrEditItem, juce::String ("Edit ") + (def != nullptr ? def->displayName : instrumentBrand::collection) + "...");
            }
            if (inst->kind == model::InstrumentKind::drummer)
                m.addItem (drummerEditItem, juce::String ("Open ") + instrumentBrand::drummer + "...");
            if (model::drums::hasStyles (inst->kind))
            {
                // Kick and snare styles (ADR-0095).
                juce::PopupMenu styles;
                const auto& all = model::drums::stylesFor (inst->kind);
                const auto* current = model::drums::findStyle (inst->kind, inst->preset);
                for (size_t n = 0; n < all.size(); ++n)
                    styles.addItem (drumStyleItem + static_cast<int> (n), all[n].name, true,
                                    current == &all[n] || (current == nullptr && n == 0));
                m.addSubMenu (juce::String (instrumentBrand::drums) + " styles", styles);
            }
            if (inst->kind == model::InstrumentKind::soundfont)
            {
                juce::PopupMenu sounds;
                addGeneralMidiItems (sounds, 1000, inst->bank, inst->program);
                sounds.addSeparator();
                sounds.addItem (30, "SoundFont file...");
                sounds.addItem (31, "Use the built-in General MIDI set", ! inst->soundFont.empty());
                m.addSubMenu (juce::String (instrumentBrand::bank) + " sounds", sounds);
            }
            if (inst->kind == model::InstrumentKind::plugin)
                m.addItem (2, "Show plugin window", owner.studio.player().instrumentPlugin (instrumentId) != nullptr);
            if (inst->kind == model::InstrumentKind::soundfont || inst->kind == model::InstrumentKind::plugin)
                m.addItem (40, "Follow program changes in patterns", true, inst->followProgramChanges);
            if (inst->kind == model::InstrumentKind::plugin)
            {
                juce::PopupMenu channels;
                for (int ch = 1; ch <= 16; ++ch)
                    channels.addItem (60 + ch, "Channel " + juce::String (ch), true, inst->midiChannel == ch);
                m.addSubMenu ("MIDI channel to the plugin", channels);
                // Articulation maps (ADR-0106): how the plugin's library switches playing techniques.
                juce::PopupMenu articulations;
                articulations.addItem (articulationLoadItem, inst->articulationMap ? "Replace map file..." : "Load map file...");
                articulations.addItem (articulationRemoveItem, "Remove map", inst->articulationMap.has_value());
                m.addSubMenu (inst->articulationMap ? "Articulation map: " + juce::String::fromUTF8 (inst->articulationMap->name.c_str())
                                                    : juce::String ("Articulation map"), articulations);
            }
            if (inst->kind == model::InstrumentKind::sampler)
                m.addSubMenu (instrumentBrand::sampler, samplerMenu (*inst));
            m.addItem (3, "Open piano roll");
            if (! model::isDrum (inst->kind) && ! model::isKit (*inst))
                m.addItem (5, "Split into left and right hands");

            juce::PopupMenu route;
            route.addItem (100, "Master", true, inst->mixerChannel == 0);
            for (size_t c = 1; c < song.mixer.size(); ++c)
                route.addItem (100 + static_cast<int> (c), "Ch " + juce::String (static_cast<int> (c)) + "  "
                               + juce::String::fromUTF8 (song.mixer[c].name.c_str()), true, inst->mixerChannel == static_cast<int> (c));
            m.addSubMenu ("Mixer channel", route);
            juce::PopupMenu swingMix;   // FL's channel swing (ADR-0075)
            for (int i = 0; i <= 4; ++i)
                swingMix.addItem (900 + i, juce::String (i * 25) + "%" + (i == 4 ? " (all of the main swing)" : i == 0 ? " (straight)" : ""),
                                  true, std::abs (inst->swingMix - static_cast<float> (i) * 0.25f) < 0.01f);
            m.addSubMenu ("Swing mix (" + juce::String (juce::roundToInt (inst->swingMix * 100.0f)) + "%)", swingMix);

            // Rack edits (ADR-0065). They act on every Shift-click-selected instrument.
            const auto layout = owner.studio.keyLayout();
            const auto chosen = owner.chosenInstruments();
            const auto many = chosen.size() > 1 ? juce::String (" (") + juce::String (static_cast<int> (chosen.size())) + ")" : juce::String();
            auto label = [layout] (const juce::String& text, keys::Action a) { return keys::withKey (text, layout, keys::Scope::rack, a); };
            m.addSeparator();
            m.addItem (19, "Create Playable Instrument / Mapping Editor...");
            m.addItem (803, "Solo", true, inst->solo);
            const auto source = owner.studio.selectedPattern();
            juce::PopupMenu destinations;
            for (const auto& p : owner.studio.project().patterns)
            {
                if (p.id == source) continue;
                destinations.addItem (juce::String::fromUTF8 (p.name.c_str()),
                    [safe = juce::Component::SafePointer<PatternView> (&owner), source, target = p.id, chosen]
                    {
                        if (safe == nullptr || safe->studio.isRecording()) return;
                        auto& studio = safe->studio;
                        auto before = studio.project();
                        const auto error = model::patterns::moveRows (studio.project(), source, target, chosen);
                        if (! error.empty()) { studio.setMessage (juce::String (error)); return; }
                        studio.checkpointFrom (std::move (before));
                        studio.selectPattern (target);
                        studio.changed();
                        studio.setMessage ("Moved to pattern. Undo to restore.");
                    });
            }
            m.addSubMenu ("Move to pattern" + many, destinations, destinations.getNumItems() > 0);
            m.addItem (800, label ("Clone" + many, keys::Action::cloneChannels));
            m.addItem (801, label ("Move up" + many, keys::Action::moveChannelUp));
            m.addItem (802, label ("Move down" + many, keys::Action::moveChannelDown));
            m.addItem (804, label ("Route to free mixer channels" + many, keys::Action::routeToFreeMixerTracks));
            juce::PopupMenu colours;
            static const char* colourNames[] { "Violet", "Cyan", "Mint", "Amber", "Coral", "Orchid", "Sky", "Lime", "Tangerine", "Slate" };
            for (int c = 0; c < 10; ++c)
                colours.addItem (830 + c, colourNames[c], true, inst->colour == model::paletteColour (c));
            m.addSubMenu ("Colour" + many, colours);
            juce::PopupMenu sortBy;
            sortBy.addItem (810, "By name");
            sortBy.addItem (811, "By colour");
            sortBy.addItem (812, "By type");
            m.addSubMenu ("Sort the rack", sortBy);
            if (! hasNotesInPattern())
            {
                juce::PopupMenu fill;
                fill.addItem (820, "Fill each 2 steps");
                fill.addItem (821, "Fill each 4 steps");
                fill.addItem (822, "Fill each 8 steps");
                fill.addSeparator();
                fill.addItem (825, label ("Rotate left", keys::Action::rotateLeft));
                fill.addItem (826, label ("Rotate right", keys::Action::rotateRight));
                m.addSubMenu ("Steps", fill);
            }
            else
            {
                juce::PopupMenu rotate;
                rotate.addItem (825, label ("Rotate notes left", keys::Action::rotateLeft));
                rotate.addItem (826, label ("Rotate notes right", keys::Action::rotateRight));
                m.addSubMenu ("Notes", rotate);
            }
            m.addSeparator();
            m.addItem (4, "Delete instrument");

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, guard = juce::Component::SafePointer<Row> (this)] (int r)
            {
                if (! guard || r == 0) return;
                auto& s = owner.studio.project();
                auto* i = s.findInstrument (instrumentId);
                if (i == nullptr || r == 0)
                    return;
                if (r == 5)
                {
                    owner.studio.splitIntoHands (instrumentId);
                    return;
                }
                if (handleSamplerChoice (r) || handleRackChoice (r))
                    return;
                if (r >= 900 && r <= 904)
                {
                    edit ([mix = static_cast<float> (r - 900) * 0.25f] (model::Instrument& target) { target.swingMix = mix; });
                    return;
                }
                if (r == 1)
                {
                    auto* w = new juce::AlertWindow ("Rename instrument", {}, juce::MessageBoxIconType::NoIcon);
                    w->addTextEditor ("name", juce::String::fromUTF8 (i->name.c_str()));
                    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
                    {
                        if (result == 1)
                            edit ([text = w->getTextEditorContents ("name").toStdString()] (model::Instrument& target) { target.name = text; });
                    }), true);
                }
                else if (const auto gm = generalMidiChoice (r, 1000))
                {
                    // Keep a name the user typed; follow the sound when it still names the old one.
                    const bool autoName = i->name == model::gm::soundName (i->bank, i->program);
                    edit ([gm, autoName] (model::Instrument& target)
                    {
                        target.bank = gm->first;
                        target.program = gm->second;
                        if (autoName)
                            target.name = model::gm::soundName (target.bank, target.program);
                    });
                }
                else if (r == 30)
                {
                    auto chooser = std::make_shared<juce::FileChooser> ("Choose a SoundFont", juce::File(), "*.sf2");
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                          [safe = juce::Component::SafePointer<Row> (this), chooser] (const juce::FileChooser& fc)
                                          {
                                              const auto file = fc.getResult();
                                              if (safe == nullptr || file == juce::File())
                                                  return;
                                              auto& row = *safe;
                                              if (std::string error; ! engine::soundFontAvailable (file.getFullPathName().toStdString(), error))
                                              {
                                                  row.owner.studio.setMessage ("Cannot use " + file.getFileName() + ": " + juce::String (error));
                                                  return;
                                              }
                                              row.edit ([path = file.getFullPathName().toStdString()] (model::Instrument& target) { target.soundFont = path; });
                                          });
                }
                else if (r == 31)
                    edit ([] (model::Instrument& target) { target.soundFont.clear(); });
                else if (r == articulationLoadItem)
                {
                    auto chooser = std::make_shared<juce::FileChooser> ("Choose an articulation map", juce::File(), "*.json");
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                          [safe = juce::Component::SafePointer<Row> (this), chooser] (const juce::FileChooser& fc)
                                          {
                                              const auto file = fc.getResult();
                                              if (safe == nullptr || file == juce::File())
                                                  return;
                                              auto& row = *safe;
                                              juce::StringArray problems;
                                              auto map = app::articulationMaps::parse (file.loadFileAsString(), problems);
                                              if (! map)
                                              {
                                                  row.owner.studio.setMessage ("Cannot use " + file.getFileName() + ": " + problems.joinIntoString (" "));
                                                  return;
                                              }
                                              if (map->name.empty())
                                                  map->name = file.getFileNameWithoutExtension().toStdString();
                                              auto& song = row.owner.studio.project();
                                              row.edit ([&map, &song] (model::Instrument& target)
                                              {
                                                  app::articulationMaps::learnFallbacks (*map, song.articulationFallbacks);
                                                  target.articulationMap = std::move (*map);
                                              });
                                              row.owner.studio.setMessage (problems.isEmpty()
                                                  ? "Articulation map loaded: " + file.getFileName()
                                                  : "Articulation map loaded; " + juce::String (problems.size()) + " step(s) left out: " + problems[0]);
                                          });
                }
                else if (r == articulationRemoveItem)
                    edit ([] (model::Instrument& target) { target.articulationMap.reset(); });
                else if (r >= synthPresetItem && r < synthPresetItem + maxSynthPresetItems)
                {
                    const auto all = model::synth::presets();
                    const auto n = static_cast<size_t> (r - synthPresetItem);
                    if (n < all.size())
                        edit ([p = std::string (all[n].id)] (model::Instrument& target)
                        {
                            target.preset = p;
                            target.synth.reset();   // a preset choice starts from the preset as it ships
                        });
                }
                else if (r >= drumStyleItem && r < drumStyleItem + 16)
                {
                    const auto& all = model::drums::stylesFor (i->kind);
                    const auto n = static_cast<size_t> (r - drumStyleItem);
                    if (n < all.size())
                        edit ([p = std::string (all[n].id)] (model::Instrument& target) { target.preset = p; });
                }
                else if (r == synthEditItem)
                    SynthEditor::open (owner.studio, instrumentId, *this);
                else if (r == 40)
                {
                    const bool follow = ! i->followProgramChanges;
                    edit ([follow] (model::Instrument& target) { target.followProgramChanges = follow; });
                    owner.studio.setMessage (follow ? "Following program changes in patterns" : "Program changes ignored: the chosen sound stays");
                }
                else if (r > 60 && r <= 76)
                    edit ([ch = r - 60] (model::Instrument& target) { target.midiChannel = ch; });
                else if (r == 2)
                    showPluginEditor (owner.studio.player().instrumentPlugin (instrumentId), juce::String::fromUTF8 (i->name.c_str()), &owner.studio,
                                      juce::String::fromUTF8 (i->pluginPath.c_str()));
                else if (r == 3 && owner.onOpenPianoRoll)
                    owner.onOpenPianoRoll (instrumentId);
                else if (r == 19 && owner.onOpenPlayableInstrument)
                    owner.onOpenPlayableInstrument (instrumentId);
                else if (r == pluckedEditItem && owner.onOpenPluckedEditor)
                    owner.onOpenPluckedEditor (instrumentId);
                else if (r == drummerEditItem && owner.onOpenDrummer)
                    owner.onOpenDrummer (instrumentId);
                else if (r == mrEditItem && owner.onOpenMrInstrumentEditor)
                    owner.onOpenMrInstrumentEditor (instrumentId);
                else if (r >= mrPresetItem && r < mrPresetItem + 16)
                {
                    const auto famId = i->mrInstrument ? i->mrInstrument->familyId : i->preset;
                    const auto presets = model::instruments::presetsForFamily (famId);
                    const auto n = static_cast<size_t> (r - mrPresetItem);
                    if (n < presets.size())
                        edit ([pr = presets[n], famId] (model::Instrument& target)
                        {
                            if (! target.mrInstrument)
                                target.mrInstrument = model::instruments::defaultStateForFamily (famId);
                            model::instruments::applyPresetRespectingLocks (*target.mrInstrument, pr);
                        });
                }
                else if (r >= pluckedPresetItem && r < pluckedPresetItem + static_cast<int> (dsp::plucked::presets().size()))
                {
                    const auto& pr = dsp::plucked::presets()[static_cast<size_t> (r - pluckedPresetItem)];
                    edit ([pr] (model::Instrument& target)
                    {
                        target.preset = pr.id;
                        target.plucked = { pr.params.excitationPosition, pr.params.damping, pr.params.velocityResponse,
                                           pr.params.tuningCents, pr.params.release, pr.params.bodyResonance };
                    });
                }
                else if (r == 4)
                {
                    owner.studio.checkpoint();
                    if (model::routing::removeInstrument (s, instrumentId))   // its channel too when nothing else uses it
                        owner.studio.changed();
                }
                else if (r >= 100)
                    edit ([r] (model::Instrument& target) { target.mixerChannel = r - 100; });
            });
        }

        juce::PopupMenu samplerMenu (const model::Instrument& inst) const
        {
            const auto& sm = inst.sampler;
            juce::PopupMenu m;
            m.addItem (300, "Choose sample...");
            if (! sm.file.empty())
                m.addItem (305, "Show the file name: " + juce::File (juce::String::fromUTF8 (sm.file.c_str())).getFileName(), false);
            m.addSeparator();
            juce::PopupMenu root;
            for (int key = 36; key <= 84; ++key)
                root.addItem (400 + key, juce::MidiMessage::getMidiNoteName (key, true, true, 4), true, sm.rootKey == key);
            m.addSubMenu ("Root key", root);
            juce::PopupMenu pitch;
            for (int st = 12; st >= -12; --st)
                pitch.addItem (600 + st + 24, st == 0 ? juce::String ("No transpose") : (st > 0 ? "+" : "") + juce::String (st) + " semitones",
                               true, std::abs (sm.pitch - static_cast<float> (st)) < 0.01f);
            m.addSubMenu ("Transpose", pitch);
            juce::PopupMenu attack;
            const float attacks[] { 0.0f, 0.005f, 0.02f, 0.1f, 0.5f };
            for (int i = 0; i < 5; ++i)
                attack.addItem (710 + i, attacks[i] == 0.0f ? juce::String ("Instant") : juce::String (juce::roundToInt (attacks[i] * 1000.0f)) + " ms",
                                true, std::abs (sm.attack - attacks[i]) < 1.0e-4f);
            m.addSubMenu ("Attack", attack);
            juce::PopupMenu release;
            const float releases[] { 0.02f, 0.1f, 0.3f, 1.0f, 3.0f };
            for (int i = 0; i < 5; ++i)
                release.addItem (720 + i, releases[i] < 1.0f ? juce::String (juce::roundToInt (releases[i] * 1000.0f)) + " ms" : juce::String (juce::roundToInt (releases[i])) + " s",
                                 true, std::abs (sm.release - releases[i]) < 1.0e-4f);
            m.addSubMenu ("Release", release);
            m.addItem (301, "One-shot (plays to the end)", true, sm.oneShot);
            m.addItem (302, "Reverse", true, sm.reverse);
            juce::PopupMenu cut;
            cut.addItem (700, "None", true, sm.cutGroup == 0);
            for (int gNum = 1; gNum <= 8; ++gNum)
                cut.addItem (700 + gNum, "Group " + juce::String (gNum), true, sm.cutGroup == gNum);
            m.addSubMenu ("Cut group", cut);
            return m;
        }

        bool handleSamplerChoice (int r)
        {
            const float attacks[] { 0.0f, 0.005f, 0.02f, 0.1f, 0.5f };
            const float releases[] { 0.02f, 0.1f, 0.3f, 1.0f, 3.0f };
            if (r == 300)
                owner.chooseSample (instrumentId);
            else if (r == 301)
                edit ([] (model::Instrument& i) { i.sampler.oneShot = ! i.sampler.oneShot; });
            else if (r == 302)
                edit ([] (model::Instrument& i) { i.sampler.reverse = ! i.sampler.reverse; });
            else if (r >= 436 && r <= 484)
                edit ([key = r - 400] (model::Instrument& i) { i.sampler.rootKey = key; });
            else if (r >= 612 && r <= 636)
                edit ([st = r - 624] (model::Instrument& i) { i.sampler.pitch = static_cast<float> (st); });
            else if (r >= 700 && r <= 708)
                edit ([g = r - 700] (model::Instrument& i) { i.sampler.cutGroup = g; });
            else if (r >= 710 && r < 715)
                edit ([a = attacks[r - 710]] (model::Instrument& i) { i.sampler.attack = a; });
            else if (r >= 720 && r < 725)
                edit ([v = releases[r - 720]] (model::Instrument& i) { i.sampler.release = v; });
            else
                return false;
            return true;
        }

        bool handleRackChoice (int r)
        {
            if (r == 803)
                owner.toggleSolo (instrumentId);
            else if (r == 800)
                owner.runRackAction (keys::Action::cloneChannels);
            else if (r == 801)
                owner.runRackAction (keys::Action::moveChannelUp);
            else if (r == 802)
                owner.runRackAction (keys::Action::moveChannelDown);
            else if (r == 804)
                owner.runRackAction (keys::Action::routeToFreeMixerTracks);
            else if (r >= 810 && r <= 812)
            {
                owner.studio.checkpoint();
                model::rack::sort (owner.studio.project(), r == 810 ? model::rack::SortBy::name
                                                          : r == 811 ? model::rack::SortBy::colour : model::rack::SortBy::type);
            }
            else if (r >= 820 && r <= 822)
            {
                owner.studio.checkpoint();
                model::rack::fillEach (owner.studio.project(), owner.studio.selectedPattern(), instrumentId, r == 820 ? 2 : r == 821 ? 4 : 8);
            }
            else if (r == 825)
                owner.runRackAction (keys::Action::rotateLeft);
            else if (r == 826)
                owner.runRackAction (keys::Action::rotateRight);
            else if (r >= 830 && r < 840)
            {
                owner.studio.checkpoint();
                for (const auto id : owner.chosenInstruments())
                    if (auto* i = owner.studio.project().findInstrument (id))
                        i->colour = model::paletteColour (r - 830);
                owner.studio.changed();
            }
            else
                return false;
            return true;
        }

        PatternView& owner;
        model::Id instrumentId;
        ui::IconButton pianoButton { "Open in the Piano Roll", ui::icons::piano() };
        PillToggle muteButton { "", colour::success };
        Knob volume { 0.0, 1.25, 0.8 }, pan { -1.0, 1.0, 0.0, colour::solo };
        bool painting = false, lengthDrag = false;
        int lengthDragMax = maxDragSteps;
        std::uint8_t paintValue = 0;
        int lastPaintedStep = -1;
        int previewKey = -1;
    };

    // =================================================================================
    class PatternView::Rows final : public juce::Component
    {
    public:
        explicit Rows (PatternView& o) : owner (o) {}

        void rebuild()
        {
            auto& song = owner.studio.project();
            // The rows of the selected pattern (ADR-0204), rebuilt whenever membership or selection
            // changes, even when the global instrument count does not.
            const auto wanted = owner.visibleRows();
            if (wanted != ids)
            {
                rows.clear();
                ids.clear();
                for (const auto id : wanted)
                {
                    rows.push_back (std::make_unique<Row> (owner, id));
                    ids.push_back (id);
                    addAndMakeVisible (*rows.back());
                }
            }
            for (auto& r : rows)
                r->refresh();

            const auto* pattern = song.findPattern (owner.studio.selectedPattern());
            const auto steps = pattern != nullptr ? pattern->lengthSteps : 16;
            const auto width = controlsWidth + stepX (steps, owner.groupSteps) + space::lg;
            setSize (std::max (width, owner.viewport.getMaximumVisibleWidth()),
                     static_cast<int> (rows.size()) * rowHeight + 48);
            layout();
            repaint();
        }

        void layout()
        {
            for (size_t i = 0; i < rows.size(); ++i)
                rows[i]->setBounds (0, static_cast<int> (i) * rowHeight, getWidth(), rowHeight);
        }

        void resized() override { layout(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            const auto bottom = static_cast<int> (rows.size()) * rowHeight;
            auto hint = getLocalBounds().withTop (bottom).withHeight (40).withTrimmedLeft (28).withWidth (400);
            g.setColour (colour::textFaint);
            g.setFont (font (type::label));
            g.drawText ("+  Add an instrument, or drop one or a sample here", hint, juce::Justification::centredLeft);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.y > static_cast<int> (rows.size()) * rowHeight)
                owner.showAddInstrumentMenu (this);
        }

        void repaintRows()
        {
            for (auto& r : rows)
                r->repaint();
        }

        [[nodiscard]] const std::vector<model::Id>& rowIds() const noexcept { return ids; }

    private:
        PatternView& owner;
        std::vector<std::unique_ptr<Row>> rows;
        std::vector<model::Id> ids;
    };

    // =================================================================================
    /** The Rack's pattern list (ADR-0204): coloured rows with name, instrument count, role and
        a filled selection. Click selects; right-click: rename, role, move, delete. */
    class PatternView::PatternList final : public juce::Component
    {
    public:
        explicit PatternList (PatternView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Patterns");
            setDescription ("Up and Down choose a pattern");
        }

        void paint (juce::Graphics& g) override
        {
            const auto& song = owner.studio.project();
            g.fillAll (colour::panel);
            int y = 0;
            for (const auto& p : song.patterns)
            {
                auto r = juce::Rectangle<int> (0, y, getWidth(), patternRowHeight).reduced (space::xs, 2);
                const bool selected = p.id == owner.studio.selectedPattern();
                if (selected && keyboardCue && hasKeyboardFocus (false))
                {
                    g.setColour (colour::text);
                    g.fillRect (r.getX() + 8, r.getBottom(), r.getWidth() - 16, 2);
                }
                g.setColour (selected ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r.toFloat(), size::radiusSmall);
                const auto c = contentColour (p.colour);
                g.setColour (c);
                g.fillRoundedRectangle (r.removeFromLeft (4).toFloat(), 2.0f);
                r.removeFromLeft (space::sm);
                const auto count = static_cast<int> (model::patterns::visibleInstruments (song, p.id).size());
                g.setFont (monoFont (type::caption));
                g.setColour (colour::textDim);
                g.drawText (juce::String (count), r.removeFromRight (22).withTrimmedRight (space::xs), juce::Justification::centredRight);
                const auto role = model::patterns::familyFromId (p.role);
                if (role != model::patterns::RoleFamily::none)
                {
                    g.setFont (font (type::caption, Weight::medium));
                    g.drawText (model::patterns::familyName (role), r.removeFromRight (52), juce::Justification::centredRight, true);
                }
                g.setColour (colour::text);
                g.setFont (font (type::label, selected ? Weight::semibold : Weight::medium));
                g.drawText (juce::String::fromUTF8 (p.name.c_str()), r, juce::Justification::centredLeft, true);
                y += patternRowHeight;
            }
        }

        model::Id patternAt (int y) const
        {
            const auto& list = owner.studio.project().patterns;
            const auto i = y / patternRowHeight;
            return y >= 0 && i < static_cast<int> (list.size()) ? list[static_cast<size_t> (i)].id : model::invalidId;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            keyboardCue = false;
            repaint();
            const auto id = patternAt (e.y);
            if (id == model::invalidId)
                return;
            owner.studio.selectPattern (id);
            if (e.mods.isPopupMenu())
                owner.showPatternRowMenu (id);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey)
            {
                keyboardCue = true;
                repaint();
                const auto next = model::patterns::neighbour (owner.studio.project(), owner.studio.selectedPattern(), k == juce::KeyPress::upKey ? -1 : 1);
                if (next != model::invalidId)
                    owner.studio.selectPattern (next);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType cause) override { keyboardCue = cause != focusChangedByMouseClick; repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void refresh()
        {
            setSize (getWidth(), std::max (getParentHeight(), static_cast<int> (owner.studio.project().patterns.size()) * patternRowHeight));
            repaint();
        }

    private:
        bool keyboardCue = false;
        PatternView& owner;
    };

    // =================================================================================
    PatternView::PatternView (Studio& s) : studio (s)
    {
        rows = std::make_unique<Rows> (*this);
        patternList = std::make_unique<PatternList> (*this);
        addAndMakeVisible (*patternList);
        addPatternButton.setLabel ("Pattern");
        addPatternButton.setTooltip ("A new, empty pattern (no instruments until you add them)");
        addPatternButton.onClick = [this] { addEmptyPattern(); };
        clonePatternButton.setLabel ("Clone");
        clonePatternButton.onClick = [this] { cloneSelectedPattern(); };
        for (auto* b : { &addPatternButton, &clonePatternButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }
        viewport.setViewedComponent (rows.get(), false);
        viewport.setScrollBarsShown (true, true);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);

        patternBox.onChange = [this]
        {
            if (updatingHeader)
                return;
            const auto index = patternBox.getSelectedItemIndex();
            auto& song = studio.project();
            if (index < 0 || index >= static_cast<int> (song.patterns.size()))
                return;
            // Picking a pattern selects the track that plays it and, when it has notes, opens the
            // piano roll on them (ADR-0087). A steps-only pattern stays here, where its steps are.
            const auto id = song.patterns[static_cast<size_t> (index)].id;
            studio.selectPattern (id);
            selectPlayingTrack();
            if (const auto inst = model::patterns::instrumentWithNotes (song, id, studio.selectedInstrument());
                inst != model::invalidId && onOpenPianoRoll)
            {
                studio.selectInstrument (inst);
                onOpenPianoRoll (inst);
            }
        };
        patternBox.setTooltip ("Pattern being edited. Right-click to rename it");
        patternBox.addMouseListener (this, false);   // right-click opens the pattern menu (ADR-0087)
        addAndMakeVisible (patternBox);
        patternMenuButton.setFlat (true);
        patternMenuButton.onClick = [this] { showPatternMenu(); };
        addAndMakeVisible (patternMenuButton);

        fillLengthBox (16);
        lengthBox.setTooltip ("Pattern length");
        lengthBox.onChange = [this]
        {
            if (updatingHeader)
                return;
            if (auto* p = studio.project().findPattern (studio.selectedPattern()))
            {
                studio.checkpoint();
                p->lengthSteps = lengthBox.getSelectedId();
                for (auto& [inst, lane] : p->steps)
                    lane.resize (static_cast<size_t> (p->lengthSteps), 0);
                studio.changed();
            }
        };
        addAndMakeVisible (lengthBox);

        meterButton.setFlat (true);
        meterButton.setClickingTogglesState (false);
        meterButton.onClick = [this] { showMeterMenu(); };
        addAndMakeVisible (meterButton);

        newPatternButton.setLabel ("Pattern");
        newPatternButton.onClick = [this]
        {
            auto& song = studio.project();
            studio.checkpoint();
            const auto id = model::patterns::addEmptyPattern (song);   // + makes a truly empty pattern (ADR-0204)
            studio.selectPattern (id);
        };
        addInstrumentButton.setLabel ("Instrument");
        addInstrumentButton.onClick = [this] { showAddInstrumentMenu (&addInstrumentButton); };
        clearButton.setLabel ("Clear");
        clearButton.onClick = [this]
        {
            if (auto* p = studio.project().findPattern (studio.selectedPattern()))
            {
                studio.checkpoint();
                p->steps.clear();
                p->notes.clear();
                p->controls.clear();
                studio.changed();
            }
        };
        groovesButton.setLabel ("Grooves");
        groovesButton.onClick = [this] { GrooveView::open (studio, groovesButton); };
        for (auto* b : { &newPatternButton, &addInstrumentButton, &clearButton, &groovesButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }

        setWantsKeyboardFocus (true);   // rack keys (ADR-0065)
        setMouseClickGrabsKeyboardFocus (true);
        studio.addListener (this);
        refreshHeader();
        rows->rebuild();
        startTimerHz (30);
    }

    PatternView::~PatternView()
    {
        studio.removeListener (this);
    }

    void PatternView::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds();
        drawPanelHeader (g, r.removeFromTop (headerBarHeight), {});
        // The pattern list column (ADR-0204) and its divider.
        const auto left = r.removeFromLeft (patternList != nullptr ? patternList->getRight() : 0);
        g.setColour (colour::panel);
        g.fillRect (left);
        g.setColour (colour::hairline);
        g.fillRect (left.getRight() - 1, left.getY(), 1, left.getHeight());
        g.setColour (colour::canvas);
        g.fillRect (r);
    }

    void PatternView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        patternBox.setBounds (bar.removeFromLeft (136));
        patternMenuButton.setBounds (bar.removeFromLeft (24));
        bar.removeFromLeft (space::xs);
        lengthBox.setBounds (bar.removeFromLeft (90));
        bar.removeFromLeft (space::xs);
        meterButton.setBounds (bar.removeFromLeft (50));
        bar.removeFromLeft (space::xs);
        newPatternButton.setBounds (bar.removeFromLeft (86));
        addInstrumentButton.setBounds (bar.removeFromRight (108));
        // Narrow docks: Grooves before Clear, and a button only shows when it fits (both are also
        // in the pattern and channel menus).
        for (auto [button, w] : { std::pair { &groovesButton, 92 }, std::pair { &clearButton, 70 } })
        {
            const bool fits = bar.getWidth() >= w + space::xs;
            button->setVisible (fits);
            if (fits)
            {
                bar.removeFromRight (space::xs);
                button->setBounds (bar.removeFromRight (w));
            }
        }
        // The pattern list on the left (ADR-0204), with + and Clone above it.
        {
            auto left = r.removeFromLeft (std::min (patternListWidth, getWidth() / 3));
            auto buttons = left.removeFromTop (size::controlHeight + 2 * space::xs).reduced (space::xs);
            addPatternButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (1, 0));
            clonePatternButton.setBounds (buttons.reduced (1, 0));
            patternList->setBounds (left.withTrimmedRight (1));
            patternList->refresh();
        }
        viewport.setBounds (r);
        rows->rebuild();
    }

    void PatternView::refreshHeader()
    {
        const juce::ScopedValueSetter<bool> guard (updatingHeader, true);
        auto& song = studio.project();
        patternBox.clear (juce::dontSendNotification);
        int index = 0, selectedIndex = -1;
        for (const auto& p : song.patterns)
        {
            patternBox.addItem (juce::String::fromUTF8 (p.name.c_str()), ++index);
            if (p.id == studio.selectedPattern())
                selectedIndex = index - 1;
        }
        patternBox.setSelectedItemIndex (selectedIndex, juce::dontSendNotification);
        if (const auto* p = song.findPattern (studio.selectedPattern()))
        {
            const auto meter = model::groove::meterOf (song, *p);
            groupSteps = model::groove::stepsPerGroup (meter);
            barSteps = model::groove::stepsPerBar (meter);
            meterButton.setLabel (juce::String (meter.numerator) + "/" + juce::String (meter.denominator));
            meterButton.setToggleState (model::groove::hasOwnMeter (*p), juce::dontSendNotification);
            meterButton.setTooltip (model::groove::hasOwnMeter (*p)
                                        ? "This pattern's own time signature. Click to change it or follow the song"
                                        : "Time signature: this pattern follows the song's. Click to give it its own");
            fillLengthBox (p->lengthSteps);
            lengthBox.setSelectedId (p->lengthSteps, juce::dontSendNotification);
        }
    }

    void PatternView::projectChanged()
    {
        refreshHeader();
        rows->rebuild();
        patternList->refresh();
    }

    void PatternView::selectionChanged()
    {
        refreshHeader();
        rows->rebuild();
        patternList->refresh();
    }

    int PatternView::computePlayingStep() const
    {
        if (! studio.isPlaying())
            return -1;
        const auto& song = studio.project();
        const auto beat = studio.playhead();
        const auto* pattern = song.findPattern (studio.selectedPattern());
        if (pattern == nullptr)
            return -1;
        if (studio.patternMode() && pattern->lengthBeats() > 0.0)   // Pattern mode loops it from beat 0 (ADR-0064)
            return static_cast<int> (std::fmod (std::max (0.0, beat), pattern->lengthBeats()) / model::beatsPerStep);
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                if (c.kind == model::ClipKind::pattern && c.patternId == pattern->id
                    && beat >= c.startBeat && beat < c.startBeat + c.lengthBeats)
                {
                    const auto within = std::fmod (beat - c.startBeat, pattern->lengthBeats());
                    return static_cast<int> (within / model::beatsPerStep);
                }
        return -1;
    }

    void PatternView::timerCallback()
    {
        const auto step = computePlayingStep();
        if (step != currentStep)
        {
            currentStep = step;
            rows->repaintRows();
        }
    }

    void PatternView::showAddInstrumentMenu (juce::Component* target)
    {
        instrumentpicker::show (target, studio, false, [this] (const juce::String& spec) { addInstrument (spec); });
    }

    void PatternView::fillLengthBox (int currentSteps)
    {
        // The usual lengths, plus the current one when it is another (a long imported part, ADR-0061).
        // Any length from 1 to 512 steps can also be dragged at the end of the steps (ADR-0065).
        // Bars follow the pattern's meter (ADR-0075): 12 steps a bar in 3/4, 14 in 7/8.
        std::vector<int> lengths { 4, 8, 12, 16, 24, 32, 48, 64, 128, 256, 512 };
        if (barSteps != 16)
            for (const auto bars : { 1, 2, 4, 8, 16 })
                lengths.push_back (bars * barSteps);
        if (currentSteps > 0)
            lengths.push_back (currentSteps);
        std::sort (lengths.begin(), lengths.end());
        lengths.erase (std::unique (lengths.begin(), lengths.end()), lengths.end());
        lengths.erase (std::remove_if (lengths.begin(), lengths.end(), [] (int n) { return n > maxDragSteps && n != model::maxPatternSteps; }), lengths.end());
        const auto bar = barSteps;
        auto label = [bar] (int steps)
        {
            if (steps % bar == 0)
                return steps == bar ? juce::String ("1 bar") : juce::String (steps / bar) + " bars";
            return juce::String (steps) + (steps == 1 ? " step" : " steps");
        };
        lengthBox.clear (juce::dontSendNotification);
        for (const auto steps : lengths)
            lengthBox.addItem (label (steps), steps);
    }

    void PatternView::showMeterMenu()
    {
        auto& song = studio.project();
        const auto* p = song.findPattern (studio.selectedPattern());
        if (p == nullptr)
            return;
        const model::groove::Meter meters[] { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 } };
        const auto own = model::groove::hasOwnMeter (*p);
        juce::PopupMenu m;
        m.addSectionHeader ("Pattern time signature");
        m.addItem (1, "Follow the song (" + juce::String (song.timeSigNumerator) + "/" + juce::String (song.timeSigDenominator) + ")", true, ! own);
        m.addSeparator();
        for (size_t i = 0; i < std::size (meters); ++i)
            m.addItem (10 + static_cast<int> (i), juce::String (meters[i].numerator) + "/" + juce::String (meters[i].denominator), true,
                       own && p->timeSigNumerator == meters[i].numerator && p->timeSigDenominator == meters[i].denominator);
        const auto id = p->id;
        juce::Component::SafePointer<PatternView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&meterButton), [safe, id, meters] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            const auto meter = r == 1 ? model::groove::Meter { 0, 0 } : meters[static_cast<size_t> (r - 10)];
            auto before = safe->studio.project();
            if (model::groove::setPatternMeter (safe->studio.project(), id, meter))
            {
                safe->studio.checkpointFrom (std::move (before));
                if (auto* pat = safe->studio.project().findPattern (id))
                    for (auto& [inst, lane] : pat->steps)
                        lane.resize (static_cast<size_t> (pat->lengthSteps), 0);
                safe->studio.changed();
            }
        });
    }

    void PatternView::addInstrument (const juce::String& spec)
    {
        addInstrumentTo (spec, studio.selectedPattern(), true);
    }

    std::vector<model::Id> PatternView::visibleRows() const
    {
        const auto& song = studio.project();
        if (song.findPattern (studio.selectedPattern()) == nullptr)
        {
            std::vector<model::Id> all;
            for (const auto& i : song.instruments)
                all.push_back (i.id);
            return all;
        }
        return model::patterns::visibleInstruments (song, studio.selectedPattern());
    }

    void PatternView::addInstrumentTo (const juce::String& spec, model::Id pattern, bool checkRole)
    {
        if (checkRole && studio.project().findPattern (pattern) != nullptr && ! spec.startsWith ("rack:"))
            if (const auto probe = instrumentpicker::probe (spec))
            {
                const auto check = model::patterns::checkDestination (studio.project(), pattern, model::patterns::soundFamily (*probe, studio.project().roleRules));
                if (check.verdict == model::patterns::DestinationCheck::Verdict::mismatch)
                {
                    pendingAdd = PendingAdd { spec, pattern, check, probe->name };
                    if (isShowing())
                    {
                        prompt = std::make_unique<juce::AlertWindow> ("Add to which pattern?", destinationPromptText(), juce::MessageBoxIconType::QuestionIcon, this);
                        const auto choices = destinationPromptChoices();
                        for (int i = 0; i < choices.size(); ++i)
                            prompt->addButton (choices[i], i + 1, i == choices.size() - 1 ? juce::KeyPress (juce::KeyPress::escapeKey) : juce::KeyPress());
                        prompt->enterModalState (true, juce::ModalCallbackFunction::create (
                            [safe = juce::Component::SafePointer<PatternView> (this)] (int result)
                            {
                                if (safe != nullptr && safe->pendingAdd)
                                    safe->answerDestinationPrompt (result - 1);
                            }), false);
                    }
                    return;
                }
            }
        finishAdd (spec, pattern);
    }

    void PatternView::finishAdd (const juce::String& spec, model::Id pattern)
    {
        studio.checkpoint();   // one undo step: the sound, its membership and any legacy snapshot
        const auto id = instrumentpicker::addFromSpec (studio, spec);
        if (id == model::invalidId)
            return;
        if (studio.project().findPattern (pattern) != nullptr)
        {
            (void) model::patterns::addMember (studio.project(), pattern, id);
            studio.changed();
            if (studio.selectedPattern() != pattern)
                studio.selectPattern (pattern);   // the destination is selected after a redirect
        }
        studio.selectInstrument (id);
        if (const auto* added = studio.project().findInstrument (id); added != nullptr && added->drummer && isShowing() && onOpenDrummer)
            onOpenDrummer (id);
    }

    juce::String PatternView::destinationPromptText() const
    {
        if (! pendingAdd)
            return {};
        auto text = juce::String::fromUTF8 (model::patterns::mismatchText (pendingAdd->soundName, pendingAdd->check).c_str());
        if (pendingAdd->check.suggestions.empty())
            text << "\nNo pattern has the " << model::patterns::familyName (pendingAdd->check.sound) << " role yet.";
        return text;
    }

    juce::StringArray PatternView::destinationPromptChoices() const
    {
        juce::StringArray out;
        if (! pendingAdd)
            return out;
        for (const auto id : pendingAdd->check.suggestions)
            if (const auto* p = studio.project().findPattern (id))
                out.add ("Add to " + juce::String::fromUTF8 (p->name.c_str()));
        out.add ("Add here anyway");
        out.add ("Cancel");
        return out;
    }

    void PatternView::answerDestinationPrompt (int choice)
    {
        if (! pendingAdd)
            return;
        const auto pending = *pendingAdd;
        pendingAdd.reset();
        if (prompt != nullptr)
        {
            prompt->exitModalState (0);
            prompt.reset();
        }
        const auto suggestions = static_cast<int> (pending.check.suggestions.size());
        if (choice >= 0 && choice < suggestions)
        {
            if (studio.project().findPattern (pending.check.suggestions[static_cast<size_t> (choice)]) != nullptr)
                finishAdd (pending.spec, pending.check.suggestions[static_cast<size_t> (choice)]);
        }
        else if (choice == suggestions && studio.project().findPattern (pending.pattern) != nullptr)
            finishAdd (pending.spec, pending.pattern);
        // Cancel (or a pattern that vanished meanwhile): nothing added, no undo step.
    }

    void PatternView::addEmptyPattern()
    {
        studio.checkpoint();
        const auto id = model::patterns::addEmptyPattern (studio.project());
        studio.changed();
        studio.selectPattern (id);
    }

    void PatternView::cloneSelectedPattern()
    {
        if (studio.project().findPattern (studio.selectedPattern()) == nullptr)
            return;
        studio.checkpoint();
        const auto id = model::patterns::clonePattern (studio.project(), studio.selectedPattern());
        if (id != model::invalidId)
            model::lyricalign::remapClone (studio.project(), studio.selectedPattern(), id);   // syllables follow the cloned notes (ADR-0206)
        studio.changed();
        if (id != model::invalidId)
        {
            studio.selectPattern (id);
            studio.setMessage ("Cloned: " + juce::String::fromUTF8 (studio.project().findPattern (id)->name.c_str())
                               + " (same instruments, its own steps and notes)");
        }
    }

    void PatternView::setPatternRole (model::Id pattern, const std::string& familyId)
    {
        auto* p = studio.project().findPattern (pattern);
        if (p == nullptr || p->role == familyId)
            return;
        studio.checkpoint();
        p->role = familyId;
        studio.changed();
    }

    void PatternView::showPatternRowMenu (model::Id pattern)
    {
        const auto* p = studio.project().findPattern (pattern);
        if (p == nullptr)
            return;
        juce::PopupMenu roles;
        roles.addItem (100, "None", true, p->role.empty());
        int i = 101;
        for (const auto f : { model::patterns::RoleFamily::drums, model::patterns::RoleFamily::bass, model::patterns::RoleFamily::keys,
                              model::patterns::RoleFamily::guitar, model::patterns::RoleFamily::vocals, model::patterns::RoleFamily::other })
            roles.addItem (i++, model::patterns::familyName (f), true, p->role == model::patterns::familyId (f));
        juce::PopupMenu m;
        m.addItem (1, "Rename...");
        m.addSubMenu ("Role", roles);
        m.addItem (2, "Clone");
        m.addItem (5, "Delete pattern...", studio.project().patterns.size() > 1);
        m.addSeparator();
        m.addItem (3, "Move up", model::patterns::neighbour (studio.project(), pattern, -1) != model::invalidId);
        m.addItem (4, "Move down", model::patterns::neighbour (studio.project(), pattern, 1) != model::invalidId);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (patternList.get()),
                         [safe = juce::Component::SafePointer<PatternView> (this), pattern] (int r)
                         {
                             if (safe == nullptr || r == 0)
                                 return;
                             auto& view = *safe;
                             if (r == 1) { view.showPatternMenu(); return; }   // the existing rename flow
                             if (r == 2) { view.cloneSelectedPattern(); return; }
                             if (r == 5) { confirmDeletePattern (view, view.studio, pattern); return; }
                             if (r == 3 || r == 4)
                             {
                                 auto& list = view.studio.project().patterns;
                                 const auto it = std::find_if (list.begin(), list.end(), [pattern] (const model::Pattern& x) { return x.id == pattern; });
                                 const auto other = r == 3 ? std::prev (it) : std::next (it);
                                 view.studio.checkpoint();
                                 std::iter_swap (it, other);
                                 view.studio.changed();
                                 return;
                             }
                             if (r >= 100)
                             {
                                 static const model::patterns::RoleFamily order[] { model::patterns::RoleFamily::none, model::patterns::RoleFamily::drums,
                                     model::patterns::RoleFamily::bass, model::patterns::RoleFamily::keys, model::patterns::RoleFamily::guitar,
                                     model::patterns::RoleFamily::vocals, model::patterns::RoleFamily::other };
                                 view.setPatternRole (pattern, model::patterns::familyId (order[r - 100]));
                             }
                         });
    }

    bool PatternView::isInterestedInDragSource (const SourceDetails& d)
    {
        const auto kind = drag::kindOf (d.description);
        return kind == "builtin" || kind == "plugin" || kind == "audio";
    }

    void PatternView::itemDropped (const SourceDetails& d)
    {
        const auto kind = drag::kindOf (d.description);
        const auto payload = drag::payloadOf (d.description);
        if (kind == "audio")
            dropSample (juce::File (payload), d.localPosition);
        else
            addInstrument (kind == "plugin" ? "plugin:" + payload : payload);
    }

    bool PatternView::isInterestedInFileDrag (const juce::StringArray& files)
    {
        for (const auto& f : files)
            if (isAudioFile (juce::File (f)))
                return true;
        return false;
    }

    void PatternView::filesDropped (const juce::StringArray& files, int x, int y)
    {
        // One file onto a sampler row replaces its sample; otherwise each file is a new channel.
        int dropped = 0;
        for (const auto& f : files)
            if (const juce::File file (f); isAudioFile (file))
                dropSample (file, dropped++ == 0 && files.size() == 1 ? juce::Point<int> (x, y) : juce::Point<int> (-1, -1));
    }

    model::Id PatternView::instrumentAt (juce::Point<int> posInView) const
    {
        if (! viewport.getBounds().contains (posInView))
            return model::invalidId;
        const auto inRows = rows->getLocalPoint (this, posInView);
        const auto index = inRows.y / rowHeight;
        const auto& list = rows->rowIds();   // the same visible sequence the rows draw (ADR-0204)
        return inRows.y >= 0 && index < static_cast<int> (list.size()) ? list[static_cast<size_t> (index)] : model::invalidId;
    }

    void PatternView::dropSample (const juce::File& file, juce::Point<int> posInView)
    {
        if (! file.existsAsFile())
        {
            studio.setMessage ("Cannot find " + file.getFullPathName());
            return;
        }
        const auto target = instrumentAt (posInView);
        if (auto* inst = studio.project().findInstrument (target); inst != nullptr && inst->kind == model::InstrumentKind::sampler)
        {
            const auto before = studio.project();
            if (model::rack::setSample (studio.project(), target, file.getFullPathName().toStdString()))
            {
                studio.checkpointFrom (before);   // setSample already published the change
            }
            studio.selectInstrument (target);
            studio.setMessage ("Sample replaced: " + file.getFileName());
            return;
        }
        addInstrument ("sample:" + file.getFullPathName());
    }

    void PatternView::chooseSample (model::Id instrument)
    {
        auto chooser = std::make_shared<juce::FileChooser> ("Choose a sample", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<PatternView> (this), chooser, instrument] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (safe == nullptr || file == juce::File())
                                      return;
                                  auto& view = *safe;
                                  const auto before = view.studio.project();
                                  if (model::rack::setSample (view.studio.project(), instrument, file.getFullPathName().toStdString()))
                                  {
                                      view.studio.checkpointFrom (before);
                                  }
                              });
    }

    bool PatternView::isChosen (model::Id id) const
    {
        return multi.count (id) > 0;
    }

    void PatternView::toggleChosen (model::Id id)
    {
        // Shift-click starts from the selected instrument, so the first Shift-click makes two.
        if (multi.empty() && studio.selectedInstrument() != model::invalidId && studio.selectedInstrument() != id)
            multi.insert (studio.selectedInstrument());
        if (! multi.insert (id).second)
            multi.erase (id);
        if (! multi.empty())
            studio.selectInstrument (multi.count (id) > 0 ? id : *multi.begin());
        rows->repaintRows();
    }

    void PatternView::selectOnly (model::Id id)
    {
        multi.clear();
        studio.selectInstrument (id);
        rows->repaintRows();
    }

    std::vector<model::Id> PatternView::chosenInstruments() const
    {
        const auto current = studio.selectedInstrument();
        std::vector<model::Id> out;
        if (multi.count (current) > 0)
        {
            for (const auto& inst : studio.project().instruments)   // rack order
                if (multi.count (inst.id) > 0)
                    out.push_back (inst.id);
        }
        else if (studio.project().findInstrument (current) != nullptr)
            out.push_back (current);
        return out;
    }

    void PatternView::toggleSolo (model::Id id)
    {
        auto& song = studio.project();
        auto* inst = song.findInstrument (id);
        if (inst == nullptr)
            return;
        studio.checkpoint();
        // Like FL: solo one channel at a time; soloing the soloed one turns solo off.
        const bool on = ! inst->solo;
        for (auto& i : song.instruments)
            i.solo = false;
        inst->solo = on;
        studio.changed();
        studio.setMessage (on ? "Solo: " + juce::String::fromUTF8 (inst->name.c_str()) : juce::String ("Solo off"));
    }

    void PatternView::showPatternMenu()
    {
        const auto id = studio.selectedPattern();
        const auto* pattern = studio.project().findPattern (id);
        if (pattern == nullptr)
            return;
        const auto withNotes = model::patterns::instrumentWithNotes (studio.project(), id, studio.selectedInstrument());
        juce::PopupMenu m;
        m.addSectionHeader (juce::String::fromUTF8 (pattern->name.c_str()));
        m.addItem (1, "Rename pattern...");
        m.addItem (2, "Open in the piano roll", withNotes != model::invalidId || studio.selectedInstrument() != model::invalidId);
        m.addItem (3, "Select the track that plays it", model::patterns::trackPlaying (studio.project(), id) != model::invalidId);
        m.addSeparator();
        m.addItem (4, "Put a groove in it...");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&patternBox),
                         [safe = juce::Component::SafePointer<PatternView> (this), id, withNotes] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& view = *safe;
            if (r == 1)
                askToRenamePattern (view.studio, id);
            else if (r == 2)
            {
                const auto inst = withNotes != model::invalidId ? withNotes : view.studio.selectedInstrument();
                view.studio.selectInstrument (inst);
                if (view.onOpenPianoRoll)
                    view.onOpenPianoRoll (inst);
            }
            else if (r == 3)
                view.selectPlayingTrack();
            else if (r == 4)
                GrooveView::open (view.studio, view.patternBox);   // the groove library (ADR-0096)
        });
    }

    void PatternView::selectPlayingTrack()
    {
        const auto track = model::patterns::trackPlaying (studio.project(), studio.selectedPattern(), studio.selectedTrack());
        if (track != model::invalidId)
            studio.selectTrack (track);
    }

    void PatternView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.eventComponent == &patternBox && e.mods.isPopupMenu())
            showPatternMenu();
    }

    bool PatternView::keyPressed (const juce::KeyPress& key)
    {
        if (studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
            return true;
        if (const auto action = studio.keyAction (keys::Scope::rack, key))
        {
            runRackAction (*action);
            return true;
        }
        return false;
    }

    void PatternView::runRackAction (keys::Action action)
    {
        auto& song = studio.project();
        const auto chosen = chosenInstruments();
        if (chosen.empty())
            return;
        switch (action)
        {
            case keys::Action::cloneChannels:
            {
                studio.checkpoint();
                model::Id last = model::invalidId;
                std::vector<model::Id> copies;
                for (auto it = chosen.rbegin(); it != chosen.rend(); ++it)   // from the bottom, so each copy sits under its original
                    if (const auto copy = model::rack::clone (song, *it); copy != model::invalidId)
                    {
                        copies.push_back (copy);
                        if (last == model::invalidId)
                            last = copy;
                    }
                // The copies show in the selected pattern, like their originals (ADR-0204).
                if (song.findPattern (studio.selectedPattern()) != nullptr)
                    for (const auto copy : copies)
                        (void) model::patterns::addMember (song, studio.selectedPattern(), copy);
                if (chosen.size() == 1 && last != model::invalidId)
                    selectOnly (last);
                studio.changed();
                break;
            }
            case keys::Action::moveChannelUp:
            case keys::Action::moveChannelDown:
                studio.checkpoint();
                model::rack::move (song, chosen, action == keys::Action::moveChannelUp ? -1 : 1);
                break;
            case keys::Action::routeToFreeMixerTracks:
            {
                studio.checkpoint();
                const auto moved = model::rack::routeToFreeChannels (song, chosen);
                const auto total = static_cast<int> (chosen.size());
                studio.setMessage (moved == total || total == 1
                                       ? (total == 1 ? "Routed to its own mixer channel" : "Each routed to its own mixer channel")
                                       : juce::String (total - moved) + " kept their channel: the mixer is full");
                break;
            }
            case keys::Action::rotateLeft:
            case keys::Action::rotateRight:
                studio.checkpoint();
                for (const auto id : chosen)
                    model::rack::rotate (song, studio.selectedPattern(), id, action == keys::Action::rotateLeft ? -1 : 1);
                break;
            default:
                break;
        }
    }
}
