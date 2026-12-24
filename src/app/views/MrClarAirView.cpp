#include "MrClarAirView.h"

#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace mc = dsp::mrClarAir;

    namespace
    {
        constexpr double lowHz = 100.0, highHz = 20000.0;
        constexpr float meterFloor = -54.0f, meterTop = 6.0f;
        constexpr const char* guideId = "mr-clarair";
        constexpr std::array<const char*, 3> contourFrom { "From 800 Hz", "From 3 kHz", "Out, settings kept" };
        constexpr std::array<const char*, 4> shineFrom { "From 4.5 kHz", "From 8.5 kHz", "Around 18 kHz, gentle", "From 12 kHz, steep" };

        const dsp::ParamSpec& spec (int index) { return mc::specs()[static_cast<size_t> (index)]; }
        float tenth (float v) noexcept { return std::round (v * 10.0f) * 0.1f; }
    }

    // ---- The pad --------------------------------------------------------------------------------------

    struct MrClarAirView::Pad final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit Pad (MrClarAirView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::CrosshairCursor);
            setTitle ("Contour and Shine pad");
            setTooltip ("Right adds Shine, up deepens Contour. Arrow keys move by 0.1 dB, with Shift by 1 dB. Double-click for 0 dB.");
        }

        void paint (juce::Graphics& g) override
        {
            const auto s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto corner = std::clamp (6.0f * s, 3.0f, 11.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, corner);
            g.setColour (airEdge());
            for (const auto share : { 0.25f, 0.5f, 0.75f })
            {
                const auto t = padTravel (share, owner.fine);
                g.fillRect (r.getX() + t * r.getWidth(), r.getY(), 1.0f, r.getHeight());
                g.fillRect (r.getX(), r.getBottom() - t * r.getHeight(), r.getWidth(), 1.0f);
            }
            const auto lane = owner.lane();
            const auto cut = owner.value (mc::laneParam (lane, mc::contourCut)) >= 0.5f;
            const auto top = cut ? mc::contourCutMaxDb : mc::contourMaxDb;
            const auto x = padTravel (owner.value (mc::laneParam (lane, mc::shineAmount)) / mc::shineMaxDb, owner.fine);
            const auto y = padTravel (std::min (1.0f, owner.value (mc::laneParam (lane, mc::contourAmount)) / top), owner.fine);
            const auto dot = std::max (5.0f, 8.0f * s);
            const juce::Point<float> at (r.getX() + dot + x * (r.getWidth() - 2.0f * dot), r.getBottom() - dot - y * (r.getHeight() - 2.0f * dot));
            const auto ink = owner.bypassed ? colour::textDim : colour::accent;
            g.setColour (ink.withAlpha (0.5f));
            g.fillRect (at.x, r.getY(), 1.0f, r.getHeight());
            g.fillRect (r.getX(), at.y, r.getWidth(), 1.0f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((owner.compact() ? 16.0f : 11.5f) * s, 8.5f, 23.0f)));
            const auto text = r.reduced (6.0f * s, 3.0f * s).toNearestInt();
            g.drawText (cut ? "Contour cut" : "Contour boost", text, juce::Justification::topLeft, false);
            g.drawText ("Shine", text, juce::Justification::bottomRight, false);

            const auto ring = juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre (at);
            g.setColour (ink);
            g.fillEllipse (ring);
            g.setColour (colour::text);
            g.drawEllipse (ring.reduced (1.0f), std::max (1.5f, 2.0f * s));
            g.setColour (hasKeyboardFocus (false) ? colour::accent : airButtonEdge());
            g.drawRoundedRectangle (r, corner, hasKeyboardFocus (false) ? 2.0f : 1.0f);
        }

        juce::Point<float> travelAt (const juce::MouseEvent& e) const
        {
            const auto dot = std::max (5.0f, 8.0f * owner.currentScale());
            const auto w = static_cast<float> (getWidth()) - 2.0f * dot, h = static_cast<float> (getHeight()) - 2.0f * dot;
            return { std::clamp ((e.position.x - dot) / std::max (1.0f, w), 0.0f, 1.0f),
                     std::clamp (1.0f - (e.position.y - dot) / std::max (1.0f, h), 0.0f, 1.0f) };
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return owner.mouseDown (e.getEventRelativeTo (&owner));
            grabKeyboardFocus();
            owner.padDrag (travelAt (e), true);
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (owner.padActive)
                owner.padDrag (travelAt (e), false);
        }
        void mouseUp (const juce::MouseEvent&) override { owner.padEnd (true); }
        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.padEnd (true);
            const auto l = owner.lane();
            owner.edit ({ { mc::laneParam (l, mc::contourAmount), 0.0f }, { mc::laneParam (l, mc::shineAmount), 0.0f } });
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && owner.padActive)
            {
                owner.padEnd (false);
                return true;
            }
            const auto code = k.getKeyCode();
            const auto step = k.getModifiers().isShiftDown() ? 1.0f : 0.1f;
            const auto across = code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey;
            if (! across && code != juce::KeyPress::upKey && code != juce::KeyPress::downKey)
                return false;
            const auto up = code == juce::KeyPress::rightKey || code == juce::KeyPress::upKey;
            auto& dial = owner.knob (across ? shineDial : contourDial);
            const auto next = tenth (static_cast<float> (std::clamp (dial.getValue() + (up ? step : -step), dial.getMinimum(), dial.getMaximum())));
            owner.edit ({ { owner.indexOf (across ? shineDial : contourDial), next } });
            return true;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrClarAirView& owner;
    };

    float MrClarAirView::padShare (float travel, bool isFine) noexcept
    {
        const auto t = std::clamp (travel, 0.0f, 1.0f);
        return isFine ? t * t : t;
    }

    float MrClarAirView::padTravel (float share, bool isFine) noexcept
    {
        const auto s = std::clamp (share, 0.0f, 1.0f);
        return isFine ? std::sqrt (s) : s;
    }

    // ---- Settings -------------------------------------------------------------------------------------

    float MrClarAirView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrClarAirDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrClarAirView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrClarAirDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrClarAirView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrClarAirDefaultScale);
        props.saveIfNeeded();
    }

    // ---- Construction ---------------------------------------------------------------------------------

    void MrClarAirView::makeChoice (Choice& c, const juce::StringArray& names, const juce::StringArray& tips, const juce::String& title, std::function<void (int)> choose)
    {
        c.names = names;
        c.choose = std::move (choose);
        for (int i = 0; i < names.size(); ++i)
        {
            auto b = std::make_unique<AirButton> (*this, names[i], tips[i]);
            b->setTitle (title + ": " + names[i]);
            b->onClick = [&c, i] { c.choose (i); };
            addAndMakeVisible (*b);
            c.buttons.push_back (std::move (b));
        }
        c.menu = std::make_unique<AirButton> (*this, names[0], title + ". Click to choose.");
        c.menu->onClick = [&c]
        {
            juce::PopupMenu m;
            for (int i = 0; i < c.names.size(); ++i)
                m.addItem (i + 1, c.names[i], true, i == c.chosen);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (c.menu.get()),
                             [&c, alive = juce::Component::SafePointer<juce::Component> (c.menu.get())] (int r) { if (r > 0 && alive != nullptr) c.choose (r - 1); });
        };
        addChildComponent (*c.menu);
    }

    void MrClarAirView::showChoice (Choice& c, int index)
    {
        c.chosen = std::clamp (index, 0, c.names.size() - 1);
        for (size_t i = 0; i < c.buttons.size(); ++i)
            c.buttons[i]->setToggleState (static_cast<int> (i) == c.chosen, juce::dontSendNotification);
        c.menu->setText (c.names[c.chosen]);
    }

    MrClarAirView::MrClarAirView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        knobLook = std::make_unique<AirKnobLook> (*this);

        makeChoice (mode, { "Stereo", "Dual mono", "Mid-Side" },
                    { "One set of controls for both sides", "Separate controls for left and right", "Separate controls for the centre and the sides" },
                    "Mode", [this] (int i) { setMode (i); });
        for (int i = 0; i < 2; ++i)
        {
            auto& b = lanes[static_cast<size_t> (i)];
            b = std::make_unique<AirButton> (*this, i == 0 ? "Left" : "Right", "Shows the controls for this part of the sound");
            b->onClick = [this, i] { selectLane (i); };
            addChildComponent (*b);
        }

        constexpr std::array<const char*, dialCount> titles { "Contour", "Shine", "Input", "Output" };
        constexpr std::array<const char*, dialCount> tips {
            "Contour: how much the wide shelf adds or takes away. Double-click for 0 dB.",
            "Shine: how much top end is added. Double-click for 0 dB.",
            "Input: level before the bands, -12 to +12 dB. Double-click for 0 dB.",
            "Output: level after the bands, -12 to +12 dB. Double-click for 0 dB." };
        for (int i = 0; i < dialCount; ++i)
        {
            const auto n = static_cast<size_t> (i);
            const auto d = static_cast<Dial> (i);
            const auto& sp = spec (indexOf (d));
            auto& k = knobs[n];
            k = std::make_unique<Knob> (sp.min, sp.max, sp.defaultValue);
            k->setLookAndFeel (knobLook.get());
            k->setRotaryParameters (juce::degreesToRadians (221.0f), juce::degreesToRadians (499.0f), true);
            k->setTitle (titles[n]);
            k->setTooltip (tips[n]);
            k->onDragStart = [this, d] { tell (indexOf (d), true); };
            k->onDragEnd = [this, d] { tell (indexOf (d), false); };
            k->onValueChange = [this, d] { dialMoved (d); };
            addAndMakeVisible (*k);
            readouts[n] = std::make_unique<AirReadout> (*this, titles[n], [this, d] { return dialText (d); },
                                                        [this, d] { return juce::String (knob (d).getValue(), 1); },
                                                        [this, d] (const juce::String& t) { commitText (d, t); });
            addAndMakeVisible (*readouts[n]);
        }

        makeChoice (contourShape, { "Broad", "Upper", "Out" },
                    { "A wide shelf from about 800 Hz", "A shelf from about 3 kHz", "Contour adds nothing. Its settings are kept." },
                    "Contour", [this] (int i) { setContourShape (i); });
        makeChoice (polarity, { "Boost", "Cut" }, { "Adds up to 15 dB", "Takes away up to 7 dB" }, "Contour direction", [this] (int i) { setCut (i == 1); });
        makeChoice (shineShape, { "Crisp", "Bright", "Glass", "Breath" },
                    { "From about 4.5 kHz: words and picks", "From about 8.5 kHz: general brightness", "Around 18 kHz with a gentle slope: open and light", "From about 12 kHz with a steep slope: only the very top" },
                    "Shine", [this] (int i) { setShineShape (i); });

        const auto button = [&] (std::unique_ptr<AirButton>& b, const char* label, const char* tip, std::function<void()> click)
        {
            b = std::make_unique<AirButton> (*this, label, tip);
            b->onClick = std::move (click);
            addAndMakeVisible (*b);
        };
        button (shineSwitch, "In", "Turns Shine on or off. Its settings are kept.", [this] { setShineIn (value (mc::laneParam (lane(), mc::shineIn)) < 0.5f); });
        button (match, "Match", "Listens for 3 seconds, then sets Output so the sound is as loud as it came in", [this] { if (matcher.active()) stopMatch(); else startMatch(); });
        button (halveButton, "Halve", "Halves Contour and Shine in the part you are editing", [this] { halve(); });
        button (graphButton, "Graph", "Shows or hides the response curves and the live sound", [this] { setGraphShown (! graphShown); });
        button (fineButton, "Fine", "Gives the pad finer control at low amounts. The sound does not change.", [this] { setFine (! fine); });
        button (help, "Help", "Open the Mr ClarAir guide", [this] {
            if (! showAirGuide (*this, guideId, "Mr ClarAir - Help"))
                studio.setMessage ("Mr ClarAir: the help guide is not available in this build."); });
        button (clip, "No clip", "Lights when the input or output reaches 0 dBFS. Click to reset.", [this] {
            if (auto* fx = liveEffect())
                mc::resetClip (*fx);
            telemetry.inputClipped = telemetry.outputClipped = false;
            showClip(); });
        button (vuButton, "", "The level that reads 0 VU. It changes the reading, never the sound.", [this] { showVuMenu(); });
        pad = std::make_unique<Pad> (*this);
        addAndMakeVisible (*pad);

        int order = 1;
        const auto next = [&] (juce::Component& c) { c.setExplicitFocusOrder (order++); };
        const auto choice = [&] (Choice& c) { for (auto& b : c.buttons) next (*b); next (*c.menu); };
        choice (mode);
        for (auto& b : lanes) next (*b);
        for (auto* b : { match.get(), halveButton.get(), graphButton.get(), fineButton.get(), help.get() }) next (*b);
        next (*pad);
        choice (contourShape);
        choice (polarity);
        next (*knobs[contourDial]);
        next (*readouts[contourDial]);
        choice (shineShape);
        next (*shineSwitch);
        next (*knobs[shineDial]);
        next (*readouts[shineDial]);
        next (*clip);
        next (*vuButton);
        for (const auto d : { inputDial, outputDial })
        {
            next (*knobs[static_cast<size_t> (d)]);
            next (*readouts[static_cast<size_t> (d)]);
        }

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrClarAir, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float scale) { if (onScaleRequested) onScaleRequested (clampScale (scale)); };
        chrome->onSaveDefaultScale = [] (float scale) { saveDefaultScale (scale); };
        chrome->onResetDefaultScale = [] { resetDefaultScale(); };
        chrome->attachToHost();

        setGraphShown (true);
        setFine (true);
        setVuReference (-18);
        studio.addListener (this);
        refresh();
        showingChanged();
    }

    MrClarAirView::~MrClarAirView()
    {
        stopTimer();
        studio.removeListener (this);
        for (auto& k : knobs)
            k->setLookAndFeel (nullptr);
    }

    juce::Component& MrClarAirView::padComponent() noexcept { return *pad; }

    // ---- Song and engine ------------------------------------------------------------------------------

    int MrClarAirView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    dsp::Effect* MrClarAirView::liveEffect() const
    {
        // The clip reset this editor sends is an atomic made for this.
        return const_cast<dsp::Effect*> (studio.player().builtInEffect (effectId));
    }

    int MrClarAirView::lane() const noexcept { return value (mc::modeIndex) < 0.5f ? 0 : selectedLane; }

    int MrClarAirView::indexOf (Dial d) const noexcept
    {
        switch (d)
        {
            case contourDial: return mc::laneParam (lane(), mc::contourAmount);
            case shineDial:   return mc::laneParam (lane(), mc::shineAmount);
            case inputDial:   return mc::inputIndex;
            case outputDial:
            case dialCount:   break;
        }
        return mc::outputIndex;
    }

    juce::String MrClarAirView::laneName (int l) const
    {
        const auto m = settings().mode;
        return m == mc::Mode::stereo ? "Stereo" : m == mc::Mode::dualMono ? (l == 0 ? "Left" : "Right") : (l == 0 ? "Mid" : "Side");
    }

    void MrClarAirView::write (const std::vector<std::pair<int, float>>& changes, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = studio.project().findEffect (effectId))
        {
            for (const auto& [i, v] : changes)
            {
                e->params[spec (i).id] = v;
                values[static_cast<size_t> (i)] = v;
            }
            studio.changed();
        }
    }

    void MrClarAirView::tell (int index, bool begin)
    {
        inGesture = begin;
        gestureSaved = false;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, spec (index).id, begin);
    }

    void MrClarAirView::edit (const std::vector<std::pair<int, float>>& changes)
    {
        stopMatch();
        if (std::none_of (changes.begin(), changes.end(), [this] (const auto& c) { return std::abs (value (c.first) - c.second) > 1.0e-5f; }))
            return;
        for (const auto& c : changes)
            tell (c.first, true);
        write (changes, true);
        for (const auto& c : changes)
            tell (c.first, false);
    }

    void MrClarAirView::dialMoved (Dial d)
    {
        const auto save = ! inGesture || ! gestureSaved;
        gestureSaved = inGesture;
        stopMatch();
        write ({ { indexOf (d), static_cast<float> (knob (d).getValue()) } }, save);
    }

    bool MrClarAirView::commitText (Dial d, const juce::String& typed)
    {
        const auto t = airTyped (typed);
        if (! t)
            return false;
        // A cut reads as a negative number, so a minus sign there is not an error.
        const auto cut = d == contourDial && value (mc::laneParam (lane(), mc::contourCut)) >= 0.5f;
        const auto wanted = cut ? std::abs (*t) : *t;
        edit ({ { indexOf (d), static_cast<float> (std::clamp (static_cast<double> (wanted), knob (d).getMinimum(), knob (d).getMaximum())) } });
        return true;
    }

    void MrClarAirView::setMode (int m)
    {
        edit ({ { mc::modeIndex, static_cast<float> (std::clamp (m, 0, 2)) } });
    }

    void MrClarAirView::selectLane (int l)
    {
        if (padActive)
            padEnd (true);
        selectedLane = std::clamp (l, 0, 1);
        showLane();
    }

    void MrClarAirView::setContourShape (int shape) { edit ({ { mc::laneParam (lane(), mc::contourShape), static_cast<float> (std::clamp (shape, 0, 2)) } }); }
    void MrClarAirView::setShineShape (int shape) { edit ({ { mc::laneParam (lane(), mc::shineShape), static_cast<float> (std::clamp (shape, 0, 3)) } }); }
    void MrClarAirView::setShineIn (bool in) { edit ({ { mc::laneParam (lane(), mc::shineIn), in ? 1.0f : 0.0f } }); }

    void MrClarAirView::setCut (bool cut)
    {
        const auto direction = mc::laneParam (lane(), mc::contourCut), amount = mc::laneParam (lane(), mc::contourAmount);
        std::vector<std::pair<int, float>> changes { { direction, cut ? 1.0f : 0.0f } };
        if (cut && value (amount) > mc::contourCutMaxDb)
            changes.emplace_back (amount, mc::contourCutMaxDb);
        edit (changes);
    }

    void MrClarAirView::halve()
    {
        std::vector<std::pair<int, float>> changes;
        for (const auto offset : { mc::contourAmount, mc::shineAmount })
        {
            const auto i = mc::laneParam (lane(), offset);
            changes.emplace_back (i, tenth (value (i) * 0.5f));
        }
        edit (changes);
    }

    void MrClarAirView::setGraphShown (bool on)
    {
        graphShown = on;
        graphButton->setToggleState (on, juce::dontSendNotification);
        repaint();
    }

    void MrClarAirView::setFine (bool on)
    {
        fine = on;
        fineButton->setToggleState (on, juce::dontSendNotification);
        pad->repaint();
    }

    void MrClarAirView::setVuReference (int dbfs)
    {
        vuReference = dbfs;
        vuButton->setText ((compact() ? "" : "0 VU = ") + airMinus() + juce::String (std::abs (dbfs)));
        vuButton->setTitle ("0 VU reference, minus " + juce::String (std::abs (dbfs)) + " dBFS");
        repaint();
    }

    void MrClarAirView::showVuMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("0 VU equals");
        for (const auto db : { -24, -22, -20, -18, -17, -16, -14, -12 })
            m.addItem (-db, airMinus() + juce::String (-db) + " dBFS", true, db == vuReference);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (vuButton.get()),
                         [this, alive = juce::Component::SafePointer<juce::Component> (this)] (int r) { if (r > 0 && alive != nullptr) setVuReference (-r); });
    }

    void MrClarAirView::padDrag (juce::Point<float> travel, bool first)
    {
        const auto contour = indexOf (contourDial), shine = indexOf (shineDial);
        if (first)
        {
            padEnd (true);
            stopMatch();
            padBefore = { std::pair { contour, value (contour) }, std::pair { shine, value (shine) } };
            tell (contour, true);
            tell (shine, true);
            padActive = true;
        }
        if (! padActive)
            return;
        const auto top = static_cast<float> (knob (contourDial).getMaximum());
        const auto c = tenth (top * padShare (travel.y, fine)), s = tenth (mc::shineMaxDb * padShare (travel.x, fine));
        if (std::abs (c - value (contour)) < 0.01f && std::abs (s - value (shine)) < 0.01f)
            return;
        write ({ { contour, c }, { shine, s } }, ! gestureSaved);
        gestureSaved = true;
    }

    void MrClarAirView::padEnd (bool keep)
    {
        if (! padActive)
            return;
        padActive = false;
        if (! keep && gestureSaved)
            write ({ padBefore[0], padBefore[1] }, false);
        for (const auto& p : padBefore)
            tell (p.first, false);
        refresh();
    }

    void MrClarAirView::showValue (int index, float v)
    {
        values[static_cast<size_t> (index)] = v;
    }

    void MrClarAirView::showLane()
    {
        const auto l = lane();
        const auto separate = value (mc::modeIndex) >= 0.5f;
        const auto cut = value (mc::laneParam (l, mc::contourCut)) >= 0.5f;
        showChoice (mode, juce::roundToInt (value (mc::modeIndex)));
        showChoice (contourShape, juce::roundToInt (value (mc::laneParam (l, mc::contourShape))));
        showChoice (polarity, cut ? 1 : 0);
        showChoice (shineShape, juce::roundToInt (value (mc::laneParam (l, mc::shineShape))));
        for (int i = 0; i < 2; ++i)
        {
            auto& b = *lanes[static_cast<size_t> (i)];
            b.setVisible (separate);
            if (separate)
                b.setText (laneName (i));
            b.setToggleState (i == selectedLane, juce::dontSendNotification);
        }
        const auto in = value (mc::laneParam (l, mc::shineIn)) >= 0.5f;
        shineSwitch->setToggleState (in, juce::dontSendNotification);
        shineSwitch->setText (in ? "In" : "Out");
        shineSwitch->setTitle (in ? "Shine is in" : "Shine is out");

        auto& contour = knob (contourDial);
        const auto top = static_cast<double> (cut ? mc::contourCutMaxDb : mc::contourMaxDb);
        if (! contour.isMouseButtonDown() && ! juce::approximatelyEqual (contour.getMaximum(), top))
            contour.setRange (0.0, top, contour.getInterval());
        for (int i = 0; i < dialCount; ++i)
        {
            auto& k = *knobs[static_cast<size_t> (i)];
            if (! k.isMouseButtonDown())
                k.setValue (value (indexOf (static_cast<Dial> (i))), juce::dontSendNotification);
        }
        repaint();
    }

    void MrClarAirView::refresh()
    {
        const auto* e = studio.project().findEffect (effectId);
        if (e == nullptr)
            return;
        const auto wasBypassed = std::exchange (bypassed, e->bypassed);
        for (int i = 0; i < mc::paramCount; ++i)
        {
            const auto it = e->params.find (spec (i).id);
            const auto v = it != e->params.end() && std::isfinite (it->second) ? it->second : spec (i).defaultValue;
            showValue (i, std::clamp (v, spec (i).min, spec (i).max));
        }
        if (bypassed && ! wasBypassed)
            stopMatch();
        match->setEnabled (! bypassed);
        chrome->refreshFromModel();
        showLane();
    }

    void MrClarAirView::showClip()
    {
        const auto in = telemetry.inputClipped, out = telemetry.outputClipped;
        clip->setWarning (in || out);
        clip->setText (in && out ? "Clip both" : in ? "Clip in" : out ? "Clip out" : "No clip");
    }

    // ---- Match ----------------------------------------------------------------------------------------

    void MrClarAirView::startMatch()
    {
        auto* fx = liveEffect();
        if (bypassed || fx == nullptr)
            return;
        matcher.start (*fx, studio.player().sampleRateInUse());
        match->setText ("Listening");
        match->setToggleState (true, juce::dontSendNotification);
    }

    void MrClarAirView::stopMatch()
    {
        matcher.stop();
        match->setText ("Match");
        match->setToggleState (false, juce::dontSendNotification);
    }

    void MrClarAirView::applyMatch (float inputLufs, float outputLufs)
    {
        stopMatch();
        if (inputLufs <= dsp::LoudnessReading::silence || outputLufs <= dsp::LoudnessReading::silence)
        {
            studio.setMessage ("Mr ClarAir: the sound was too quiet to match.");
            return;
        }
        const auto gain = LoudnessMatch::matchedGain (value (mc::outputIndex), inputLufs, outputLufs);
        const auto moved = std::abs (gain - value (mc::outputIndex)) >= 0.05f;
        if (moved)
            edit ({ { mc::outputIndex, gain } });
        studio.setMessage (moved ? "Mr ClarAir: Output set to " + dialText (outputDial) + ", so the sound is as loud as it came in."
                                 : "Mr ClarAir: already matched, Output stays at " + dialText (outputDial) + ".");
    }

    // ---- Keys and live display ------------------------------------------------------------------------

    void MrClarAirView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrClarAirView::keyPressed (const juce::KeyPress& k)
    {
        if (! k.getModifiers().isCommandDown() || ! onScaleRequested)
            return false;
        const auto c = k.getTextCharacter();
        if (c == '+' || c == '=')
            onScaleRequested (clampScale (currentScale() + 0.25f));
        else if (c == '-' || c == '_')
            onScaleRequested (clampScale (currentScale() - 0.25f));
        else if (c == '0')
            onScaleRequested (defaultScale);
        else
            return false;
        return true;
    }

    void MrClarAirView::showingChanged()
    {
        if (isShowing())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else if (isTimerRunning())
        {
            stopTimer();
            stopMatch();
            padEnd (true);
        }
    }

    void MrClarAirView::setPreviewTelemetry (const mc::Telemetry& t)
    {
        preview = true;
        telemetry = t;
        showClip();
        repaint();
    }

    void MrClarAirView::timerCallback()
    {
        if (! isShowing())
            return showingChanged();
        chrome->syncAutomatedValues();
        if (! padActive && ! inGesture)
        {
            bool moved = false;
            for (int i = 0; i < mc::paramCount; ++i)
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, channel(), effectId, spec (i).id))
                {
                    const auto next = std::clamp (*v, spec (i).min, spec (i).max);
                    moved = moved || std::abs (next - value (i)) > 1.0e-4f;
                    showValue (i, next);
                }
            if (moved)
                showLane();
        }
        if (matcher.active())
        {
            const auto state = matcher.pump (liveEffect(), studio.player().sampleRateInUse());
            if (state == LoudnessMatch::State::done)
                applyMatch (matcher.inputLufs(), matcher.outputLufs());
            else if (state != LoudnessMatch::State::listening)
            {
                stopMatch();
                if (state == LoudnessMatch::State::gaveUp)
                    studio.setMessage ("Mr ClarAir: Match needs 3 seconds of sound. Play the song, then press Match.");
            }
        }
        if (preview)
            return;
        const auto* fx = liveEffect();
        const auto* heard = graphShown && ! bypassed ? fx : nullptr;
        const auto rate = studio.player().sampleRateInUse();
        const auto inMoved = soundIn.update (heard, rate), outMoved = soundOut.update (heard, rate);
        if (inMoved || outMoved)
            repaint ((compact() ? area (12, 135, 594, 134) : area (12, 121, 594, 156)).getSmallestIntegerContainer());
        const auto next = fx != nullptr && ! bypassed ? mc::readTelemetry (*fx) : mc::Telemetry {};
        const auto far = [] (float a, float b) { return std::abs (a - b) > 0.05f; };
        const auto moved = far (next.vuDb, telemetry.vuDb) || far (next.inputPeakDb[0], telemetry.inputPeakDb[0]) || far (next.inputPeakDb[1], telemetry.inputPeakDb[1])
                        || far (next.outputPeakDb[0], telemetry.outputPeakDb[0]) || far (next.outputPeakDb[1], telemetry.outputPeakDb[1]);
        telemetry = next;
        showClip();
        if (moved)
            repaint (levelArea().getSmallestIntegerContainer());
    }

    // ---- Layout ---------------------------------------------------------------------------------------

    juce::Rectangle<float> MrClarAirView::area (float x, float y, float w, float h) const
    {
        const auto c = chrome->contentArea (getLocalBounds(), currentScale()).toFloat();
        const auto sx = c.getWidth() / 936.0f, sy = c.getHeight() / 378.0f;
        return { c.getX() + (x - 12.0f) * sx, c.getY() + (y - 79.0f) * sy, w * sx, h * sy };
    }

    juce::Rectangle<float> MrClarAirView::levelArea() const { return compact() ? area (606, 275, 192, 126) : area (606, 287, 196, 126); }

    void MrClarAirView::resized()
    {
        chrome->layout (getLocalBounds(), currentScale());
        const auto small = compact();
        const auto place = [&] (juce::Component& c, float x, float y, float w, float h) { c.setBounds (area (x, y, w, h).toNearestInt()); };
        const auto square = [&] (Dial d, float cx, float cy, float side)
        {
            const auto box = area (cx - side * 0.5f, cy - side * 0.5f, side, side);
            const auto n = juce::roundToInt (std::min (box.getWidth(), box.getHeight()));
            knob (d).setBounds (juce::Rectangle<int> (n, n).withCentre (box.getCentre().toInt()));
        };
        for (auto* c : { &mode, &contourShape, &polarity, &shineShape })
        {
            c->menu->setVisible (small);
            for (auto& b : c->buttons)
                b->setVisible (! small);
        }
        const auto run = [&] (std::initializer_list<std::pair<juce::Component*, float>> list, float x, float y, float h)
        {
            for (const auto& [c, w] : list)
            {
                place (*c, x, y, w, h);
                x += w + (small ? 6.0f : 4.0f);
            }
        };
        const auto seg = [] (Choice& c, size_t i) { return static_cast<juce::Component*> (c.buttons[i].get()); };
        if (small)
        {
            place (*mode.menu, 12, 81, 132, 50);
            run ({ { lanes[0].get(), 74.0f }, { lanes[1].get(), 74.0f } }, 152, 81, 50);
            run ({ { match.get(), 100.0f }, { halveButton.get(), 86.0f }, { graphButton.get(), 86.0f }, { fineButton.get(), 72.0f }, { help.get(), 72.0f } }, 508, 81, 50);
            place (*pad, 616, 139, 330, 126);
            square (contourDial, 70, 352, 92);
            square (shineDial, 366, 352, 92);
            place (*readouts[contourDial], 20, 403, 100, 50);
            place (*readouts[shineDial], 316, 403, 100, 50);
            place (*contourShape.menu, 134, 306, 154, 50);
            place (*polarity.menu, 134, 403, 154, 50);
            place (*shineShape.menu, 430, 306, 154, 50);
            place (*shineSwitch, 430, 403, 154, 50);
            place (*clip, 612, 403, 96, 50);
            place (*vuButton, 714, 403, 76, 50);
            square (inputDial, 834, 352, 72);
            square (outputDial, 908, 352, 72);
            place (*readouts[inputDial], 798, 403, 70, 50);
            place (*readouts[outputDial], 874, 403, 70, 50);
        }
        else
        {
            run ({ { seg (mode, 0), 66.0f }, { seg (mode, 1), 86.0f }, { seg (mode, 2), 76.0f } }, 12, 83, 32);
            run ({ { lanes[0].get(), 62.0f }, { lanes[1].get(), 62.0f } }, 264, 83, 32);
            run ({ { match.get(), 82.0f }, { halveButton.get(), 64.0f }, { graphButton.get(), 66.0f }, { fineButton.get(), 58.0f }, { help.get(), 60.0f } }, 602, 83, 32);
            place (*pad, 624, 129, 314, 140);
            square (contourDial, 76, 361, 100);
            square (shineDial, 372, 361, 100);
            place (*readouts[contourDial], 34, 417, 84, 32);
            place (*readouts[shineDial], 330, 417, 84, 32);
            run ({ { seg (contourShape, 0), 50.0f }, { seg (contourShape, 1), 50.0f }, { seg (contourShape, 2), 46.0f } }, 138, 311, 32);
            run ({ { seg (polarity, 0), 75.0f }, { seg (polarity, 1), 75.0f } }, 138, 349, 32);
            run ({ { seg (shineShape, 0), 75.0f }, { seg (shineShape, 1), 75.0f } }, 434, 311, 32);
            run ({ { seg (shineShape, 2), 75.0f }, { seg (shineShape, 3), 75.0f } }, 434, 349, 32);
            place (*shineSwitch, 434, 417, 75, 32);
            place (*clip, 614, 417, 78, 32);
            place (*vuButton, 698, 417, 102, 32);
            square (inputDial, 842, 361, 68);
            square (outputDial, 911, 361, 68);
            place (*readouts[inputDial], 809, 417, 65, 32);
            place (*readouts[outputDial], 878, 417, 65, 32);
        }
        setVuReference (vuReference);
    }

    // ---- Painting -------------------------------------------------------------------------------------

    juce::String MrClarAirView::dialText (Dial d) const
    {
        if (d == contourDial)
        {
            auto l = settings().lanes[static_cast<size_t> (lane())];
            if (l.contour == mc::Contour::out)
                l.contour = mc::Contour::upper;   // still show what is stored
            return airNumber (l.playedContourDb(), true) + " dB";
        }
        return airNumber (value (indexOf (d)), true) + " dB";
    }

    juce::String MrClarAirView::contourCaption() const
    {
        const auto l = settings().lanes[static_cast<size_t> (lane())];
        if (l.contour != mc::Contour::out && l.contourCut && l.contourDb > mc::contourCutMaxDb + 0.05f)
            return "Stored " + juce::String (l.contourDb, 1) + ", Cut stops at 7";
        return contourFrom[static_cast<size_t> (l.contour)];
    }

    juce::String MrClarAirView::vuText() const
    {
        const auto v = telemetry.vuDb - static_cast<float> (vuReference);
        return bypassed ? juce::String ("Bypassed, no reading") : telemetry.vuDb < -90.0f ? airMinus() + juce::String::fromUTF8 ("\xE2\x88\x9E") + " VU" : airNumber (v, true) + " VU";
    }

    double MrClarAirView::shownResponseDb (double hz) const
    {
        if (bypassed)
            return 0.0;
        return mc::responseAt (settings().lanes[static_cast<size_t> (lane())], hz, std::max (8000.0, studio.player().sampleRateInUse())).sumDb;
    }

    void MrClarAirView::paint (juce::Graphics& g)
    {
        const auto s = currentScale();
        const auto small = compact();
        chrome->paint (g, getLocalBounds(), s, true);

        const auto card = [&] (juce::Rectangle<float> r)
        {
            const auto corner = std::clamp (9.0f * s, 5.0f, 16.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, corner);
            g.setColour (airEdge());
            g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        };
        const auto upperY = small ? 135.0f : 121.0f, upperH = small ? 134.0f : 156.0f;
        const auto lowerY = small ? 273.0f : 285.0f, lowerH = 457.0f - lowerY;
        card (area (12, upperY, 594, upperH));
        card (area (612, upperY, 336, upperH));
        card (area (12, lowerY, 288, lowerH));
        card (area (308, lowerY, 288, lowerH));
        card (area (604, lowerY, 344, lowerH));

        paintGraph (g);
        paintLevels (g);

        const auto heading = [&] (const juce::String& t, float x, float w, juce::Justification j)
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((small ? 19.0f : 14.5f) * s, 9.5f, 29.0f), Weight::semibold));
            g.drawFittedText (t, area (x, lowerY + 3.0f, w, small ? 27.0f : 20.0f).toNearestInt(), j, 1, 0.8f);
        };
        const auto separate = value (mc::modeIndex) >= 0.5f;
        const auto who = separate ? ", " + laneName (lane()) : juce::String();
        heading ("Contour" + who, 24, 264, juce::Justification::centredLeft);
        heading ("Shine" + who, 320, 264, juce::Justification::centredLeft);
        heading ("Input", small ? 798.0f : 808.0f, 68, juce::Justification::centred);
        heading ("Output", small ? 874.0f : 877.0f, 68, juce::Justification::centred);
        if (small)
            return;
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.5f * s, 8.5f, 23.0f)));
        const auto l = settings().lanes[static_cast<size_t> (lane())];
        g.drawFittedText (contourCaption(), area (138, 388, 156, 18).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        g.drawFittedText (shineFrom[static_cast<size_t> (l.shine)], area (434, 388, 156, 18).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
    }

    void MrClarAirView::paintGraph (juce::Graphics& g)
    {
        const auto s = currentScale();
        const auto small = compact();
        const auto plot = small ? area (54, 143, 540, 94) : area (54, 149, 540, 103);
        const auto l = settings().lanes[static_cast<size_t> (lane())];
        const auto separate = value (mc::modeIndex) >= 0.5f;

        if (! small)
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.5f * s, 9.5f, 29.0f), Weight::semibold));
            g.drawFittedText (separate ? "Response, " + laneName (lane()) : juce::String ("Response"), area (24, 125, 180, 20).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        }
        if (! graphShown)
        {
            const auto contour = l.contour == mc::Contour::out ? juce::String ("Contour out")
                                                              : "Contour " + contourShape.names[static_cast<int> (l.contour)] + " " + airNumber (l.playedContourDb(), true) + " dB";
            const auto shine = l.shineIn ? "Shine " + shineShape.names[static_cast<int> (l.shine)] + " " + airNumber (l.playedShineDb(), true) + " dB" : juce::String ("Shine out");
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((small ? 18.0f : 13.5f) * s, 9.0f, 27.0f)));
            g.drawFittedText (contour + "\n" + shine, plot.toNearestInt(), juce::Justification::centred, 2, 0.8f);
            return;
        }

        const float dash[] { 6.0f * s, 4.0f * s };
        const float dots[] { 2.0f * s, 3.0f * s };
        if (! small)
        {
            g.setFont (font (std::clamp (11.5f * s, 8.5f, 23.0f)));
            const auto key = [&] (float x, const char* name, int kind)
            {
                const auto a = area (x, 135, 18, 0);
                const juce::Line<float> line (a.getTopLeft(), a.getTopRight());
                g.setColour (kind == 2 ? colour::accent : colour::textDim);
                if (kind == 2) g.drawLine (line, 3.0f * s);
                else g.drawDashedLine (line, kind == 0 ? dash : dots, 2, 1.8f * s);
                g.setColour (colour::textDim);
                g.drawText (name, area (x + 23, 125, 60, 20), juce::Justification::centredLeft, false);
            };
            const auto in = area (176, 135, 18, 0);
            g.setColour (colour::textDim.withMultipliedAlpha (0.85f));
            g.fillRect (in.getX(), in.getY() - 0.5f * s, in.getWidth(), std::max (1.0f, 1.2f * s));
            g.setColour (colour::textDim.withMultipliedAlpha (0.55f));
            g.fillRect (area (262, 131, 18, 8));
            g.setColour (colour::textDim);
            g.drawText ("Sound in", area (199, 125, 60, 20), juce::Justification::centredLeft, false);
            g.drawText ("Sound out", area (285, 125, 66, 20), juce::Justification::centredLeft, false);
            key (368, "Contour", 0);
            key (448, "Shine", 1);
            key (516, "Together", 2);
        }

        const auto rate = std::max (8000.0, studio.player().sampleRateInUse());
        constexpr int points = 121;
        struct Curves { std::array<double, points> contour {}, shine {}, sum {}; };
        const auto measure = [&] (const mc::Lane& lane_)
        {
            Curves c;
            for (int i = 0; i < points; ++i)
            {
                const auto n = static_cast<size_t> (i);
                const auto r = mc::responseAt (lane_, std::min (lowHz * std::pow (highHz / lowHz, i / static_cast<double> (points - 1)), 0.49 * rate), rate);
                c.contour[n] = r.contourDb;
                c.shine[n] = r.shineDb;
                c.sum[n] = r.sumDb;
            }
            return c;
        };
        const auto now = measure (l);
        const auto high = std::max ({ *std::max_element (now.sum.begin(), now.sum.end()), *std::max_element (now.contour.begin(), now.contour.end()), *std::max_element (now.shine.begin(), now.shine.end()) });
        const auto low = std::min (*std::min_element (now.sum.begin(), now.sum.end()), *std::min_element (now.contour.begin(), now.contour.end()));
        const auto step = high > 11.5 ? 6.0 : 3.0;
        const auto top = std::max (6.0, std::ceil ((high + 0.3) / step) * step), bottom = low < -2.8 ? -9.0 : -3.0;
        const auto yFor = [&] (double db) { return plot.getBottom() - static_cast<float> ((std::clamp (db, bottom, top) - bottom) / (top - bottom)) * plot.getHeight(); };
        const auto xFor = [&] (double hz) { return plot.getX() + static_cast<float> (std::log (hz / lowHz) / std::log (highHz / lowHz)) * plot.getWidth(); };

        g.setFont (monoFont (std::clamp ((small ? 15.0f : 10.5f) * s, 8.0f, 21.0f)));
        const auto labelH = (small ? 22.0f : 14.0f) * s;
        const auto every = small ? 6.0 : step;
        for (auto db = std::ceil (bottom / every) * every; db <= top + 0.01; db += every)
        {
            const auto y = yFor (db);
            g.setColour (std::abs (db) < 0.01 ? airEdge().interpolatedWith (colour::text, 0.25f) : airEdge());
            g.fillRect (plot.getX(), y - 0.5f, plot.getWidth(), 1.0f);
            g.setColour (colour::textDim);
            const auto n = juce::roundToInt (db);
            g.drawText (n < 0 ? airMinus() + juce::String (-n) : n > 0 ? "+" + juce::String (n) : juce::String ("0"),
                        juce::Rectangle<float> (plot.getX() - 36.0f * s, y - labelH * 0.5f, 30.0f * s, labelH), juce::Justification::centredRight, false);
        }
        for (const auto& [hz, name] : std::initializer_list<std::pair<double, const char*>> { { 100.0, "100" }, { 500.0, "500" }, { 1000.0, "1k" }, { 2000.0, "2k" }, { 5000.0, "5k" }, { 10000.0, "10k" }, { 20000.0, "20k" } })
        {
            const auto x = xFor (hz);
            g.setColour (airEdge());
            g.fillRect (x - 0.5f, plot.getY(), 1.0f, plot.getHeight());
            g.setColour (colour::textDim);
            const auto w = 44.0f * s;
            g.drawText (name, juce::Rectangle<float> (hz > 15000.0 ? x - w : hz < 150.0 ? x : x - w * 0.5f, plot.getBottom() + 3.0f * s, w, labelH),
                        hz > 15000.0 ? juce::Justification::centredRight : hz < 150.0 ? juce::Justification::centredLeft : juce::Justification::centred, false);
        }

        soundOut.paint (g, plot, xFor, colour::textDim, std::max (0.8f, 1.0f * s));
        soundIn.paint (g, plot, xFor, colour::textDim, std::max (0.8f, 1.0f * s), false);

        const auto curve = [&] (const std::array<double, points>& v)
        {
            juce::Path p;
            for (int i = 0; i < points; ++i)
            {
                const juce::Point<float> at (plot.getX() + plot.getWidth() * static_cast<float> (i) / static_cast<float> (points - 1), yFor (bypassed ? 0.0 : v[static_cast<size_t> (i)]));
                if (i == 0) p.startNewSubPath (at);
                else p.lineTo (at);
            }
            return p;
        };
        if (bypassed)
        {
            g.setColour (colour::textDim);
            g.strokePath (curve (now.sum), juce::PathStrokeType (std::max (1.8f, 2.8f * s)));
            g.setFont (font (std::clamp ((small ? 17.0f : 12.0f) * s, 9.0f, 24.0f)));
            g.drawText ("Bypassed", plot.reduced (8.0f * s, 4.0f * s), juce::Justification::topRight, false);
            return;
        }
        const auto thin = [&] (const std::array<double, points>& v, const float* pattern)
        {
            juce::Path p;
            juce::PathStrokeType (std::max (1.2f, 1.8f * s)).createDashedStroke (p, curve (v), pattern, 2);
            g.setColour (colour::textDim);
            g.fillPath (p);
        };
        const auto line = curve (now.sum);
        auto fill = line;
        fill.lineTo (plot.getRight(), yFor (0.0));
        fill.lineTo (plot.getX(), yFor (0.0));
        fill.closeSubPath();
        g.setColour (colour::accent.withAlpha (0.20f));
        g.fillPath (fill);
        if (std::abs (l.playedContourDb()) > 0.0f)
            thin (now.contour, dash);
        if (l.playedShineDb() > 0.0f)
            thin (now.shine, dots);
        g.setColour (colour::accent);
        g.strokePath (line, juce::PathStrokeType (std::max (1.8f, 2.8f * s), juce::PathStrokeType::curved));
    }

    void MrClarAirView::paintLevels (juce::Graphics& g)
    {
        const auto s = currentScale();
        const auto small = compact();
        const auto labels = font (std::clamp ((small ? 16.0f : 11.5f) * s, 8.5f, 23.0f));
        if (! small)
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.5f * s, 9.5f, 29.0f), Weight::semibold));
            g.drawFittedText ("Levels", area (616, 288, 90, 20).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            g.setColour (colour::textDim);
            g.setFont (labels);
            g.drawFittedText ("peak dBFS", area (706, 288, 94, 20).toNearestInt(), juce::Justification::centredRight, 1, 0.8f);
        }
        if (bypassed)
        {
            g.setColour (colour::textDim);
            g.setFont (labels);
            g.drawFittedText ("Bypassed, no reading", area (614, 320, 180, 50).toNearestInt(), juce::Justification::centred, 2, 0.8f);
            return;
        }
        const auto left = small ? 660.0f : 654.0f, width = small ? 130.0f : 100.0f;
        const auto xAt = [&] (float db) { return left + width * (std::clamp (db, meterFloor, meterTop) - meterFloor) / (meterTop - meterFloor); };
        const auto bar = [&] (float y, const char* name, float db)
        {
            const auto h = small ? 22.0f : 16.0f;
            g.setColour (colour::text);
            g.setFont (labels);
            g.drawFittedText (name, area (614, y, small ? 44.0f : 38.0f, h).toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
            const auto track = area (left, y + 3.0f, width, h - 6.0f);
            g.setColour (colour::meterTrack);
            g.fillRect (track);
            const auto section = [&] (float from, float to, juce::Colour c)
            {
                if (db <= from)
                    return;
                g.setColour (c);
                g.fillRect (area (xAt (from), y + 3.0f, xAt (std::min (db, to)) - xAt (from), h - 6.0f));
            };
            section (meterFloor, -12.0f, colour::meterLow);
            section (-12.0f, -1.0f, colour::meterMid);
            section (-1.0f, meterTop, colour::meterHigh);
            g.setColour (airEdge());
            g.drawRect (track, 1.0f);
            if (small)
                return;
            g.setColour (colour::text);
            g.setFont (monoFont (std::clamp (11.5f * s, 8.5f, 23.0f)));
            g.drawFittedText (db < -90.0f ? airMinus() + juce::String::fromUTF8 ("\xE2\x88\x9E") : airNumber (db, true), area (756, y, 45, h).toNearestInt(), juce::Justification::centredRight, 1, 0.75f);
        };
        const auto first = small ? 281.0f : 310.0f, gap = small ? 23.0f : 19.0f;
        bar (first, "In L", telemetry.inputPeakDb[0]);
        bar (first + gap, "In R", telemetry.inputPeakDb[1]);
        bar (first + gap * 2.0f, "Out L", telemetry.outputPeakDb[0]);
        bar (first + gap * 3.0f, "Out R", telemetry.outputPeakDb[1]);
        g.setColour (colour::text);
        g.setFont (monoFont (std::clamp ((small ? 17.0f : 13.0f) * s, 9.0f, 26.0f)));
        g.drawFittedText (vuText(), area (614, small ? 375.0f : 390.0f, small ? 176.0f : 186.0f, small ? 25.0f : 22.0f).toNearestInt(), juce::Justification::centredRight, 1, 0.8f);
        if (! small)
        {
            g.setColour (colour::textDim);
            g.setFont (labels);
            g.drawFittedText ("Output average", area (614, 390, 100, 22).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        }
    }
}
