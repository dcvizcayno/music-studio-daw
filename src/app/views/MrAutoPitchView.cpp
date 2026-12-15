#include "MrAutoPitchView.h"
#include "EffectPresetView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr std::array<const char*, 12> sharpNames {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };

        struct PianoKeyGeom { int pc; float x; float w; float h; bool black; };
        constexpr std::array<PianoKeyGeom, 7> whiteKeys {{
            { 0,  24.0f, 36.0f, 56.0f, false },
            { 2,  62.0f, 36.0f, 56.0f, false },
            { 4, 100.0f, 36.0f, 56.0f, false },
            { 5, 138.0f, 36.0f, 56.0f, false },
            { 7, 176.0f, 36.0f, 56.0f, false },
            { 9, 214.0f, 36.0f, 56.0f, false },
            { 11, 252.0f, 36.0f, 56.0f, false }
        }};
        constexpr std::array<PianoKeyGeom, 5> blackKeys {{
            { 1,  49.0f, 24.0f, 34.0f, true },
            { 3,  87.0f, 24.0f, 34.0f, true },
            { 6, 163.0f, 24.0f, 34.0f, true },
            { 8, 201.0f, 24.0f, 34.0f, true },
            { 10, 239.0f, 24.0f, 34.0f, true }
        }};

        juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        }

        juce::Rectangle<float> scaledRectF (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { ox + x * s, oy + y * s, w * s, h * s };
        }

        juce::String middot()
        {
            return juce::String (" ") + juce::String::charToString (0x00b7) + " ";
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrAutoPitchView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrAutoPitchView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovering || dragging ? colour::accent : colour::textDim.withAlpha (0.65f));
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.0f + static_cast<float> (i) * 4.0f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.3f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
            owner.draggingScale = true;
            owner.liveDragScale = startScale;
            owner.repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrAutoPitchView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrAutoPitchView::baseHeight);
            const float next = MrAutoPitchView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            dragging = false;
            owner.draggingScale = false;
            owner.repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrAutoPitchView::defaultScale);
        }

        MrAutoPitchView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrAutoPitchView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAutoPitchDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAutoPitchView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAutoPitchDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAutoPitchView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAutoPitchDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrAutoPitchView::MrAutoPitchView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Vocal PitchTune active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Vocal PitchTune character presets (preserves key and Song Info link)");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        noteEditorButton.setTooltip ("Open Note Editor for an audio clip routed to this mixer channel");
        noteEditorButton.onClick = [this] { openNoteEditorFromLive(); };
        addAndMakeVisible (noteEditorButton);

        followButton.setClickingTogglesState (false);
        followButton.setTooltip ("Follow Song Info -> Key automatically, or switch to a per-instance Manual override");
        followButton.onClick = [this]
        {
            const bool next = ! followSongKey;
            edit ([next] (model::Effect& e)
            {
                e.params["followSongKey"] = next ? 1.0f : 0.0f;
            }, true);
        };
        addAndMakeVisible (followButton);

        for (int i = 0; i < 12; ++i)
            keyBox.addItem (juce::String ("Key: ") + sharpNames[static_cast<size_t> (i)], i + 1);
        keyBox.setTooltip ("Manual key root (active when Follow Song Info is off)");
        keyBox.onChange = [this]
        {
            const int k = std::clamp (keyBox.getSelectedId() - 1, 0, 11);
            edit ([k] (model::Effect& e)
            {
                e.params["followSongKey"] = 0.0f;
                e.params["key"] = static_cast<float> (k);
                const int sc = e.params.count ("scale") ? static_cast<int> (std::lround (e.params["scale"])) : 1;
                if (sc != 5)
                {
                    const auto m = dsp::mrAutoPitch::scaleMask (k, sc);
                    for (int n = 0; n < 12; ++n)
                        e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
                }
            }, true);
        };
        addAndMakeVisible (keyBox);

        const auto& scSpec = dsp::mrAutoPitch::specs()[dsp::mrAutoPitch::scaleIndex];
        for (int i = 0; i < dsp::choiceCount (scSpec); ++i)
            scaleBox.addItem (juce::String::fromUTF8 (dsp::choiceName (scSpec, static_cast<float> (i)).c_str()), i + 1);
        scaleBox.setTooltip ("Manual scale preset (or click piano keys below for a Custom note mask)");
        scaleBox.onChange = [this]
        {
            const int sc = std::clamp (scaleBox.getSelectedId() - 1, 0, 6);
            edit ([sc] (model::Effect& e)
            {
                e.params["followSongKey"] = 0.0f;
                e.params["scale"] = static_cast<float> (sc);
                const int k = e.params.count ("key") ? static_cast<int> (std::lround (e.params["key"])) : 0;
                if (sc != 5)
                {
                    const auto m = dsp::mrAutoPitch::scaleMask (k, sc);
                    for (int n = 0; n < 12; ++n)
                        e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
                }
            }, true);
        };
        addAndMakeVisible (scaleBox);

        rangeBox.addItem ("Range: Auto", 1);
        rangeBox.addItem ("Range: Low",  2);
        rangeBox.addItem ("Range: Mid",  3);
        rangeBox.addItem ("Range: High", 4);
        rangeBox.setTooltip ("Vocal tracking range to reduce octave errors");
        rangeBox.onChange = [this]
        {
            const int vr = std::clamp (rangeBox.getSelectedId() - 1, 0, 3);
            edit ([vr] (model::Effect& e) { e.params["voiceRange"] = static_cast<float> (vr); }, true);
        };
        addAndMakeVisible (rangeBox);

        formantKeepButton.setTooltip ("Preserve natural vocal-tract formants during pitch correction (Stage C3)");
        formantKeepButton.setClickingTogglesState (false);
        formantKeepButton.onClick = [this]
        {
            edit ([] (model::Effect& e)
            {
                const bool cur = e.params.count ("formantPreserve") ? (e.params["formantPreserve"] >= 0.5f) : true;
                e.params["formantPreserve"] = cur ? 0.0f : 1.0f;
            }, true);
        };
        addAndMakeVisible (formantKeepButton);

        retuneKnob.setSkewFactorFromMidPoint (45.0);
        retuneKnob.setTooltip ("Retune speed (0 ms = Hard Steps, 45-100 ms = natural vocal)");
        strengthKnob.setTooltip ("Correction amount (0% = exact latency-aligned dry)");
        tolKnob.setTooltip ("Free zone around target note (0-50 ct; soft-knee blend prevents chatter)");
        sustainKnob.setTooltip ("Sustain release: relaxes correction on long held vowels (0-100%)");
        smoothKnob.setTooltip ("Slide protection: preserves intentional pitch glides between notes (0-100%)");
        vibratoKnob.setTooltip ("Vibrato retention: preserves detected 4-8 Hz periodic vibrato (0-100%)");
        formantKnob.setTooltip ("Manual vocal-tract formant shift (-6 to +6 semitones)");
        refKnob.setTooltip ("Local A4 reference frequency (430-450 Hz)");
        outputKnob.setTooltip ("Output trim (-12 to +12 dB) for level-matched auditions");

        wireKnob (retuneKnob,   "retuneMs");
        wireKnob (strengthKnob, "strength");
        wireKnob (tolKnob,      "tolerance");
        wireKnob (sustainKnob,  "sustainRelease");
        wireKnob (smoothKnob,   "smooth");
        wireKnob (vibratoKnob,  "vibratoKeep");
        wireKnob (formantKnob,  "formantShift");
        wireKnob (refKnob,      "refHz");
        wireKnob (outputKnob,   "outputDb");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrAutoPitchView::~MrAutoPitchView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrAutoPitchView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrAutoPitchView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrAutoPitchView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrAutoPitchView::wireKnob (ui::Knob& knob, const char* paramId)
    {
        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrAutoPitchView::openNoteEditorFromLive()
    {
        const int ch = channel();
        const auto& song = studio.project();
        struct ClipChoice { model::Id clipId; juce::String label; };
        std::vector<ClipChoice> choices;
        for (const auto& track : song.tracks)
        {
            if (track.kind != model::TrackKind::audio || track.mixerChannel != ch)
                continue;
            for (const auto& c : track.clips)
            {
                if (c.kind != model::ClipKind::audio || c.audioFile.empty())
                    continue;
                const auto fileName = juce::File (juce::String::fromUTF8 (c.audioFile.c_str())).getFileNameWithoutExtension();
                const auto rangeStr = juce::String (c.startBeat, 1) + "-" + juce::String (c.endBeat(), 1) + " b";
                choices.push_back ({ c.id, juce::String::fromUTF8 (track.name.c_str()) + " · " + fileName + " (" + rangeStr + ")" });
            }
        }
        if (choices.empty())
        {
            studio.setMessage ("No audio clip is routed to this channel yet. Record or drop a vocal clip on this track to open Note Editor.");
            return;
        }
        if (choices.size() == 1)
        {
            if (studio.onOpenVocalPitchEditor)
                studio.onOpenVocalPitchEditor (choices.front().clipId, effectId);
            return;
        }
        juce::PopupMenu menu;
        menu.addSectionHeader ("Select vocal clip for Note Editor");
        for (const auto& item : choices)
        {
            menu.addItem (item.label, [this, cid = item.clipId]
            {
                if (studio.onOpenVocalPitchEditor)
                    studio.onOpenVocalPitchEditor (cid, effectId);
            });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&noteEditorButton));
    }

    void MrAutoPitchView::projectChanged()
    {
        refresh();
    }

    juce::String MrAutoPitchView::spellPitchClass (int pc) const
    {
        const int p = ((pc % 12) + 12) % 12;
        if (followSongKey && linkedSongKey)
            return juce::String::fromUTF8 (model::scale::pitchClassName (p, *linkedSongKey).c_str());
        if (! followSongKey)
        {
            // Natural/harmonic minor on flat-side keys uses flats cleanly.
            const auto mode = (currentScaleIdx == 2 || currentScaleIdx == 4 || currentScaleIdx == 6)
                                  ? model::scale::Mode::minor
                                  : model::scale::Mode::major;
            return juce::String::fromUTF8 (model::scale::pitchClassName (p, { currentKey, mode }).c_str());
        }
        return sharpNames[static_cast<size_t> (p)];
    }

    juce::String MrAutoPitchView::spellMidiNote (int midi) const
    {
        if (midi < 0 || midi > 127)
            return "--";
        return spellPitchClass (midi % 12) + juce::String ((midi / 12) - 1);
    }

    void MrAutoPitchView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        auto readParam = [e] (const std::string& id, float fallback) -> float
        {
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
            return fallback;
        };

        bypassed = e->bypassed;
        powerButton.setToggleState (! bypassed, juce::dontSendNotification);
        powerButton.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");

        followSongKey = readParam ("followSongKey", 1.0f) >= 0.5f;
        linkedSongKey = studio.songKey();
        followButton.setToggleState (followSongKey, juce::dontSendNotification);
        followButton.setButtonText (followSongKey ? "Follow Song Info" : "Manual");

        currentKey = std::clamp (static_cast<int> (std::lround (readParam ("key", 0.0f))), 0, 11);
        currentScaleIdx = std::clamp (static_cast<int> (std::lround (readParam ("scale", 1.0f))), 0, 6);
        currentVoiceRange = std::clamp (static_cast<int> (std::lround (readParam ("voiceRange", 0.0f))), 0, 3);

        keyBox.setSelectedId (currentKey + 1, juce::dontSendNotification);
        scaleBox.setSelectedId (currentScaleIdx + 1, juce::dontSendNotification);
        rangeBox.setSelectedId (currentVoiceRange + 1, juce::dontSendNotification);
        keyBox.setEnabled (! followSongKey);
        scaleBox.setEnabled (! followSongKey);

        if (followSongKey)
        {
            activeMask = model::scale::pitchClassMask (linkedSongKey);
        }
        else if (currentScaleIdx == 5)
        {
            std::uint16_t m = 0;
            for (int n = 0; n < 12; ++n)
                if (readParam ("note" + std::to_string (n), 1.0f) >= 0.5f)
                    m |= static_cast<std::uint16_t> (1u << n);
            activeMask = m == 0 ? 0x0FFFu : m;
        }
        else
        {
            activeMask = dsp::mrAutoPitch::scaleMask (currentKey, currentScaleIdx);
        }

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (retuneKnob,   "retuneMs",       65.0f);
        setIdle (strengthKnob, "strength",       0.70f);
        setIdle (tolKnob,      "tolerance",      10.0f);
        setIdle (sustainKnob,  "sustainRelease", 0.45f);
        setIdle (smoothKnob,   "smooth",         0.55f);
        setIdle (vibratoKnob,  "vibratoKeep",    0.85f);
        setIdle (formantKnob,  "formantShift",   0.0f);
        setIdle (refKnob,      "refHz",          440.0f);
        setIdle (outputKnob,   "outputDb",       0.0f);

        const bool fKeep = readParam ("formantPreserve", 1.0f) >= 0.5f;
        formantKeepButton.setToggleState (fKeep, juce::dontSendNotification);
        formantKeepButton.setButtonText (fKeep ? "Formant ON" : "Formant OFF");

        const float alpha = bypassed ? 0.45f : 1.0f;
        keyBox.setAlpha (followSongKey ? alpha * 0.55f : alpha);
        scaleBox.setAlpha (followSongKey ? alpha * 0.55f : alpha);
        rangeBox.setAlpha (alpha);
        formantKeepButton.setAlpha (alpha);
        for (auto* k : { &retuneKnob, &strengthKnob, &tolKnob, &sustainKnob, &smoothKnob, &vibratoKnob, &formantKnob, &refKnob, &outputKnob })
            k->setAlpha (alpha);
        repaint();
    }

    void MrAutoPitchView::timerCallback()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto next = bypassed ? dsp::mrAutoPitch::Telemetry {} : dsp::mrAutoPitch::readTelemetry (*fx);
            if (next.voiced != tel.voiced
                || next.traceCount != tel.traceCount
                || std::fabs (next.appliedCents - tel.appliedCents) > 0.1f
                || std::fabs (next.detectedMidi - tel.detectedMidi) > 0.01f
                || next.targetMidi != tel.targetMidi
                || next.multiVoiceWarning != tel.multiVoiceWarning)
            {
                tel = next;
                repaint();
            }
        }
        else if (tel.voiced || tel.traceCount > 0)
        {
            tel = {};
            repaint();
        }
    }

    int MrAutoPitchView::hitTestKey (juce::Point<int> p) const noexcept
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        const auto pf = p.toFloat();
        for (const auto& k : blackKeys)
            if (scaledRectF (ox, oy, s, k.x, 114.0f, k.w, k.h).contains (pf))
                return k.pc;
        for (const auto& k : whiteKeys)
            if (scaledRectF (ox, oy, s, k.x, 114.0f, k.w, k.h).contains (pf))
                return k.pc;
        return -1;
    }

    void MrAutoPitchView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            showScaleMenu (e.getScreenPosition());
            return;
        }
        const int pc = hitTestKey (e.getPosition());
        if (pc >= 0 && pc < 12)
        {
            const auto prevMask = activeMask;
            edit ([pc, prevMask] (model::Effect& fx)
            {
                // Clicking an individual piano key explicitly switches this instance to Manual + Custom mask.
                fx.params["followSongKey"] = 0.0f;
                fx.params["scale"] = 5.0f;
                for (int n = 0; n < 12; ++n)
                {
                    bool on = ((prevMask & static_cast<std::uint16_t> (1u << n)) != 0);
                    if (n == pc)
                        on = ! on;
                    fx.params["note" + std::to_string (n)] = on ? 1.0f : 0.0f;
                }
            }, true);
        }
    }

    void MrAutoPitchView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Vocal PitchTune");
        menu.addItem (1002, "Reset Mr Vocal PitchTune default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrAutoPitchView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrAutoPitchView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrAutoPitchView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrAutoPitchView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrAutoPitchView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;
        const float dimAlpha = bypassed ? 0.45f : 1.0f;

        // Top header bar
        g.setColour (colour::raised);
        g.fillRect (scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 34.0f));
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (oy + 34.0f * s), ox, ox + drawW);

        g.setColour (colour::text);
        g.setFont (font (std::max (8.0f, 13.0f * s), Weight::semibold));
        g.drawFittedText ("Mr Vocal PitchTune", scaledRect (ox, oy, s, 14.0f, 7.0f, 152.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 9.5f * s)));
        g.drawFittedText ("Live" + middot() + "YIN + PSOLA" + middot() + "768 smp",
                          scaledRect (ox, oy, s, 166.0f, 8.0f, 210.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Top Left: Song Info Key Sync + 12-Key Allowed Note Keyboard
        auto maskCard = scaledRectF (ox, oy, s, 14.0f, 44.0f, 286.0f, 152.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (maskCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (maskCard, size::radius * s, 1.0f);

        // Effective key badge
        juce::String keyStatusText;
        juce::Colour badgeCol = colour::accent;
        if (followSongKey)
        {
            if (linkedSongKey)
            {
                keyStatusText = "Song Info" + middot() + juce::String::fromUTF8 (model::scale::songKeyName (*linkedSongKey).c_str());
                badgeCol = colour::accent;
            }
            else
            {
                keyStatusText = "No song key" + middot() + "Chromatic";
                badgeCol = colour::warning;
            }
        }
        else
        {
            const auto& scSpec = dsp::mrAutoPitch::specs()[dsp::mrAutoPitch::scaleIndex];
            const auto scName = juce::String::fromUTF8 (dsp::choiceName (scSpec, static_cast<float> (currentScaleIdx)).c_str());
            keyStatusText = "Manual" + middot() + (currentScaleIdx == 0 ? juce::String ("Chromatic") : spellPitchClass (currentKey) + " " + scName);
            badgeCol = colour::success;
        }

        auto badgeRect = scaledRectF (ox, oy, s, 148.0f, 52.0f, 142.0f, 20.0f);
        g.setColour (badgeCol.withAlpha (0.16f * dimAlpha));
        g.fillRoundedRectangle (badgeRect, 4.0f * s);
        g.setColour (badgeCol.withAlpha (0.55f * dimAlpha));
        g.drawRoundedRectangle (badgeRect, 4.0f * s, 1.0f);
        g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
        g.drawFittedText (keyStatusText, badgeRect.reduced (4.0f * s, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.65f);

        const int activeTargetPc = (tel.voiced && tel.targetMidi >= 0) ? (tel.targetMidi % 12) : -1;
        const int tonicPc = followSongKey ? (linkedSongKey ? linkedSongKey->tonic : -1)
                                          : (currentScaleIdx == 0 || currentScaleIdx == 5 ? -1 : currentKey);

        for (const auto& k : whiteKeys)
        {
            const bool on = (activeMask & static_cast<std::uint16_t> (1u << k.pc)) != 0;
            const bool hit = (k.pc == activeTargetPc) && ! bypassed;
            auto r = scaledRectF (ox, oy, s, k.x, 114.0f, k.w, k.h);
            g.setColour ((hit ? colour::success : on ? colour::pianoWhite : colour::control).withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (r, 3.0f * s);
            if (k.pc == tonicPc && on && ! hit)
            {
                g.setColour (colour::accent.withMultipliedAlpha (dimAlpha));
                g.fillRect (r.removeFromTop (3.0f * s));
                r = scaledRectF (ox, oy, s, k.x, 114.0f, k.w, k.h);
            }
            g.setColour (colour::lineStrong.withMultipliedAlpha (dimAlpha));
            g.drawRoundedRectangle (r, 3.0f * s, 1.0f);

            g.setColour ((hit ? colour::onAccent : on ? colour::pianoBlack : colour::textFaint).withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.0f * s), Weight::semibold));
            g.drawFittedText (spellPitchClass (k.pc),
                              scaledRect (ox, oy, s, k.x, 151.0f, k.w, 16.0f), juce::Justification::centred, 1);
        }

        for (const auto& k : blackKeys)
        {
            const bool on = (activeMask & static_cast<std::uint16_t> (1u << k.pc)) != 0;
            const bool hit = (k.pc == activeTargetPc) && ! bypassed;
            auto r = scaledRectF (ox, oy, s, k.x, 114.0f, k.w, k.h);
            g.setColour ((hit ? colour::success : on ? colour::accent : colour::pianoBlack).withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (r, 2.5f * s);
            g.setColour (colour::line.withMultipliedAlpha (dimAlpha));
            g.drawRoundedRectangle (r, 2.5f * s, 1.0f);

            g.setColour ((hit || on ? colour::onAccent : colour::textFaint).withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.0f, 8.0f * s), Weight::semibold));
            g.drawFittedText (spellPitchClass (k.pc),
                              scaledRect (ox, oy, s, k.x, 128.0f, k.w, 14.0f), juce::Justification::centred, 1);
        }

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 8.5f * s)));
        const juce::String keyHint = followSongKey
                                         ? (linkedSongKey ? "Linked to Song Info (click any key for Manual override)"
                                                          : "Follow active: will lock when Song Info key is set")
                                         : "Manual override active (click Follow to sync Song Info)";
        g.drawFittedText (keyHint, scaledRect (ox, oy, s, 22.0f, 174.0f, 270.0f, 16.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Top Right: Live Pitch Monitor + Rolling Trace
        auto meterCard = scaledRectF (ox, oy, s, 310.0f, 44.0f, 356.0f, 152.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (meterCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (meterCard, size::radius * s, 1.0f);

        const juce::String statusTxt = bypassed ? "BYPASSED"
                                     : tel.multiVoiceWarning ? "POLY / CHORDAL?"
                                     : tel.voiced ? ("VOICED" + middot() + juce::String (juce::roundToInt (tel.confidence * 100.0f)) + "%")
                                     : "UNVOICED / IDLE";
        const juce::Colour statusCol = bypassed || ! tel.voiced ? colour::textFaint
                                     : tel.multiVoiceWarning ? colour::warning
                                     : colour::success;
        g.setColour (statusCol.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
        g.drawFittedText (statusTxt, scaledRect (ox, oy, s, 456.0f, 52.0f, 198.0f, 18.0f), juce::Justification::centredRight, 1, 0.7f);

        const int nearestIn = tel.voiced ? static_cast<int> (std::lround (tel.detectedMidi)) : -1;
        const float inCents = tel.voiced ? (tel.detectedMidi - static_cast<float> (nearestIn)) * 100.0f : 0.0f;
        const float outCents = tel.voiced ? ((tel.detectedMidi + tel.appliedCents * 0.01f) - static_cast<float> (tel.targetMidi)) * 100.0f : 0.0f;

        g.setColour ((tel.voiced ? colour::textDim : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (11.0f, 20.0f * s)));
        g.drawFittedText (spellMidiNote (nearestIn), scaledRect (ox, oy, s, 322.0f, 75.0f, 100.0f, 24.0f), juce::Justification::centred, 1);

        g.setColour ((tel.voiced ? colour::warning : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
        const juce::String inCtTxt = tel.voiced ? ((inCents > 0.05f ? "+" : "") + juce::String (inCents, 1) + " ct") : "--";
        g.drawFittedText (inCtTxt, scaledRect (ox, oy, s, 322.0f, 100.0f, 100.0f, 14.0f), juce::Justification::centred, 1);

        g.setColour (colour::accent.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (9.0f, 14.0f * s), Weight::semibold));
        g.drawFittedText ("->", scaledRect (ox, oy, s, 434.0f, 78.0f, 52.0f, 18.0f), juce::Justification::centred, 1);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
        const juce::String corrTxt = tel.voiced ? ((tel.appliedCents > 0.05f ? "+" : "") + juce::String (tel.appliedCents, 1) + " ct") : "0.0 ct";
        g.drawFittedText (corrTxt, scaledRect (ox, oy, s, 422.0f, 100.0f, 76.0f, 14.0f), juce::Justification::centred, 1);

        g.setColour ((tel.voiced ? colour::success : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (11.0f, 20.0f * s)));
        g.drawFittedText (spellMidiNote (tel.targetMidi), scaledRect (ox, oy, s, 506.0f, 75.0f, 100.0f, 24.0f), juce::Justification::centred, 1);

        g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
        const juce::String outCtTxt = tel.voiced ? ((outCents > 0.05f ? "+" : "") + juce::String (outCents, 1) + " ct") : "--";
        g.drawFittedText (outCtTxt, scaledRect (ox, oy, s, 506.0f, 100.0f, 100.0f, 14.0f), juce::Justification::centred, 1);

        // Rolling Pitch Trace Graph (dashed measured input, solid target)
        auto traceBox = scaledRectF (ox, oy, s, 322.0f, 120.0f, 332.0f, 54.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (traceBox, 4.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (traceBox, 4.0f * s, 1.0f);
        g.drawHorizontalLine (juce::roundToInt (traceBox.getCentreY()), traceBox.getX(), traceBox.getRight());

        if (! bypassed && tel.traceCount > 1)
        {
            float centerMidi = tel.voiced && tel.targetMidi >= 0 ? static_cast<float> (tel.targetMidi) : 60.0f;
            for (int i = tel.traceCount - 1; i >= 0; --i)
                if (tel.trace[static_cast<size_t> (i)].voiced)
                {
                    centerMidi = std::round (tel.trace[static_cast<size_t> (i)].targetMidi);
                    break;
                }
            auto mapY = [&] (float midi) -> float
            {
                const float norm = std::clamp ((midi - centerMidi) / 3.0f, -1.0f, 1.0f);
                return traceBox.getCentreY() - norm * (traceBox.getHeight() * 0.42f);
            };

            juce::Path inPath, tgtPath;
            bool inOpen = false, tgtOpen = false;
            const int n = tel.traceCount;
            for (int i = 0; i < n; ++i)
            {
                const auto& pt = tel.trace[static_cast<size_t> (i)];
                const float px = traceBox.getX() + 4.0f * s + (traceBox.getWidth() - 8.0f * s) * (static_cast<float> (i) / static_cast<float> (std::max (1, n - 1)));
                if (pt.voiced && pt.inputMidi > 0.0f)
                {
                    const float yi = mapY (pt.inputMidi);
                    const float yt = mapY (pt.targetMidi);
                    if (! inOpen) { inPath.startNewSubPath (px, yi); inOpen = true; }
                    else          inPath.lineTo (px, yi);
                    if (! tgtOpen) { tgtPath.startNewSubPath (px, yt); tgtOpen = true; }
                    else           tgtPath.lineTo (px, yt);
                }
                else
                {
                    inOpen = false;
                    tgtOpen = false;
                }
            }
            const float dashes[] { 4.0f * s, 3.0f * s };
            juce::Path dashedIn;
            juce::PathStrokeType (1.4f * s).createDashedStroke (dashedIn, inPath, dashes, 2);
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.fillPath (dashedIn);
            g.setColour (colour::success.withMultipliedAlpha (dimAlpha));
            g.strokePath (tgtPath, juce::PathStrokeType (2.0f * s));
        }

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.0f, 8.5f * s)));
        g.drawFittedText ("Dashed: Measured input" + middot() + "Solid: Target contour",
                          scaledRect (ox, oy, s, 322.0f, 176.0f, 332.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Bottom 8-Knob Control Card
        auto ctrlCard = scaledRectF (ox, oy, s, 14.0f, 206.0f, 652.0f, 116.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ctrlCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ctrlCard, size::radius * s, 1.0f);

        auto drawK = [&] (float cx, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 8.5f * s), Weight::semibold));
            g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - 34.0f, 214.0f, 68.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
            g.drawFittedText (val, scaledRect (ox, oy, s, cx - 34.0f, 294.0f, 68.0f, 16.0f), juce::Justification::centred, 1, 0.7f);
        };

        const float outVal = static_cast<float> (outputKnob.getValue());
        const juce::String outStr = (outVal > 0.05f ? "+" : "") + juce::String (outVal, 1) + " dB";
        const float fmtVal = static_cast<float> (formantKnob.getValue());
        const juce::String fmtStr = (fmtVal > 0.05f ? "+" : "") + juce::String (fmtVal, 1) + " st";

        drawK (52.0f,  "RETUNE",      juce::String (juce::roundToInt (retuneKnob.getValue())) + " ms");
        drawK (124.0f, "AMOUNT",      juce::String (juce::roundToInt (strengthKnob.getValue() * 100.0)) + "%");
        drawK (196.0f, "FREE ZONE",   juce::String (tolKnob.getValue(), 1) + " ct");
        drawK (268.0f, "SUSTAIN",     juce::String (juce::roundToInt (sustainKnob.getValue() * 100.0)) + "%");
        drawK (340.0f, "SLIDE PROT",  juce::String (juce::roundToInt (smoothKnob.getValue() * 100.0)) + "%");
        drawK (412.0f, "VIBRATO",     juce::String (juce::roundToInt (vibratoKnob.getValue() * 100.0)) + "%");
        drawK (484.0f, "FORMANT",     fmtStr);
        drawK (556.0f, "REF A4",      juce::String (refKnob.getValue(), 1) + " Hz");
        drawK (628.0f, "OUT TRIM",    outStr);

        if (draggingScale)
        {
            auto badge = scaledRectF (ox, oy, s, 308.0f, 7.0f, 64.0f, 20.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrAutoPitchView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        noteEditorButton.setBounds (scaledRect (ox, oy, s, 434.0f, 7.0f, 84.0f, 20.0f));
        presetsButton.setBounds    (scaledRect (ox, oy, s, 524.0f, 7.0f, 62.0f, 20.0f));
        powerButton.setBounds      (scaledRect (ox, oy, s, 592.0f, 7.0f, 74.0f, 20.0f));

        followButton.setBounds (scaledRect (ox, oy, s, 24.0f,  52.0f, 118.0f, 20.0f));
        keyBox.setBounds       (scaledRect (ox, oy, s, 24.0f,  80.0f, 104.0f, 22.0f));
        scaleBox.setBounds     (scaledRect (ox, oy, s, 134.0f, 80.0f, 156.0f, 22.0f));
        rangeBox.setBounds          (scaledRect (ox, oy, s, 322.0f, 51.0f, 114.0f, 20.0f));
        formantKeepButton.setBounds (scaledRect (ox, oy, s, 442.0f, 51.0f, 90.0f,  20.0f));

        auto place = [&] (ui::Knob& k, float cx)
        {
            k.setBounds (scaledRect (ox, oy, s, cx - 22.0f, 238.0f, 44.0f, 44.0f));
        };
        place (retuneKnob,   52.0f);
        place (strengthKnob, 124.0f);
        place (tolKnob,      196.0f);
        place (sustainKnob,  268.0f);
        place (smoothKnob,   340.0f);
        place (vibratoKnob,  412.0f);
        place (formantKnob,  484.0f);
        place (refKnob,      556.0f);
        place (outputKnob,   628.0f);

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
