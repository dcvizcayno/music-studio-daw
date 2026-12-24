#include "MrAirView.h"

#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace ma = dsp::mrAir;

    namespace
    {
        constexpr double lowHz = 500.0, highHz = 20000.0;
        constexpr float meterFloor = -66.0f, meterTop = 6.0f;
        constexpr const char* guideId = "mr-air";

        const dsp::ParamSpec& spec (int index) { return ma::specs()[static_cast<size_t> (index)]; }
    }

    // ---- Settings and pure helpers --------------------------------------------------------------------

    float MrAirView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAirDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAirView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAirDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAirView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAirDefaultScale);
        props.saveIfNeeded();
    }

    float MrAirView::linkedMove (float wanted, float a, float b) noexcept
    {
        return std::clamp (wanted, -std::min (a, b), 100.0f - std::max (a, b));
    }

    // ---- Construction ---------------------------------------------------------------------------------

    MrAirView::MrAirView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        knobLook = std::make_unique<AirKnobLook> (*this);

        constexpr std::array<const char*, ma::paramCount> tips {
            "Presence: lifts around 3 kHz, where words and picks are clear. Double-click for 0%.",
            "Air: lifts from about 8 kHz up, for breath and shimmer. Double-click for 0%.",
            "Smooth: how firmly the lift eases off when the sound is already bright. Double-click for 50%.",
            "Trim: output level, -12 to +12 dB. Double-click for 0 dB." };
        for (int i = 0; i < ma::paramCount; ++i)
        {
            const auto n = static_cast<size_t> (i);
            auto& k = knobs[n];
            k = std::make_unique<Knob> (spec (i).min, spec (i).max, spec (i).defaultValue);
            k->setLookAndFeel (knobLook.get());
            k->setRotaryParameters (juce::degreesToRadians (221.0f), juce::degreesToRadians (499.0f), true);
            k->setTitle (spec (i).name);
            k->setTooltip (tips[n]);
            k->onDragStart = [this, i] { gesture (i, true); };
            k->onDragEnd = [this, i] { gesture (i, false); };
            k->onValueChange = [this, i] { dialMoved (i); };
            addAndMakeVisible (*k);
            readouts[n] = std::make_unique<AirReadout> (*this, spec (i).name, [this, i] { return valueText (i); },
                                                         [this, i] { return juce::String (values[static_cast<size_t> (i)], i == ma::trimIndex ? 1 : 0); },
                                                         [this, i] (const juce::String& t) { commitText (i, t); });
            addAndMakeVisible (*readouts[n]);
        }

        link = std::make_unique<AirButton> (*this, "Link", "Moves Presence and Air together and keeps the distance between them");
        link->icon = tabler::Icon::lockOpen;
        link->setClickingTogglesState (true);
        match = std::make_unique<AirButton> (*this, "Match", "Listens for 3 seconds, then sets Trim so the output is as loud as the input");
        match->onClick = [this] { if (matcher.active()) stopMatch(); else startMatch(); };
        hear = std::make_unique<AirButton> (*this, "Hear added", "Plays only what Mr Air adds. Never saved, never in an export.");
        hear->icon = tabler::Icon::headphones;
        hear->onClick = [this] { setHearAdded (! hear->getToggleState()); };
        clip = std::make_unique<AirButton> (*this, "No clip", "Lights when the output reaches 0 dBFS. Click to reset.");
        clip->onClick = [this] { resetClip(); };
        help = std::make_unique<AirButton> (*this, "Help", "Open the Mr Air guide");
        help->onClick = [this] { showHelp(); };
        for (auto* b : { hear.get(), help.get(), clip.get(), link.get(), match.get() })
            addAndMakeVisible (*b);

        int order = 1;
        const std::array<juce::Component*, 13> tabOrder { hear.get(), help.get(), clip.get(), knobs[0].get(), readouts[0].get(), link.get(),
                                                          knobs[1].get(), readouts[1].get(), knobs[2].get(), readouts[2].get(),
                                                          knobs[3].get(), readouts[3].get(), match.get() };
        for (auto* c : tabOrder)
            c->setExplicitFocusOrder (order++);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrAir, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (clampScale (next)); };
        chrome->onSaveDefaultScale = [] (float next) { saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { resetDefaultScale(); };
        chrome->attachToHost();

        studio.addListener (this);
        refresh();
        showingChanged();
    }

    MrAirView::~MrAirView()
    {
        stopTimer();
        studio.removeListener (this);
        if (auto* fx = liveEffect())
            ma::setHearAdded (*fx, false);
        for (auto& k : knobs)
            k->setLookAndFeel (nullptr);
    }

    juce::Button& MrAirView::linkButton() noexcept { return *link; }
    juce::Button& MrAirView::matchButton() noexcept { return *match; }
    juce::Button& MrAirView::hearButton() noexcept { return *hear; }
    juce::Button& MrAirView::clipButton() noexcept { return *clip; }
    juce::Button& MrAirView::helpButton() noexcept { return *help; }
    juce::Rectangle<int> MrAirView::readoutBounds (int i) const { return readouts[static_cast<size_t> (i)]->getBounds(); }

    // ---- Song and engine ------------------------------------------------------------------------------

    int MrAirView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    dsp::Effect* MrAirView::liveEffect() const
    {
        // The switches this editor sets on the effect are atomics made for this.
        return const_cast<dsp::Effect*> (studio.player().builtInEffect (effectId));
    }

    void MrAirView::write (const std::vector<std::pair<int, float>>& changes, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = studio.project().findEffect (effectId))
        {
            for (const auto& [i, v] : changes)
            {
                e->params[spec (i).id] = v;
                showValue (i, v);
            }
            studio.changed();
        }
    }

    void MrAirView::gesture (int index, bool begin)
    {
        const auto tell = [&] (int i) { studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, spec (i).id, begin); };
        if (begin)
            gestureLinked = index <= ma::airIndex && link->getToggleState();
        inGesture = begin;
        gestureSaved = false;
        tell (index);
        if (gestureLinked)
            tell (1 - index);
        if (! begin)
            gestureLinked = false;
    }

    void MrAirView::dialMoved (int index)
    {
        const auto n = static_cast<size_t> (index);
        const auto wanted = static_cast<float> (knobs[n]->getValue());
        const auto save = ! inGesture || ! gestureSaved;
        gestureSaved = inGesture;
        stopMatch();
        if (index <= ma::airIndex && link->getToggleState())
        {
            const auto other = 1 - index;
            const auto m = static_cast<size_t> (other);
            const auto move = linkedMove (wanted - values[n], values[n], values[m]);
            write ({ { index, values[n] + move }, { other, values[m] + move } }, save);
        }
        else
            write ({ { index, wanted } }, save);
    }

    bool MrAirView::commitText (int index, const juce::String& typed)
    {
        const auto t = airTyped (typed);
        if (! t)
            return false;
        const auto v = std::clamp (*t, spec (index).min, spec (index).max);
        gesture (index, true);
        knobs[static_cast<size_t> (index)]->setValue (v, juce::sendNotificationSync);
        gesture (index, false);
        return true;
    }

    void MrAirView::showValue (int index, float v)
    {
        const auto n = static_cast<size_t> (index);
        knobs[n]->setValue (v, juce::dontSendNotification);
        if (std::abs (values[n] - v) < 1.0e-5f)
            return;
        values[n] = v;
        readouts[n]->repaint();
        repaint (area (12, 79, 659, 190).getSmallestIntegerContainer());
    }

    void MrAirView::refresh()
    {
        const auto* e = studio.project().findEffect (effectId);
        if (e == nullptr)
            return;
        const auto wasBypassed = std::exchange (bypassed, e->bypassed);
        for (int i = 0; i < ma::paramCount; ++i)
        {
            const auto it = e->params.find (spec (i).id);
            const auto v = it != e->params.end() && std::isfinite (it->second) ? it->second : spec (i).defaultValue;
            if (! knobs[static_cast<size_t> (i)]->isMouseButtonDown())
                showValue (i, std::clamp (v, spec (i).min, spec (i).max));
        }
        if (bypassed || wasBypassed)   // the engine is out of reach while bypassed, so also when it returns
        {
            setHearAdded (false);
            stopMatch();
        }
        hear->setEnabled (! bypassed);
        match->setEnabled (! bypassed);
        chrome->refreshFromModel();
        if (wasBypassed != bypassed)
            repaint();
    }

    void MrAirView::setHearAdded (bool on)
    {
        on = on && ! bypassed;
        if (on)
            stopMatch();
        if (auto* fx = liveEffect())
            ma::setHearAdded (*fx, on);
        hear->setToggleState (on, juce::dontSendNotification);
    }

    void MrAirView::resetClip()
    {
        if (auto* fx = liveEffect())
            ma::resetClip (*fx);
        telemetry.clipped = false;
        clip->setWarning (false);
        clip->setText ("No clip");
    }

    // ---- Match ----------------------------------------------------------------------------------------

    void MrAirView::startMatch()
    {
        auto* fx = liveEffect();
        if (bypassed || fx == nullptr)
            return;
        setHearAdded (false);
        matcher.start (*fx, studio.player().sampleRateInUse());
        match->setText ("Listening");
        match->setToggleState (true, juce::dontSendNotification);
    }

    void MrAirView::stopMatch()
    {
        matcher.stop();
        match->setText ("Match");
        match->setToggleState (false, juce::dontSendNotification);
    }

    void MrAirView::pumpMatch()
    {
        const auto state = matcher.pump (liveEffect(), studio.player().sampleRateInUse());
        if (state == LoudnessMatch::State::listening)
            return;
        stopMatch();
        if (state == LoudnessMatch::State::done)
            applyMatch (matcher.inputLufs(), matcher.outputLufs());
        else if (state == LoudnessMatch::State::gaveUp)
            studio.setMessage ("Mr Air: Match needs 3 seconds of sound. Play the song, then press Match.");
    }

    void MrAirView::applyMatch (float inputLufs, float outputLufs)
    {
        stopMatch();
        if (inputLufs <= dsp::LoudnessReading::silence || outputLufs <= dsp::LoudnessReading::silence)
        {
            studio.setMessage ("Mr Air: the sound was too quiet to match.");
            return;
        }
        const auto trim = LoudnessMatch::matchedGain (values[ma::trimIndex], inputLufs, outputLufs);
        if (std::abs (trim - values[ma::trimIndex]) < 0.05f)
        {
            studio.setMessage ("Mr Air: already matched, Trim stays at " + valueText (ma::trimIndex) + ".");
            return;
        }
        gesture (ma::trimIndex, true);
        write ({ { ma::trimIndex, trim } }, true);
        gesture (ma::trimIndex, false);
        studio.setMessage ("Mr Air: Trim set to " + valueText (ma::trimIndex) + ", so the output is as loud as the input.");
    }

    // ---- Help and keys --------------------------------------------------------------------------------

    void MrAirView::showHelp()
    {
        if (! showAirGuide (*this, guideId, "Mr Air - Help"))
            studio.setMessage ("Mr Air: the help guide is not available in this build.");
    }

    void MrAirView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrAirView::keyPressed (const juce::KeyPress& k)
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

    // ---- Live display ---------------------------------------------------------------------------------

    void MrAirView::showingChanged()
    {
        if (isShowing())
        {
            if (! isTimerRunning())
                startTimerHz (30);
            return;
        }
        if (isTimerRunning())
        {
            stopTimer();
            stopMatch();
            setHearAdded (false);
        }
    }

    void MrAirView::setPreviewTelemetry (const ma::Telemetry& t)
    {
        preview = true;
        telemetry = t;
        shownPresenceHeld = t.presenceHeld;
        shownAirHeld = t.airHeld;
        clip->setWarning (t.clipped);
        clip->setText (t.clipped ? "Clip" : "No clip");
        repaint();
    }

    void MrAirView::timerCallback()
    {
        if (! isShowing())
            return showingChanged();
        chrome->syncAutomatedValues();
        for (int i = 0; i < ma::paramCount; ++i)
            if (! knobs[static_cast<size_t> (i)]->isMouseButtonDown())
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, channel(), effectId, spec (i).id))
                    showValue (i, std::clamp (*v, spec (i).min, spec (i).max));
        if (matcher.active())
            pumpMatch();
        if (preview)
            return;

        auto* fx = liveEffect();
        auto next = fx != nullptr && ! bypassed ? ma::readTelemetry (*fx) : ma::Telemetry {};
        if (! next.hasSignal)
            next.presenceHeld = next.airHeld = 0.0f;
        if (fx != nullptr && hear->getToggleState())
            ma::setHearAdded (*fx, true);   // it runs out by itself unless renewed

        const auto glide = [calm = setup::reducedMotionEnabled()] (float& shown, float target)
        {
            const auto was = shown;
            shown += (target - shown) * (calm ? 0.06f : target > shown ? 0.5f : 0.15f);
            return std::abs (shown - was) > 0.001f;
        };
        auto liftMoved = glide (shownPresenceHeld, next.presenceHeld);
        liftMoved = glide (shownAirHeld, next.airHeld) || liftMoved;
        liftMoved = spectrum.update (bypassed ? nullptr : fx, studio.player().sampleRateInUse()) || liftMoved;
        const auto levelMoved = std::abs (next.rmsDb - telemetry.rmsDb) > 0.05f || next.hasSignal != telemetry.hasSignal
                             || std::abs (std::max (next.peakLeftDb, next.peakRightDb) - std::max (telemetry.peakLeftDb, telemetry.peakRightDb)) > 0.05f;
        telemetry = next;
        clip->setWarning (next.clipped);
        clip->setText (next.clipped ? "Clip" : "No clip");
        if (liftMoved)
            repaint (area (12, 79, 659, 190).getSmallestIntegerContainer());
        if (levelMoved)
            repaint (area (681, 79, 267, 190).getSmallestIntegerContainer());
    }

    void MrAirView::lookAndFeelChanged() { repaint(); }

    // ---- Layout ---------------------------------------------------------------------------------------

    juce::Rectangle<float> MrAirView::area (float x, float y, float w, float h) const
    {
        const auto c = chrome->contentArea (getLocalBounds(), currentScale()).toFloat();
        const auto sx = c.getWidth() / 936.0f, sy = c.getHeight() / 378.0f;
        return { c.getX() + (x - 12.0f) * sx, c.getY() + (y - 79.0f) * sy, w * sx, h * sy };
    }

    juce::Rectangle<float> MrAirView::plotArea() const
    {
        return compact() ? area (58, 136, 600, 98) : area (50, 124, 608, 120);
    }

    void MrAirView::resized()
    {
        chrome->layout (getLocalBounds(), currentScale());
        const auto small = compact();
        const auto place = [&] (juce::Component& c, float x, float y, float w, float h) { c.setBounds (area (x, y, w, h).toNearestInt()); };

        place (*hear, small ? 527.0f : 539.0f, 83, small ? 138.0f : 124.0f, small ? 50.0f : 32.0f);
        place (*help, small ? 872.0f : 877.0f, 83, small ? 70.0f : 63.0f, small ? 50.0f : 32.0f);
        place (*clip, small ? 842.0f : 862.0f, small ? 214.0f : 229.0f, small ? 100.0f : 78.0f, small ? 50.0f : 32.0f);

        constexpr std::array<float, ma::paramCount> centre { 129.0f, 465.0f, 671.0f, 855.0f };
        for (int i = 0; i < ma::paramCount; ++i)
        {
            const auto n = static_cast<size_t> (i);
            const auto half = small ? 45.0f : i < 2 ? 50.0f : 45.0f;
            const auto y = small ? 354.0f : 369.0f;
            const auto box = area (centre[n] - half, y - half, half * 2.0f, half * 2.0f);
            const auto side = juce::roundToInt (std::min (box.getWidth(), box.getHeight()));
            knobs[n]->setBounds (juce::Rectangle<int> (side, side).withCentre (box.getCentre().toInt()));
            const auto w = small ? 96.0f : 84.0f;
            const auto x = i == ma::trimIndex ? (small ? 764.0f : 773.0f) : centre[n] - w * 0.5f;
            place (*readouts[n], x, small ? 403.0f : 421.0f, i == ma::trimIndex ? (small ? 90.0f : w) : w, small ? 50.0f : 32.0f);
        }
        place (*match, small ? 857.0f : 862.0f, small ? 403.0f : 421.0f, small ? 87.0f : 78.0f, small ? 50.0f : 32.0f);
        place (*link, small ? 247.0f : 256.0f, small ? 329.0f : 348.0f, small ? 100.0f : 82.0f, small ? 50.0f : 32.0f);
    }

    // ---- Painting -------------------------------------------------------------------------------------

    juce::String MrAirView::valueText (int index) const
    {
        const auto v = values[static_cast<size_t> (index)];
        return index == ma::trimIndex ? airNumber (v, true) + " dB" : juce::String (juce::roundToInt (v)) + "%";
    }

    juce::String MrAirView::heldText() const
    {
        if (bypassed)
            return "Bypassed, no reading";
        const auto p = ma::liftDb (values[0], ma::presenceMaxDb) * shownPresenceHeld;
        const auto a = ma::liftDb (values[1], ma::airMaxDb) * shownAirHeld;
        return "Held back " + airNumber (std::max (p, a), false) + " dB";
    }

    void MrAirView::paint (juce::Graphics& g)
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
        card (area (12, 79, 659, 190));
        card (area (681, 79, 267, 190));
        card (area (12, 279, 936, 178));
        g.setColour (airEdge());
        for (const auto x : { 582.0f, 760.0f })
            g.fillRect (area (x, 280, 0, 176).withWidth (1.0f));

        paintLift (g);
        paintOutput (g);

        constexpr std::array<const char*, ma::paramCount> captions { "Forward, around 3 kHz", "Open, 8 kHz and up", "Holds back harshness", "Output level" };
        constexpr std::array<float, ma::paramCount> centre { 129.0f, 465.0f, 671.0f, 855.0f };
        for (int i = 0; i < ma::paramCount; ++i)
        {
            const auto x = centre[static_cast<size_t> (i)] - 88.0f;
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((small ? 19.0f : 14.5f) * s, 9.5f, 29.0f), Weight::semibold));
            g.drawFittedText (spec (i).name, area (x, small ? 281.0f : 284.0f, 176, small ? 28.0f : 18.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
            if (small)
                continue;
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 8.5f, 23.0f)));
            g.drawFittedText (captions[static_cast<size_t> (i)], area (x, 302, 176, 15).toNearestInt(), juce::Justification::centred, 1, 0.8f);
        }
        if (! small)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 8.5f, 23.0f)));
            g.drawFittedText ("Moves both", area (237, 383, 120, 16).toNearestInt(), juce::Justification::centred, 1, 0.8f);
        }
    }

    void MrAirView::paintLift (juce::Graphics& g)
    {
        const auto s = currentScale();
        const auto small = compact();
        const auto plot = plotArea();
        const auto maxPresence = ma::liftDb (values[0], ma::presenceMaxDb), maxAir = ma::liftDb (values[1], ma::airMaxDb);

        g.setColour (colour::text);
        g.setFont (font (std::clamp ((small ? 19.0f : 14.5f) * s, 9.5f, 29.0f), Weight::semibold));
        g.drawFittedText ("Added lift", area (24, 83, 110, small ? 50.0f : 32.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        g.setFont (font (std::clamp ((small ? 17.0f : 12.0f) * s, 9.0f, 24.0f), Weight::semibold));
        g.drawFittedText (heldText(), area (small ? 300.0f : 370.0f, 83, small ? 217.0f : 160.0f, small ? 50.0f : 32.0f).toNearestInt(), juce::Justification::centredRight, 1, 0.8f);

        if (! small)
        {
            g.setFont (font (std::clamp (11.5f * s, 8.5f, 23.0f)));
            const auto key = [&] (float x, const char* name, int kind)
            {
                const auto y = area (x, 99, 14, 0);
                if (kind == 2)
                {
                    g.setColour (colour::textDim.withAlpha (0.45f));
                    g.fillRect (y.withHeight (8.0f * s).translated (0.0f, -4.0f * s));
                }
                else
                {
                    g.setColour (kind == 0 ? colour::accent : colour::textDim);
                    const juce::Line<float> l (y.getTopLeft(), y.getTopRight());
                    constexpr float dash[] { 4.0f, 3.0f };
                    if (kind == 0) g.drawLine (l, 3.0f * s);
                    else g.drawDashedLine (l, dash, 2, 1.6f * s);
                }
                g.setColour (colour::textDim);
                g.drawText (name, area (x + 18, 83, 62, 32), juce::Justification::centredLeft, false);
            };
            key (128, "now", 0);
            key (178, "maximum", 1);
            key (259, "signal", 2);
        }

        const auto rate = std::max (8000.0, studio.player().sampleRateInUse());
        const auto xFor = [&] (double hz)
        {
            const auto t = std::log (std::max (hz, 1.0) / lowHz) / std::log (highHz / lowHz);
            return plot.getX() + static_cast<float> (t) * plot.getWidth();
        };
        constexpr int points = 97;
        std::array<double, points> most {}, now {};
        auto peak = 0.0;
        for (int i = 0; i < points; ++i)
        {
            const auto hz = std::min (lowHz * std::pow (highHz / lowHz, i / static_cast<double> (points - 1)), rate * 0.49);
            const auto n = static_cast<size_t> (i);
            most[n] = ma::Engine::responseDb (hz, rate, maxPresence, maxAir);
            now[n] = ma::Engine::responseDb (hz, rate, maxPresence * (1.0f - shownPresenceHeld), maxAir * (1.0f - shownAirHeld));
            peak = std::max (peak, most[n]);
        }
        const auto top = peak < 5.0 ? 6.0 : peak < 11.0 ? 12.0 : 18.0;
        const auto yFor = [&] (double db) { return plot.getBottom() - static_cast<float> (std::clamp (db / top, 0.0, 1.0)) * plot.getHeight(); };

        g.setFont (monoFont (std::clamp ((small ? 15.0f : 10.5f) * s, 8.0f, 21.0f)));
        const auto labelH = (small ? 24.0f : 16.0f) * s;
        for (const auto db : { 0.0, top / 3.0, top * 2.0 / 3.0 })
        {
            const auto y = yFor (db);
            g.setColour (airEdge());
            g.fillRect (plot.getX(), y - 0.5f, plot.getWidth(), 1.0f);
            g.setColour (colour::textDim);
            g.drawText ((db > 0.0 ? "+" : "") + juce::String (juce::roundToInt (db)), juce::Rectangle<float> (plot.getX() - 34.0f * s, y - labelH * 0.5f, 28.0f * s, labelH), juce::Justification::centredRight, false);
        }
        for (const auto& [hz, name] : std::initializer_list<std::pair<double, const char*>> { { 1000.0, "1k" }, { 2000.0, "2k" }, { 5000.0, "5k" }, { 10000.0, "10k" }, { 20000.0, "20k" } })
        {
            const auto x = xFor (hz);
            g.setColour (airEdge());
            g.fillRect (x - 0.5f, plot.getY(), 1.0f, plot.getHeight());
            g.setColour (colour::textDim);
            const auto w = 40.0f * s;
            g.drawText (name, juce::Rectangle<float> (hz > 15000.0 ? x - w : x - w * 0.5f, plot.getBottom() + 3.0f * s, w, labelH),
                        hz > 15000.0 ? juce::Justification::centredRight : juce::Justification::centred, false);
        }

        if (bypassed)
            return;
        spectrum.paint (g, plot, xFor, colour::textDim, 1.0f);

        const auto curve = [&] (const std::array<double, points>& v)
        {
            juce::Path p;
            for (int i = 0; i < points; ++i)
            {
                const juce::Point<float> at (plot.getX() + plot.getWidth() * static_cast<float> (i) / static_cast<float> (points - 1), yFor (v[static_cast<size_t> (i)]));
                if (i == 0) p.startNewSubPath (at);
                else p.lineTo (at);
            }
            return p;
        };
        const auto line = curve (now);
        auto fill = line;
        fill.lineTo (plot.getBottomRight());
        fill.lineTo (plot.getBottomLeft());
        fill.closeSubPath();
        g.setColour (colour::accent.withAlpha (0.22f));
        g.fillPath (fill);

        juce::Path dashed;
        const float dash[] { 5.0f * s, 4.0f * s };
        juce::PathStrokeType (std::max (1.2f, 1.7f * s)).createDashedStroke (dashed, curve (most), dash, 2);
        g.setColour (colour::textDim);
        g.fillPath (dashed);
        g.setColour (colour::accent);
        g.strokePath (line, juce::PathStrokeType (std::max (1.8f, 2.8f * s), juce::PathStrokeType::curved));
    }

    void MrAirView::paintOutput (juce::Graphics& g)
    {
        const auto s = currentScale();
        const auto small = compact();
        const auto dim = font (std::clamp ((small ? 17.0f : 11.5f) * s, 9.0f, 23.0f));
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((small ? 19.0f : 14.5f) * s, 9.5f, 29.0f), Weight::semibold));
        g.drawFittedText ("Output", area (693, 83, 80, small ? 50.0f : 32.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        g.setColour (colour::textDim);
        g.setFont (dim);
        if (! small)
            g.drawFittedText ("after Trim", area (750, 83, 90, 32).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);

        if (bypassed)
        {
            g.drawFittedText ("Bypassed, no reading", area (693, 140, 243, 50).toNearestInt(), juce::Justification::centred, 1, 0.8f);
            return;
        }

        const auto left = small ? 752.0f : 736.0f, width = small ? 104.0f : 146.0f;
        const auto xAt = [&] (float db) { return left + width * (std::clamp (db, meterFloor, meterTop) - meterFloor) / (meterTop - meterFloor); };
        if (! small)
        {
            g.setFont (monoFont (std::clamp (10.0f * s, 8.0f, 20.0f)));
            for (const auto db : { -60, -40, -20, 0 })
                g.drawText (db < 0 ? airMinus() + juce::String (-db) : "0", area (xAt (static_cast<float> (db)) - 18.0f, 124, 36, 14), juce::Justification::centred, false);
        }
        const auto bar = [&] (float y, const char* name, float db)
        {
            const auto h = small ? 28.0f : 20.0f;
            g.setColour (colour::text);
            g.setFont (dim);
            g.drawFittedText (name, area (693, y, 56, h).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            const auto track = area (left, y + 2.0f, width, h - 4.0f);
            g.setColour (colour::meterTrack);
            g.fillRect (track);
            const auto section = [&] (float from, float to, juce::Colour c)
            {
                if (db <= from)
                    return;
                const auto a = area (xAt (from), y + 2.0f, xAt (std::min (db, to)) - xAt (from), h - 4.0f);
                g.setColour (c);
                g.fillRect (a);
            };
            section (meterFloor, -12.0f, colour::meterLow);
            section (-12.0f, -1.0f, colour::meterMid);
            section (-1.0f, meterTop, colour::meterHigh);
            g.setColour (airEdge());
            g.drawRect (track, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (std::clamp ((small ? 17.0f : 12.5f) * s, 9.0f, 25.0f)));
            const auto shown = telemetry.hasSignal ? airNumber (db, true) : airMinus() + juce::String::fromUTF8 ("\xE2\x88\x9E");
            g.drawFittedText (shown, area (small ? 860.0f : 886.0f, y, small ? 80.0f : 54.0f, h).toNearestInt(), juce::Justification::centredRight, 1, 0.8f);
        };
        bar (small ? 140.0f : 142.0f, "RMS", telemetry.rmsDb);
        bar (small ? 174.0f : 170.0f, "Peak", std::max (telemetry.peakLeftDb, telemetry.peakRightDb));
        g.setColour (colour::textDim);
        g.setFont (dim);
        g.drawFittedText (hear->getToggleState() ? "Added sound only" : "dBFS", area (693, small ? 214.0f : 229.0f, 140, small ? 50.0f : 32.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
    }
}
