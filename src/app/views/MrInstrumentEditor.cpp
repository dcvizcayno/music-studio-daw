#include "MrInstrumentEditor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::app
{
    using namespace ui;
    namespace mi = model::instruments;

    // =========================================================================
    // Unified v5.1 Rotary Macro Control (I05: rim/center/label/readout -> 1 handler,
    // immediate unfocused hover-wheel, Shift-fine, double-click reset, keyboard arrows)
    // =========================================================================
    class MrInstrumentEditor::MacroControl final : public juce::Component
    {
    public:
        MacroControl (int idx) : index (idx)
        {
            setWantsKeyboardFocus (true);
            setRepaintsOnMouseActivity (true);
        }

        void configure (const juce::String& name, float defVal, juce::Colour accentCol)
        {
            label = name;
            defaultVal = std::clamp (defVal, 0.0f, 1.0f);
            accent = accentCol;
            setTitle (name);
            setDescription ("Macro " + juce::String (index + 1) + ": " + name + " (0 to 100%)");
            repaint();
        }

        void setValue (float v, bool notify = false)
        {
            const float clamped = std::clamp (v, 0.0f, 1.0f);
            if (std::abs (clamped - value) < 1.0e-6f)
                return;
            value = clamped;
            repaint();
            if (notify && onValueChange)
                onValueChange (value, true);
        }

        [[nodiscard]] float getValue() const noexcept { return value; }
        [[nodiscard]] juce::String getLabel() const { return label; }

        std::function<void (float value, bool checkpoint)> onValueChange;

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const bool active = isEnabled();
            const bool hover = isMouseOverOrDragging();
            const auto dialSide = std::min (b.getWidth() - 12.0f, b.getHeight() - 38.0f);
            const auto dial = juce::Rectangle<float> (dialSide, dialSide).withCentre ({ b.getCentreX(), b.getY() + 18.0f + dialSide * 0.5f });
            const float radius = dial.getWidth() * 0.5f;
            const auto centre = dial.getCentre();

            // 17-mark v5.1 scale arc (-135 deg to +135 deg)
            constexpr float startAng = -2.3561945f;
            constexpr float endAng   =  2.3561945f;
            for (int tick = 0; tick < 17; ++tick)
            {
                const float norm = static_cast<float> (tick) / 16.0f;
                const float ang = startAng + norm * (endAng - startAng) - juce::MathConstants<float>::halfPi;
                const bool lit = norm <= value + 0.01f;
                g.setColour (active ? (lit ? accent : colour::hairline.brighter (0.25f)) : colour::textFaint.withAlpha (0.35f));
                const float r0 = radius + 2.0f;
                const float r1 = radius + (tick % 4 == 0 ? 5.5f : 3.8f);
                g.drawLine (centre.x + std::cos (ang) * r0, centre.y + std::sin (ang) * r0,
                            centre.x + std::cos (ang) * r1, centre.y + std::sin (ang) * r1,
                            tick % 4 == 0 ? 1.6f : 1.0f);
            }

            // Dial body
            g.setColour (hover ? colour::controlHover : colour::control);
            g.fillEllipse (dial);
            g.setColour (hasKeyboardFocus (true) ? colour::accent : (hover ? accent : colour::lineStrong));
            g.drawEllipse (dial.reduced (0.75f), hasKeyboardFocus (true) ? 2.0f : 1.2f);

            // Value arc + pointer
            const float valAng = startAng + value * (endAng - startAng);
            juce::Path arc;
            arc.addCentredArc (centre.x, centre.y, radius - 3.5f, radius - 3.5f, 0.0f, startAng, valAng, true);
            g.setColour (active ? accent : colour::textFaint);
            g.strokePath (arc, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float ptrAng = valAng - juce::MathConstants<float>::halfPi;
            g.setColour (active ? colour::text : colour::textFaint);
            g.drawLine (centre.x + std::cos (ptrAng) * (radius * 0.25f), centre.y + std::sin (ptrAng) * (radius * 0.25f),
                        centre.x + std::cos (ptrAng) * (radius - 5.5f), centre.y + std::sin (ptrAng) * (radius - 5.5f), 2.2f);

            // Label above, percentage readout below (both inside this single component -> unified hit & wheel target!)
            g.setColour (active ? colour::text : colour::textFaint);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (label, juce::Rectangle<float> (b.getX(), b.getY(), b.getWidth(), 16.0f), juce::Justification::centred, true);

            g.setColour (active ? colour::textDim : colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText (juce::String (juce::roundToInt (value * 100.0f)) + "%",
                        juce::Rectangle<float> (b.getX(), b.getBottom() - 16.0f, b.getWidth(), 16.0f), juce::Justification::centred, false);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! isEnabled()) return;
            dragStartY = e.position.y;
            dragStartVal = value;
            dragMoved = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! isEnabled()) return;
            const float sens = e.mods.isShiftDown() ? 500.0f : 140.0f;
            const float next = std::clamp (dragStartVal + (dragStartY - e.position.y) / sens, 0.0f, 1.0f);
            if (std::abs (next - value) > 1.0e-5f)
            {
                const bool first = ! dragMoved;
                dragMoved = true;
                value = next;
                repaint();
                if (onValueChange)
                    onValueChange (value, first);
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (! isEnabled()) return;
            setValue (defaultVal, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            // Immediate unfocused hover-wheel (I05): edits without click or focus theft; consumes once.
            if (! isEnabled())
                return;
            const float raw = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : w.deltaX;
            if (std::abs (raw) < 1.0e-5f)
                return;
            const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
            const float dir = raw > 0.0f ? 1.0f : -1.0f;
            const float next = std::clamp (value + dir * step, 0.0f, 1.0f);
            if (std::abs (next - value) > 1.0e-6f)
            {
                value = next;
                repaint();
                if (onValueChange)
                    onValueChange (value, true);
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! isEnabled()) return false;
            const float step = k.getModifiers().isShiftDown() ? 0.01f : 0.05f;
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                setValue (value + step, true);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                setValue (value - step, true);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                setValue (defaultVal, true);
                return true;
            }
            return false;
        }

    private:
        int index = 0;
        juce::String label;
        float value = 0.5f;
        float defaultVal = 0.5f;
        juce::Colour accent = colour::accent;
        float dragStartY = 0.0f;
        float dragStartVal = 0.5f;
        bool dragMoved = false;
    };

    // =========================================================================
    // 37-Key Chromatic Keyboard / 16-Pad Kit Strip
    // =========================================================================
    class MrInstrumentEditor::KeyboardStrip final : public juce::Component
    {
    public:
        std::function<void (int midiNote, float velocity, bool down)> onNote;

        void setPadMode (bool pads) { padMode = pads; repaint(); }
        void setBaseOctave (int oct) { baseOctave = std::clamp (oct, 1, 6); repaint(); }
        void releaseAll()
        {
            if (heldNote >= 0 && onNote)
                onNote (heldNote, 0.0f, false);
            heldNote = -1;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (b, size::radiusSmall);

            if (padMode)
            {
                const float w = (b.getWidth() - 17.0f * 4.0f) / 16.0f;
                for (int i = 0; i < 16; ++i)
                {
                    const int note = 36 + i;
                    const auto r = juce::Rectangle<float> (b.getX() + 4.0f + static_cast<float> (i) * (w + 4.0f), b.getY() + 4.0f, w, b.getHeight() - 8.0f);
                    g.setColour (heldNote == note ? colour::accent : colour::control);
                    g.fillRoundedRectangle (r, 4.0f);
                    g.setColour (colour::lineStrong);
                    g.drawRoundedRectangle (r, 4.0f, 1.0f);
                    g.setColour (heldNote == note ? colour::onAccent : colour::textDim);
                    g.setFont (monoFont (type::caption));
                    g.drawText (juce::String (i + 1), r, juce::Justification::centred);
                }
                return;
            }

            // 37 chromatic keys (22 white keys, 3 octaves + top C): natural ivory/ebony polarity in dark and light Looks
            const bool lightTheme = colour::canvas.getPerceivedBrightness() > 0.5f;
            const auto whiteKeyFill = lightTheme ? juce::Colour (0xffffffff) : juce::Colour (0xffe6ebf2);
            const auto blackKeyFill = lightTheme ? juce::Colour (0xff222730) : juce::Colour (0xff151820);
            const int startNote = baseOctave * 12;
            const int whiteCount = 22;
            const float ww = b.getWidth() / static_cast<float> (whiteCount);
            int wIdx = 0;
            for (int i = 0; i < 37; ++i)
            {
                const int pc = i % 12;
                const bool black = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
                if (black) continue;
                const int note = startNote + i;
                const auto kr = juce::Rectangle<float> (b.getX() + static_cast<float> (wIdx) * ww, b.getY(), ww - 1.0f, b.getHeight());
                g.setColour (heldNote == note ? colour::accent : whiteKeyFill);
                g.fillRect (kr);
                g.setColour (colour::lineStrong);
                g.drawRect (kr, 1.0f);
                ++wIdx;
            }
            wIdx = 0;
            for (int i = 0; i < 37; ++i)
            {
                const int pc = i % 12;
                const bool black = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
                if (! black) { ++wIdx; continue; }
                const int note = startNote + i;
                const float bw = ww * 0.62f;
                const auto kr = juce::Rectangle<float> (b.getX() + static_cast<float> (wIdx) * ww - bw * 0.5f, b.getY(), bw, b.getHeight() * 0.62f);
                g.setColour (heldNote == note ? colour::accent : blackKeyFill);
                g.fillRoundedRectangle (kr, 2.0f);
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (kr, 2.0f, 1.0f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override { triggerAt (e.position); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! getLocalBounds().toFloat().contains (e.position))
            {
                releaseAll();
                return;
            }
            triggerAt (e.position);
        }
        void mouseUp (const juce::MouseEvent&) override { releaseAll(); }

    private:
        int noteAt (juce::Point<float> pt) const
        {
            const auto b = getLocalBounds().toFloat();
            if (! b.contains (pt)) return -1;
            if (padMode)
            {
                const int idx = std::clamp (static_cast<int> ((pt.x - b.getX()) / std::max (1.0f, b.getWidth()) * 16.0f), 0, 15);
                return 36 + idx;
            }
            const int startNote = baseOctave * 12;
            const float ww = b.getWidth() / 22.0f;
            if (pt.y < b.getY() + b.getHeight() * 0.62f)
            {
                int wIdx = 0;
                for (int i = 0; i < 37; ++i)
                {
                    const int pc = i % 12;
                    const bool black = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
                    if (! black) { ++wIdx; continue; }
                    const float bw = ww * 0.62f;
                    const float x0 = b.getX() + static_cast<float> (wIdx) * ww - bw * 0.5f;
                    if (pt.x >= x0 && pt.x <= x0 + bw)
                        return startNote + i;
                }
            }
            const int targetWhite = std::clamp (static_cast<int> ((pt.x - b.getX()) / ww), 0, 21);
            int wIdx = 0;
            for (int i = 0; i < 37; ++i)
            {
                const int pc = i % 12;
                const bool black = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
                if (black) continue;
                if (wIdx == targetWhite) return startNote + i;
                ++wIdx;
            }
            return -1;
        }

        void triggerAt (juce::Point<float> pt)
        {
            const int n = noteAt (pt);
            if (n == heldNote) return;
            if (heldNote >= 0 && onNote) onNote (heldNote, 0.0f, false);
            heldNote = n;
            if (heldNote >= 0 && onNote)
            {
                const float vel = std::clamp (0.35f + 0.65f * ((pt.y - static_cast<float> (getLocalBounds().getY())) / std::max (1.0f, static_cast<float> (getHeight()))), 0.25f, 1.0f);
                onNote (heldNote, vel, true);
            }
            repaint();
        }

        bool padMode = false;
        int baseOctave = 3;
        int heldNote = -1;
    };

    // =========================================================================
    // MrInstrumentEditor
    // =========================================================================

    MrInstrumentEditor::MrInstrumentEditor (Studio& s, model::Id id) : studio (s), instrumentId (id)
    {
        setWantsKeyboardFocus (true);
        setTitle ("Mr Instrument Editor");
        studio.addListener (this);

        // Header controls
        presetBox.setTitle ("Patch selector");
        presetBox.onChange = [this]
        {
            if (! refreshing && presetBox.getSelectedItemIndex() >= 0)
                selectPresetIndex (presetBox.getSelectedItemIndex());
        };
        addAndMakeVisible (presetBox);

        prevPresetBtn.onClick = [this] { stepPreset (-1); };
        nextPresetBtn.onClick = [this] { stepPreset (1); };
        playTabBtn.onClick    = [this] { setViewMode (ViewMode::play); };
        editTabBtn.onClick    = [this] { setViewMode (ViewMode::edit); };
        bankABtn.onClick      = [this] { toggleAB (false); };
        bankBBtn.onClick      = [this] { toggleAB (true); };
        copyABBtn.onClick     = [this] { copyAB (! currentState().bankBActive); };
        activeBtn.onClick     = [this] { setActiveState (activeBtn.getToggleState()); };
        auditionBtn.onClick   = [this]
        {
            releasePreviewNotes();
            heldPreviewNote = 60;
            studio.player().previewNote (instrumentId, heldPreviewNote, 0.85f, true);
            juce::Timer::callAfterDelay (350, [safe = juce::Component::SafePointer<MrInstrumentEditor> (this)]
            {
                if (safe != nullptr) safe->releasePreviewNotes();
            });
        };

        qualityBox.addItem ("Eco", 1);
        qualityBox.addItem ("Balanced", 2);
        qualityBox.addItem ("Studio", 3);
        qualityBox.onChange = [this]
        {
            if (! refreshing && qualityBox.getSelectedId() > 0)
                setQuality (static_cast<mi::QualityMode> (qualityBox.getSelectedId() - 1));
        };

        for (auto* c : std::initializer_list<juce::Component*> {
                 &prevPresetBtn, &nextPresetBtn, &playTabBtn, &editTabBtn,
                 &bankABtn, &bankBBtn, &copyABBtn, &qualityBox, &activeBtn, &auditionBtn })
            addAndMakeVisible (*c);

        // 8 Macro controls
        for (int i = 0; i < mi::macroCount; ++i)
        {
            auto mc = std::make_unique<MacroControl> (i);
            mc->onValueChange = [this, i] (float val, bool checkpoint)
            {
                commitState ([i, val] (mi::MrInstrumentState& st)
                {
                    st.macros[static_cast<size_t> (i)] = val;
                    if (! st.bankBActive) st.bankA[static_cast<size_t> (i)] = val;
                    else                  st.bankB[static_cast<size_t> (i)] = val;
                }, checkpoint);
            };
            addAndMakeVisible (*mc);
            macroControls[static_cast<size_t> (i)] = std::move (mc);
        }

        // Playable keyboard / pad strip
        keyboardStrip = std::make_unique<KeyboardStrip>();
        keyboardStrip->onNote = [this] (int note, float vel, bool down)
        {
            studio.player().previewNote (instrumentId, note, vel, down);
        };
        addAndMakeVisible (*keyboardStrip);
        octDownBtn.onClick = [this] { previewOctave = std::max (1, previewOctave - 1); keyboardStrip->setBaseOctave (previewOctave); };
        octUpBtn.onClick   = [this] { previewOctave = std::min (5, previewOctave + 1); keyboardStrip->setBaseOctave (previewOctave); };
        addAndMakeVisible (octDownBtn);
        addAndMakeVisible (octUpBtn);

        // Edit page buttons & section locks
        srcPageBtn.onClick = [this] { setEditPage (EditPage::source); };
        fxPageBtn.onClick  = [this] { setEditPage (EditPage::filterFx); };
        genPageBtn.onClick = [this] { setEditPage (EditPage::generator); };
        anaPageBtn.onClick = [this] { setEditPage (EditPage::analysis); };

        auto syncLocks = [this]
        {
            if (! refreshing)
                setSectionLock (lockPitchBtn.getToggleState(), lockFilterBtn.getToggleState(),
                                lockEnvBtn.getToggleState(), lockFxBtn.getToggleState());
        };
        lockPitchBtn.onClick  = syncLocks;
        lockFilterBtn.onClick = syncLocks;
        lockEnvBtn.onClick    = syncLocks;
        lockFxBtn.onClick     = syncLocks;

        for (auto* c : std::initializer_list<juce::Component*> {
                 &srcPageBtn, &fxPageBtn, &genPageBtn, &anaPageBtn,
                 &lockPitchBtn, &lockFilterBtn, &lockEnvBtn, &lockFxBtn })
            addChildComponent (*c);

        // Configure Edit sliders & combos
        auto setupSlider = [this] (juce::Slider& sl, double lo, double hi, double step, const juce::String& suffix,
                                   std::function<void (mi::MrInstrumentState&, float)> setter)
        {
            sl.setSliderStyle (juce::Slider::LinearHorizontal);
            sl.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
            sl.setRange (lo, hi, step);
            sl.setTextValueSuffix (suffix);
            sl.onValueChange = [this, &sl, setter = std::move (setter)]
            {
                if (! refreshing)
                    commitState ([v = static_cast<float> (sl.getValue()), &setter] (mi::MrInstrumentState& st) { setter (st, v); }, false);
            };
            sl.onDragStart = [this] { studio.checkpoint(); };
            addChildComponent (sl);
        };

        setupSlider (transposeSlider, -24.0, 24.0, 1.0, " st",  [] (auto& st, float v) { st.transposeSemitones = static_cast<int> (std::lround (v)); });
        setupSlider (tuneSlider,     -100.0, 100.0, 1.0, " ct", [] (auto& st, float v) { st.tuneCents = v; });
        setupSlider (cutoffSlider,     40.0, 20000.0, 1.0, " Hz", [] (auto& st, float v) { st.voiceCutoffHz = v; });
        setupSlider (resSlider,         0.0, 0.95, 0.01, "",    [] (auto& st, float v) { st.voiceResonance = v; });
        setupSlider (envAmtSlider,     -1.0, 1.0, 0.01, "",     [] (auto& st, float v) { st.voiceEnvAmount = v; });
        setupSlider (ampASlider,      0.001, 4.0, 0.001, " s",  [] (auto& st, float v) { st.ampAttack = v; });
        setupSlider (ampDSlider,      0.01,  5.0, 0.01, " s",   [] (auto& st, float v) { st.ampDecay = v; });
        setupSlider (ampSSlider,      0.0,   1.0, 0.01, "",     [] (auto& st, float v) { st.ampSustain = v; });
        setupSlider (ampRSlider,      0.01,  6.0, 0.01, " s",   [] (auto& st, float v) { st.ampRelease = v; });

        // 22 Post-Filter modes
        for (int i = 0; i < mi::postFilterModeCount; ++i)
            postFilterModeBox.addItem (mi::postFilterName (static_cast<mi::PostFilterMode> (i)), i + 1);
        postFilterOnBtn.onClick = [this] { if (! refreshing) commitState ([v = postFilterOnBtn.getToggleState()] (auto& st) { st.postFilterOn = v; }, true); };
        postFilterModeBox.onChange = [this] { if (! refreshing && postFilterModeBox.getSelectedId() > 0) commitState ([m = static_cast<mi::PostFilterMode> (postFilterModeBox.getSelectedId() - 1)] (auto& st) { st.postFilter = m; }, true); };
        addChildComponent (postFilterOnBtn);
        addChildComponent (postFilterModeBox);
        setupSlider (postFilterCutoffSlider, 40.0, 20000.0, 1.0, " Hz", [] (auto& st, float v) { st.postFilterCutoffHz = v; });
        setupSlider (postFilterResSlider,     0.0, 0.92, 0.01, "",      [] (auto& st, float v) { st.postFilterRes = v; });
        setupSlider (postFilterGainSlider,  -18.0, 18.0, 0.1, " dB",    [] (auto& st, float v) { st.postFilterGainDb = v; });

        // Echo
        for (int i = 0; i < 3; ++i)
            echoModeBox.addItem (mi::echoModeName (static_cast<mi::EchoMode> (i)), i + 1);
        echoOnBtn.onClick = [this] { if (! refreshing) commitState ([v = echoOnBtn.getToggleState()] (auto& st) { st.echoOn = v; }, true); };
        echoModeBox.onChange = [this] { if (! refreshing && echoModeBox.getSelectedId() > 0) commitState ([m = static_cast<mi::EchoMode> (echoModeBox.getSelectedId() - 1)] (auto& st) { st.echoMode = m; }, true); };
        addChildComponent (echoOnBtn);
        addChildComponent (echoModeBox);
        setupSlider (echoTimeSlider, 10.0, 1500.0, 1.0, " ms", [] (auto& st, float v) { st.echoTimeMs = v; });
        setupSlider (echoFbSlider,    0.0, 0.88, 0.01, "",     [] (auto& st, float v) { st.echoFeedback = v; });
        setupSlider (echoMixSlider,   0.0, 1.0, 0.01, "",      [] (auto& st, float v) { st.echoMix = v; });

        // Space
        spaceOnBtn.onClick = [this] { if (! refreshing) commitState ([v = spaceOnBtn.getToggleState()] (auto& st) { st.spaceOn = v; }, true); };
        addChildComponent (spaceOnBtn);
        setupSlider (spaceDecaySlider, 0.05, 0.96, 0.01, "", [] (auto& st, float v) { st.spaceDecay = v; });
        setupSlider (spaceSizeSlider,  0.10, 1.0,  0.01, "", [] (auto& st, float v) { st.spaceSize = v; });
        setupSlider (spaceMixSlider,   0.0,  1.0,  0.01, "", [] (auto& st, float v) { st.spaceMix = v; });

        // Dynamics
        for (int i = 0; i < 5; ++i)
            dynModeBox.addItem (mi::dynamicsModeName (static_cast<mi::DynamicsMode> (i)), i + 1);
        dynOnBtn.onClick = [this] { if (! refreshing) commitState ([v = dynOnBtn.getToggleState()] (auto& st) { st.dynamicsOn = v; }, true); };
        dynModeBox.onChange = [this] { if (! refreshing && dynModeBox.getSelectedId() > 0) commitState ([m = static_cast<mi::DynamicsMode> (dynModeBox.getSelectedId() - 1)] (auto& st) { st.dynamicsMode = m; }, true); };
        addChildComponent (dynOnBtn);
        addChildComponent (dynModeBox);
        setupSlider (dynDriveSlider,    0.0,  1.0, 0.01, "",    [] (auto& st, float v) { st.dynamicsDrive = v; });
        setupSlider (dynMixSlider,      0.0,  1.0, 0.01, "",    [] (auto& st, float v) { st.dynamicsMix = v; });
        setupSlider (outputTrimSlider, -24.0, 12.0, 0.1, " dB", [] (auto& st, float v) { st.outputTrimDb = v; });

        // Generator
        arpOnBtn.onClick = [this] { if (! refreshing) commitState ([v = arpOnBtn.getToggleState()] (auto& st) { st.arpOn = v; }, true); };
        for (int i = 0; i < 5; ++i) arpDirBox.addItem (mi::arpDirectionName (static_cast<mi::ArpDirection> (i)), i + 1);
        arpDirBox.onChange = [this] { if (! refreshing && arpDirBox.getSelectedId() > 0) commitState ([d = static_cast<mi::ArpDirection> (arpDirBox.getSelectedId() - 1)] (auto& st) { st.arpDir = d; }, true); };
        arpDivBox.addItem ("1/32", 1); arpDivBox.addItem ("1/16", 2); arpDivBox.addItem ("1/8", 3); arpDivBox.addItem ("1/4", 4);
        arpDivBox.onChange = [this] { if (! refreshing && arpDivBox.getSelectedId() > 0) commitState ([d = arpDivBox.getSelectedId() - 1] (auto& st) { st.arpDiv = d; }, true); };
        sendToPianoRollBtn.onClick = [this] { (void) sendGeneratorPatternToPianoRoll(); };
        addChildComponent (arpOnBtn);
        addChildComponent (arpDirBox);
        addChildComponent (arpDivBox);
        addChildComponent (sendToPianoRollBtn);
        setupSlider (arpGateSlider,  0.1, 1.0, 0.01, "", [] (auto& st, float v) { st.arpGate = v; });
        setupSlider (arpSwingSlider, 0.0, 0.5, 0.01, "", [] (auto& st, float v) { st.arpSwing = v; });
        setupSlider (arpOctSlider,   1.0, 4.0, 1.0,  "", [] (auto& st, float v) { st.arpOctaves = static_cast<int> (std::lround (v)); });

        refresh();
        setSize (defaultWidth, defaultHeight);
    }

    MrInstrumentEditor::~MrInstrumentEditor()
    {
        stopTimer();
        studio.player().setMrInstrumentTelemetryEnabled (instrumentId, false);
        releasePreviewNotes();
        studio.removeListener (this);
    }

    void MrInstrumentEditor::releasePreviewNotes() noexcept
    {
        if (keyboardStrip != nullptr)
            keyboardStrip->releaseAll();
        if (heldPreviewNote >= 0)
        {
            studio.player().previewNote (instrumentId, heldPreviewNote, 0.0f, false);
            heldPreviewNote = -1;
        }
    }

    void MrInstrumentEditor::focusLost (FocusChangeType) { releasePreviewNotes(); }

    void MrInstrumentEditor::visibilityChanged()
    {
        if (! isShowing())
            releasePreviewNotes();
        updateTelemetrySubscription();
    }

    void MrInstrumentEditor::updateTelemetrySubscription()
    {
        const bool wantAnalysis = isShowing() && mode == ViewMode::edit && page == EditPage::analysis;
        studio.player().setMrInstrumentTelemetryEnabled (instrumentId, wantAnalysis);
        if (wantAnalysis)
            startTimerHz (20);
        else
            stopTimer();
    }

    void MrInstrumentEditor::timerCallback()
    {
        if (! isShowing() || mode != ViewMode::edit || page != EditPage::analysis)
        {
            updateTelemetrySubscription();
            return;
        }
        lastTelemetry = studio.player().mrInstrumentTelemetry (instrumentId);
        repaint (analysisArea.toNearestInt());
    }

    bool MrInstrumentEditor::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            releasePreviewNotes();
            return true;
        }
        return false;
    }

    model::Instrument* MrInstrumentEditor::target()
    {
        return studio.project().findInstrument (instrumentId);
    }

    const model::Instrument* MrInstrumentEditor::target() const
    {
        return studio.project().findInstrument (instrumentId);
    }

    mi::MrInstrumentState MrInstrumentEditor::currentState() const
    {
        if (const auto* inst = target(); inst != nullptr && inst->mrInstrument)
            return *inst->mrInstrument;
        return mi::defaultStateForFamily ("mr.pocket");
    }

    void MrInstrumentEditor::commitState (const std::function<void (mi::MrInstrumentState&)>& edit, bool checkpoint)
    {
        auto* inst = target();
        if (inst == nullptr || inst->kind != model::InstrumentKind::mrInstrument)
            return;
        if (! inst->mrInstrument)
            inst->mrInstrument = mi::defaultStateForFamily (inst->preset);
        if (checkpoint)
            studio.checkpoint();
        edit (*inst->mrInstrument);
        mi::clampState (*inst->mrInstrument);
        studio.player().updateMrInstrumentLive (instrumentId, *inst->mrInstrument);
        studio.changed();
        refresh();
    }

    void MrInstrumentEditor::projectChanged() { refresh(); }

    void MrInstrumentEditor::setViewMode (ViewMode m)
    {
        mode = m;
        resized();
        updateTelemetrySubscription();
        repaint();
    }

    void MrInstrumentEditor::setEditPage (EditPage p)
    {
        page = p;
        resized();
        updateTelemetrySubscription();
        repaint();
    }

    void MrInstrumentEditor::selectPresetIndex (int index)
    {
        if (index < 0 || index >= static_cast<int> (familyPresets.size()))
            return;
        const auto preset = familyPresets[static_cast<size_t> (index)];
        commitState ([&preset] (mi::MrInstrumentState& st) { mi::applyPresetRespectingLocks (st, preset); }, true);
    }

    void MrInstrumentEditor::stepPreset (int delta)
    {
        if (familyPresets.empty()) return;
        const int cur = std::max (0, presetBox.getSelectedItemIndex());
        const int next = (cur + delta + static_cast<int> (familyPresets.size())) % static_cast<int> (familyPresets.size());
        selectPresetIndex (next);
    }

    void MrInstrumentEditor::toggleAB (bool useBankB)
    {
        commitState ([useBankB] (mi::MrInstrumentState& st)
        {
            if (st.bankBActive == useBankB) return;
            if (st.bankBActive) st.bankB = st.macros;
            else                st.bankA = st.macros;
            st.bankBActive = useBankB;
            st.macros = useBankB ? st.bankB : st.bankA;
        }, true);
    }

    void MrInstrumentEditor::copyAB (bool aToB)
    {
        commitState ([aToB] (mi::MrInstrumentState& st)
        {
            if (aToB) st.bankB = st.bankA;
            else      st.bankA = st.bankB;
            st.macros = st.bankBActive ? st.bankB : st.bankA;
        }, true);
    }

    void MrInstrumentEditor::setActiveState (bool on)
    {
        commitState ([on] (mi::MrInstrumentState& st) { st.active = on; }, true);
    }

    void MrInstrumentEditor::setSectionLock (bool pitch, bool filter, bool envelopes, bool fx)
    {
        commitState ([=] (mi::MrInstrumentState& st)
        {
            st.lockPitch = pitch;
            st.lockFilter = filter;
            st.lockEnvelopes = envelopes;
            st.lockFx = fx;
        }, true);
    }

    void MrInstrumentEditor::setQuality (mi::QualityMode q)
    {
        commitState ([q] (mi::MrInstrumentState& st) { st.quality = q; }, true);
    }

    bool MrInstrumentEditor::sendGeneratorPatternToPianoRoll()
    {
        auto& song = studio.project();
        auto* pat = song.findPattern (studio.selectedPattern());
        if (pat == nullptr || target() == nullptr)
            return false;
        const auto st = currentState();
        const auto* def = mi::findLeadByFamily (st.familyId);
        const bool isKit = def != nullptr && (def->editor == mi::EditorFamily::drumKit
                           || def->editor == mi::EditorFamily::percussion
                           || def->editor == mi::EditorFamily::loopSlicer);
        const double stepBeats = st.arpDiv == 0 ? 0.125 : st.arpDiv == 1 ? 0.25 : st.arpDiv == 2 ? 0.5 : 1.0;
        const int count = std::max (4, static_cast<int> (std::floor (pat->lengthBeats() / stepBeats)));

        studio.checkpoint();
        auto& list = pat->notes[instrumentId];
        static constexpr int arpChord[4] { 60, 64, 67, 71 };
        static constexpr int kitSeq[4]   { 36, 42, 38, 42 };
        for (int i = 0; i < count; ++i)
        {
            model::Note n;
            n.id = song.newId();
            n.startBeat = static_cast<double> (i) * stepBeats + ((i % 2 == 1) ? static_cast<double> (st.arpSwing) * stepBeats * 0.5 : 0.0);
            n.lengthBeats = std::max (0.05, stepBeats * static_cast<double> (st.arpGate));
            if (isKit)
                n.key = kitSeq[i % 4];
            else
            {
                const int oct = (i / 4) % std::max (1, st.arpOctaves);
                const int idx = (st.arpDir == mi::ArpDirection::down) ? (3 - (i % 4)) : (i % 4);
                n.key = std::clamp (arpChord[idx] + oct * 12 + st.transposeSemitones, 24, 108);
            }
            n.velocity = (i % 4 == 0) ? 0.90f : 0.72f;
            list.push_back (n);
        }
        studio.changed();
        studio.setMessage ("Sent " + juce::String (count) + " generated notes to Piano Roll (Ctrl+Z undoes)");
        return true;
    }

    juce::Component* MrInstrumentEditor::macroControl (int index) const
    {
        if (index < 0 || index >= mi::macroCount) return nullptr;
        return macroControls[static_cast<size_t> (index)].get();
    }

    float MrInstrumentEditor::macroValue (int index) const
    {
        if (index < 0 || index >= mi::macroCount) return 0.0f;
        return macroControls[static_cast<size_t> (index)]->getValue();
    }

    juce::String MrInstrumentEditor::macroLabelText (int index) const
    {
        if (index < 0 || index >= mi::macroCount) return {};
        return macroControls[static_cast<size_t> (index)]->getLabel();
    }

    void MrInstrumentEditor::refresh()
    {
        refreshing = true;
        const auto st = currentState();
        const auto* def = mi::findLeadByFamily (st.familyId);
        const auto accent = def != nullptr ? juce::Colour (def->colour) : colour::accent;

        familyPresets = mi::presetsForFamily (st.familyId);
        presetBox.clear (juce::dontSendNotification);
        int selIdx = 0;
        for (size_t i = 0; i < familyPresets.size(); ++i)
        {
            presetBox.addItem (juce::String::fromUTF8 (familyPresets[i].name.c_str()), static_cast<int> (i) + 1);
            if (familyPresets[i].patchId == st.patchId)
                selIdx = static_cast<int> (i);
        }
        if (! familyPresets.empty())
            presetBox.setSelectedItemIndex (selIdx, juce::dontSendNotification);

        qualityBox.setSelectedId (static_cast<int> (st.quality) + 1, juce::dontSendNotification);
        activeBtn.setToggleState (st.active, juce::dontSendNotification);
        bankABtn.setToggleState (! st.bankBActive, juce::dontSendNotification);
        bankBBtn.setToggleState (st.bankBActive, juce::dontSendNotification);
        copyABBtn.setButtonText (st.bankBActive ? "B->A" : "A->B");

        const bool isKit = def != nullptr && (def->editor == mi::EditorFamily::drumKit
                           || def->editor == mi::EditorFamily::percussion
                           || def->editor == mi::EditorFamily::loopSlicer);
        keyboardStrip->setPadMode (isKit);

        for (int i = 0; i < mi::macroCount; ++i)
        {
            const juce::String lbl = def != nullptr ? juce::String (def->macroLabels[static_cast<size_t> (i)]) : ("Macro " + juce::String (i + 1));
            const float defV = def != nullptr ? def->defaultMacros[static_cast<size_t> (i)] : 0.5f;
            auto& mc = *macroControls[static_cast<size_t> (i)];
            mc.configure (lbl, defV, accent);
            mc.setValue (st.macros[static_cast<size_t> (i)], false);
            mc.setEnabled (st.active && ! st.missingDefinition);
        }

        lockPitchBtn.setToggleState (st.lockPitch, juce::dontSendNotification);
        lockFilterBtn.setToggleState (st.lockFilter, juce::dontSendNotification);
        lockEnvBtn.setToggleState (st.lockEnvelopes, juce::dontSendNotification);
        lockFxBtn.setToggleState (st.lockFx, juce::dontSendNotification);

        transposeSlider.setValue (st.transposeSemitones, juce::dontSendNotification);
        tuneSlider.setValue (st.tuneCents, juce::dontSendNotification);
        cutoffSlider.setValue (st.voiceCutoffHz, juce::dontSendNotification);
        resSlider.setValue (st.voiceResonance, juce::dontSendNotification);
        envAmtSlider.setValue (st.voiceEnvAmount, juce::dontSendNotification);
        ampASlider.setValue (st.ampAttack, juce::dontSendNotification);
        ampDSlider.setValue (st.ampDecay, juce::dontSendNotification);
        ampSSlider.setValue (st.ampSustain, juce::dontSendNotification);
        ampRSlider.setValue (st.ampRelease, juce::dontSendNotification);

        postFilterOnBtn.setToggleState (st.postFilterOn, juce::dontSendNotification);
        postFilterModeBox.setSelectedId (static_cast<int> (st.postFilter) + 1, juce::dontSendNotification);
        postFilterCutoffSlider.setValue (st.postFilterCutoffHz, juce::dontSendNotification);
        postFilterResSlider.setValue (st.postFilterRes, juce::dontSendNotification);
        postFilterGainSlider.setValue (st.postFilterGainDb, juce::dontSendNotification);

        echoOnBtn.setToggleState (st.echoOn, juce::dontSendNotification);
        echoModeBox.setSelectedId (static_cast<int> (st.echoMode) + 1, juce::dontSendNotification);
        echoTimeSlider.setValue (st.echoTimeMs, juce::dontSendNotification);
        echoFbSlider.setValue (st.echoFeedback, juce::dontSendNotification);
        echoMixSlider.setValue (st.echoMix, juce::dontSendNotification);

        spaceOnBtn.setToggleState (st.spaceOn, juce::dontSendNotification);
        spaceDecaySlider.setValue (st.spaceDecay, juce::dontSendNotification);
        spaceSizeSlider.setValue (st.spaceSize, juce::dontSendNotification);
        spaceMixSlider.setValue (st.spaceMix, juce::dontSendNotification);

        dynOnBtn.setToggleState (st.dynamicsOn, juce::dontSendNotification);
        dynModeBox.setSelectedId (static_cast<int> (st.dynamicsMode) + 1, juce::dontSendNotification);
        dynDriveSlider.setValue (st.dynamicsDrive, juce::dontSendNotification);
        dynMixSlider.setValue (st.dynamicsMix, juce::dontSendNotification);
        outputTrimSlider.setValue (st.outputTrimDb, juce::dontSendNotification);

        arpOnBtn.setToggleState (st.arpOn, juce::dontSendNotification);
        arpDirBox.setSelectedId (static_cast<int> (st.arpDir) + 1, juce::dontSendNotification);
        arpDivBox.setSelectedId (st.arpDiv + 1, juce::dontSendNotification);
        arpGateSlider.setValue (st.arpGate, juce::dontSendNotification);
        arpSwingSlider.setValue (st.arpSwing, juce::dontSendNotification);
        arpOctSlider.setValue (st.arpOctaves, juce::dontSendNotification);

        refreshing = false;
        repaint();
    }

    void MrInstrumentEditor::resized()
    {
        auto b = getLocalBounds();
        auto hdr = b.removeFromTop (52).reduced (space::md, 10);
        hdr.removeFromLeft (200);   // title & family badge painted on left
        prevPresetBtn.setBounds (hdr.removeFromLeft (28));
        hdr.removeFromLeft (4);
        presetBox.setBounds (hdr.removeFromLeft (210));
        hdr.removeFromLeft (4);
        nextPresetBtn.setBounds (hdr.removeFromLeft (28));
        hdr.removeFromLeft (10);
        playTabBtn.setBounds (hdr.removeFromLeft (52));
        editTabBtn.setBounds (hdr.removeFromLeft (52));
        hdr.removeFromLeft (10);
        bankABtn.setBounds (hdr.removeFromLeft (28));
        bankBBtn.setBounds (hdr.removeFromLeft (28));
        copyABBtn.setBounds (hdr.removeFromLeft (46));

        activeBtn.setBounds (hdr.removeFromRight (66));
        hdr.removeFromRight (6);
        qualityBox.setBounds (hdr.removeFromRight (88));
        hdr.removeFromRight (6);
        auditionBtn.setBounds (hdr.removeFromRight (68));

        auto body = b.reduced (space::md, space::sm);
        const bool isPlay = (mode == ViewMode::play);

        // Toggle visibility cleanly
        for (auto& mc : macroControls) mc->setVisible (isPlay);
        keyboardStrip->setVisible (isPlay);
        octDownBtn.setVisible (isPlay);
        octUpBtn.setVisible (isPlay);

        const bool isEdit = ! isPlay;
        for (auto* c : std::initializer_list<juce::Component*> {
                 &srcPageBtn, &fxPageBtn, &genPageBtn, &anaPageBtn,
                 &lockPitchBtn, &lockFilterBtn, &lockEnvBtn, &lockFxBtn })
            c->setVisible (isEdit);

        const bool showSrc = isEdit && page == EditPage::source;
        const bool showFx  = isEdit && page == EditPage::filterFx;
        const bool showGen = isEdit && page == EditPage::generator;
        for (auto* c : std::initializer_list<juce::Component*> {
                 &transposeSlider, &tuneSlider, &cutoffSlider, &resSlider, &envAmtSlider,
                 &ampASlider, &ampDSlider, &ampSSlider, &ampRSlider })
            c->setVisible (showSrc);
        for (auto* c : std::initializer_list<juce::Component*> {
                 &postFilterOnBtn, &postFilterModeBox, &postFilterCutoffSlider, &postFilterResSlider, &postFilterGainSlider,
                 &echoOnBtn, &echoModeBox, &echoTimeSlider, &echoFbSlider, &echoMixSlider,
                 &spaceOnBtn, &spaceDecaySlider, &spaceSizeSlider, &spaceMixSlider,
                 &dynOnBtn, &dynModeBox, &dynDriveSlider, &dynMixSlider, &outputTrimSlider })
            c->setVisible (showFx);
        for (auto* c : std::initializer_list<juce::Component*> {
                 &arpOnBtn, &arpDirBox, &arpDivBox, &arpGateSlider, &arpSwingSlider, &arpOctSlider, &sendToPianoRollBtn })
            c->setVisible (showGen);

        if (isPlay)
        {
            auto keysBar = body.removeFromBottom (88);
            auto octCol = keysBar.removeFromLeft (44);
            octUpBtn.setBounds (octCol.removeFromTop (40).reduced (0, 2));
            octDownBtn.setBounds (octCol.removeFromTop (40).reduced (0, 2));
            keysBar.removeFromLeft (6);
            keyboardStrip->setBounds (keysBar);

            body.removeFromBottom (space::sm);
            illustrationArea = body.removeFromTop (155).toFloat();
            body.removeFromTop (space::sm);

            // 8 macros in 2 rows x 4 columns (generous spacing, zero overlap)
            const int rowH = body.getHeight() / 2;
            const int colW = body.getWidth() / 4;
            for (int i = 0; i < mi::macroCount; ++i)
            {
                const int r = i / 4;
                const int c = i % 4;
                macroControls[static_cast<size_t> (i)]->setBounds (
                    body.getX() + c * colW + 4, body.getY() + r * rowH + 2, colW - 8, rowH - 4);
            }
            return;
        }

        // Edit view layout
        auto subBar = body.removeFromTop (32);
        srcPageBtn.setBounds (subBar.removeFromLeft (106)); subBar.removeFromLeft (4);
        fxPageBtn.setBounds  (subBar.removeFromLeft (96));  subBar.removeFromLeft (4);
        genPageBtn.setBounds (subBar.removeFromLeft (96));  subBar.removeFromLeft (4);
        anaPageBtn.setBounds (subBar.removeFromLeft (90));

        lockFxBtn.setBounds     (subBar.removeFromRight (80));
        lockEnvBtn.setBounds    (subBar.removeFromRight (86));
        lockFilterBtn.setBounds (subBar.removeFromRight (92));
        lockPitchBtn.setBounds  (subBar.removeFromRight (92));
        body.removeFromTop (space::sm);

        auto placeRow = [] (juce::Rectangle<int>& col, juce::Component& comp, int h = 28)
        {
            comp.setBounds (col.removeFromTop (h).withTrimmedLeft (90));
            col.removeFromTop (6);
        };

        if (showSrc)
        {
            auto left = body.removeFromLeft (body.getWidth() / 2).reduced (8);
            auto right = body.reduced (8);
            placeRow (left, transposeSlider);
            placeRow (left, tuneSlider);
            placeRow (left, cutoffSlider);
            placeRow (left, resSlider);
            placeRow (left, envAmtSlider);
            placeRow (right, ampASlider);
            placeRow (right, ampDSlider);
            placeRow (right, ampSSlider);
            placeRow (right, ampRSlider);
        }
        else if (showFx)
        {
            auto left = body.removeFromLeft (body.getWidth() / 2).reduced (6);
            auto right = body.reduced (6);
            auto topL = left.removeFromTop (left.getHeight() / 2);
            auto botL = left;
            auto topR = right.removeFromTop (right.getHeight() / 2);
            auto botR = right;

            auto pfHdr = topL.removeFromTop (28);
            postFilterOnBtn.setBounds (pfHdr.removeFromLeft (110));
            postFilterModeBox.setBounds (pfHdr);
            topL.removeFromTop (6);
            placeRow (topL, postFilterCutoffSlider);
            placeRow (topL, postFilterResSlider);
            placeRow (topL, postFilterGainSlider);

            auto ecHdr = botL.removeFromTop (28);
            echoOnBtn.setBounds (ecHdr.removeFromLeft (90));
            echoModeBox.setBounds (ecHdr);
            botL.removeFromTop (6);
            placeRow (botL, echoTimeSlider);
            placeRow (botL, echoFbSlider);
            placeRow (botL, echoMixSlider);

            spaceOnBtn.setBounds (topR.removeFromTop (28));
            topR.removeFromTop (6);
            placeRow (topR, spaceDecaySlider);
            placeRow (topR, spaceSizeSlider);
            placeRow (topR, spaceMixSlider);

            auto dnHdr = botR.removeFromTop (28);
            dynOnBtn.setBounds (dnHdr.removeFromLeft (100));
            dynModeBox.setBounds (dnHdr);
            botR.removeFromTop (6);
            placeRow (botR, dynDriveSlider);
            placeRow (botR, dynMixSlider);
            placeRow (botR, outputTrimSlider);
        }
        else if (showGen)
        {
            auto col = body.removeFromLeft (460).reduced (8);
            arpOnBtn.setBounds (col.removeFromTop (28));
            col.removeFromTop (6);
            placeRow (col, arpDirBox);
            placeRow (col, arpDivBox);
            placeRow (col, arpGateSlider);
            placeRow (col, arpSwingSlider);
            placeRow (col, arpOctSlider);
            col.removeFromTop (10);
            sendToPianoRollBtn.setBounds (col.removeFromTop (32).removeFromLeft (230));
        }
        else
        {
            analysisArea = body.reduced (4).toFloat();
        }
    }

    void MrInstrumentEditor::drawFamilyIllustration (juce::Graphics& g, juce::Rectangle<float> area,
                                                     const mi::LeadDefinition* def) const
    {
        const auto accent = def != nullptr ? juce::Colour (def->colour) : colour::accent;
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (area, size::radius);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (area.reduced (0.5f), size::radius, 1.0f);

        const auto st = currentState();
        const auto inner = area.reduced (14.0f, 10.0f);
        auto leftInfo = inner.withWidth (240.0f);
        auto visual = inner.withTrimmedLeft (256.0f);

        g.setColour (accent);
        g.setFont (font (type::title, Weight::semibold));
        g.drawText (def != nullptr ? juce::String (def->displayName) : juce::String (st.familyId),
                    leftInfo.removeFromTop (24.0f), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        const juce::String sub = def != nullptr
            ? (juce::String (mi::editorFamilyName (def->editor)) + "  •  " + mi::rendererName (def->renderer))
            : juce::String ("Missing definition (state preserved)");
        g.drawText (sub, leftInfo.removeFromTop (20.0f), juce::Justification::centredLeft, true);

        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawFittedText (st.missingDefinition
                              ? "This song references an uninstalled instrument definition. Automation, state and routing are intact."
                              : (def != nullptr ? juce::String ("Lead: ") + def->exampleName + "\nSupporting: " + def->supportingFamilies : juce::String()),
                          leftInfo.toNearestInt(), juce::Justification::topLeft, 4);

        // Family-specific clean procedural vector artwork (distinct from measured data)
        const auto editor = def != nullptr ? def->editor : mi::EditorFamily::leadSynth;
        if (editor == mi::EditorFamily::acousticGuitar || editor == mi::EditorFamily::electricGuitar
            || editor == mi::EditorFamily::bassGuitar || editor == mi::EditorFamily::pluckedVoices)
        {
            const int strings = (editor == mi::EditorFamily::bassGuitar) ? 4 : 6;
            const float step = visual.getHeight() / static_cast<float> (strings + 1);
            for (int f = 1; f <= 8; ++f)
            {
                const float x = visual.getX() + visual.getWidth() * (static_cast<float> (f) / 9.0f);
                g.setColour (colour::hairline);
                g.drawLine (x, visual.getY() + step, x, visual.getBottom() - step, 1.0f);
            }
            for (int s = 0; s < strings; ++s)
            {
                const float y = visual.getY() + step * static_cast<float> (s + 1);
                g.setColour (accent.withAlpha (0.45f + 0.45f * (static_cast<float> (s) / static_cast<float> (strings))));
                g.drawLine (visual.getX(), y, visual.getRight(), y, 1.0f + static_cast<float> (strings - s) * 0.25f);
            }
        }
        else if (editor == mi::EditorFamily::drumKit || editor == mi::EditorFamily::percussion || editor == mi::EditorFamily::loopSlicer)
        {
            const float cx = visual.getCentreX(), cy = visual.getCentreY();
            const float r[4] { 36.0f, 26.0f, 22.0f, 20.0f };
            const float ox[4] { 0.0f, -68.0f, 68.0f, -120.0f };
            for (int i = 0; i < 4; ++i)
            {
                g.setColour (accent.withAlpha (0.20f + 0.12f * static_cast<float> (i)));
                g.fillEllipse (cx + ox[i] - r[i], cy - r[i], r[i] * 2.0f, r[i] * 2.0f);
                g.setColour (accent);
                g.drawEllipse (cx + ox[i] - r[i], cy - r[i], r[i] * 2.0f, r[i] * 2.0f, 1.5f);
            }
        }
        else
        {
            // Expressive harmonic wave / spectral contour driven by macro state
            juce::Path wave;
            const int pts = 96;
            const float harm = 1.0f + st.macros[0] * 4.0f;
            const float mod  = st.macros[1] * 1.8f;
            for (int i = 0; i <= pts; ++i)
            {
                const float u = static_cast<float> (i) / static_cast<float> (pts);
                const float env = std::sin (u * juce::MathConstants<float>::pi);
                const float yVal = std::sin (u * juce::MathConstants<float>::twoPi * harm + mod * std::sin (u * 9.0f)) * env;
                const float x = visual.getX() + u * visual.getWidth();
                const float y = visual.getCentreY() - yVal * (visual.getHeight() * 0.40f);
                if (i == 0) wave.startNewSubPath (x, y);
                else        wave.lineTo (x, y);
            }
            g.setColour (accent);
            g.strokePath (wave, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    void MrInstrumentEditor::drawAnalysisPanel (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (area, size::radius);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (area.reduced (0.5f), size::radius, 1.0f);

        auto top = area.reduced (12.0f).removeFromTop (24.0f);
        g.setColour (colour::text);
        g.setFont (monoFont (type::label));
        const float pkDb = juce::Decibels::gainToDecibels (std::max (lastTelemetry.peakL, lastTelemetry.peakR), -96.0f);
        g.drawText ("Active voices: " + juce::String (lastTelemetry.activeVoices)
                        + "   |   Steals: " + juce::String (static_cast<juce::int64> (lastTelemetry.totalSteals))
                        + "   |   State: " + (lastTelemetry.sleeping ? "Idle (sleeping)" : "Active")
                        + "   |   Peak: " + juce::String (pkDb, 1) + " dBFS",
                    top, juce::Justification::centredLeft);

        const auto scope = area.reduced (12.0f).withTrimmedTop (32.0f);
        g.setColour (colour::line);
        g.drawHorizontalLine (static_cast<int> (scope.getCentreY()), scope.getX(), scope.getRight());
        juce::Path pL, pR;
        for (int i = 0; i < dsp::mrinstruments::scopeSamples; ++i)
        {
            const float x = scope.getX() + scope.getWidth() * (static_cast<float> (i) / static_cast<float> (dsp::mrinstruments::scopeSamples - 1));
            const float yL = scope.getCentreY() - std::clamp (lastTelemetry.scopeL[static_cast<size_t> (i)], -1.0f, 1.0f) * (scope.getHeight() * 0.45f);
            const float yR = scope.getCentreY() - std::clamp (lastTelemetry.scopeR[static_cast<size_t> (i)], -1.0f, 1.0f) * (scope.getHeight() * 0.45f);
            if (i == 0) { pL.startNewSubPath (x, yL); pR.startNewSubPath (x, yR); }
            else        { pL.lineTo (x, yL);          pR.lineTo (x, yR); }
        }
        g.setColour (colour::accent);
        g.strokePath (pL, juce::PathStrokeType (1.8f));
        g.setColour (colour::accent.withAlpha (0.55f));
        g.strokePath (pR, juce::PathStrokeType (1.4f));
    }

    void MrInstrumentEditor::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto hdr = getLocalBounds().removeFromTop (52);
        g.setColour (colour::raised);
        g.fillRect (hdr);
        g.setColour (colour::hairline);
        g.fillRect (0, hdr.getBottom() - 1, getWidth(), 1);

        const auto st = currentState();
        const auto* def = mi::findLeadByFamily (st.familyId);
        const auto titleArea = hdr.reduced (space::md, 6).withWidth (192);
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        g.drawText (def != nullptr ? juce::String (def->displayName) : juce::String ("Mr Instrument"),
                    titleArea.withHeight (22), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawText (def != nullptr ? juce::String (def->ledgerId) + " • " + mi::editorFamilyName (def->editor) : juce::String ("Missing definition"),
                    titleArea.withTrimmedTop (22), juce::Justification::centredLeft, true);

        if (mode == ViewMode::play)
        {
            drawFamilyIllustration (g, illustrationArea, def);
        }
        else if (page == EditPage::source)
        {
            auto drawLbl = [&] (const juce::Component& c, const juce::String& text)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::medium));
                g.drawText (text, c.getX() - 90, c.getY(), 86, c.getHeight(), juce::Justification::centredLeft);
            };
            drawLbl (transposeSlider, "Transpose");
            drawLbl (tuneSlider,      "Fine Tune");
            drawLbl (cutoffSlider,    "Voice Cutoff");
            drawLbl (resSlider,       "Resonance");
            drawLbl (envAmtSlider,    "Filter Env");
            drawLbl (ampASlider,      "Amp Attack");
            drawLbl (ampDSlider,      "Amp Decay");
            drawLbl (ampSSlider,      "Amp Sustain");
            drawLbl (ampRSlider,      "Amp Release");
        }
        else if (page == EditPage::filterFx)
        {
            auto drawLbl = [&] (const juce::Component& c, const juce::String& text)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::medium));
                g.drawText (text, c.getX() - 90, c.getY(), 86, c.getHeight(), juce::Justification::centredLeft);
            };
            drawLbl (postFilterCutoffSlider, "Cutoff");
            drawLbl (postFilterResSlider,    "Resonance");
            drawLbl (postFilterGainSlider,   "Filter Gain");
            drawLbl (echoTimeSlider,         "Echo Time");
            drawLbl (echoFbSlider,           "Feedback");
            drawLbl (echoMixSlider,          "Echo Mix");
            drawLbl (spaceDecaySlider,       "Decay");
            drawLbl (spaceSizeSlider,        "Room Size");
            drawLbl (spaceMixSlider,         "Space Mix");
            drawLbl (dynDriveSlider,         "Drive");
            drawLbl (dynMixSlider,           "Dyn Mix");
            drawLbl (outputTrimSlider,       "Output Trim");
        }
        else if (page == EditPage::generator)
        {
            auto drawLbl = [&] (const juce::Component& c, const juce::String& text)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::medium));
                g.drawText (text, c.getX() - 90, c.getY(), 86, c.getHeight(), juce::Justification::centredLeft);
            };
            drawLbl (arpDirBox,      "Direction");
            drawLbl (arpDivBox,      "Division");
            drawLbl (arpGateSlider,  "Gate");
            drawLbl (arpSwingSlider, "Swing");
            drawLbl (arpOctSlider,   "Octaves");
        }
        else if (page == EditPage::analysis)
        {
            drawAnalysisPanel (g, analysisArea);
        }
    }
}
