#include "ControlRoomDialog.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        class ControlRoomWindow final : public juce::DialogWindow
        {
        public:
            explicit ControlRoomWindow (Studio& studio)
                : juce::DialogWindow ("Control Room / Monitor Bus", colour::canvas, true)
            {
                setUsingNativeTitleBar (true);
                setResizable (true, true);
                setResizeLimits (640, 520, 960, 740);
                setContentOwned (new ControlRoomDialog (studio, [this] { closeButtonPressed(); }), true);
                centreWithSize (700, 560);
                setVisible (true);
            }

            void closeButtonPressed() override { delete this; }
        };

        void styleToggleButton (juce::TextButton& b, bool on, juce::Colour activeColour)
        {
            b.setToggleState (on, juce::dontSendNotification);
            b.setColour (juce::TextButton::buttonOnColourId, activeColour);
            b.setColour (juce::TextButton::textColourOnId, colour::onAccent);
        }
    }

    void ControlRoomDialog::open (Studio& studio)
    {
        new ControlRoomWindow (studio);
    }

    ControlRoomDialog::ControlRoomDialog (Studio& s, std::function<void()> onClose)
        : studio (s), closeCallback (std::move (onClose))
    {
        enableToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        enableToggle.onClick = [this] { state.enabled = enableToggle.getToggleState(); pushToStudio(); };
        addAndMakeVisible (enableToggle);

        for (auto* h : { &speakerHeading, &eqHeading, &cueHeading })
        {
            h->setFont (font (type::caption, Weight::semibold));
            h->setColour (juce::Label::textColourId, colour::textFaint);
            addAndMakeVisible (*h);
        }
        for (auto* l : { &levelLabel, &spkPairLabel, &spkTrimLabel, &lowLabel, &midLabel, &highLabel })
        {
            l->setFont (font (type::label, Weight::medium));
            l->setColour (juce::Label::textColourId, colour::textDim);
            addAndMakeVisible (*l);
        }
        for (auto* r : { &levelReadout, &spkTrimReadout, &lowReadout, &midReadout, &highReadout, &cueLevelReadout })
        {
            r->setFont (monoFont (type::caption));
            r->setColour (juce::Label::textColourId, colour::text);
            addAndMakeVisible (*r);
        }

        auto configSlider = [this] (juce::Slider& sl, double lo, double hi, double step, double def,
                                    std::function<void()> onChange)
        {
            sl.setSliderStyle (juce::Slider::LinearHorizontal);
            sl.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            sl.setRange (lo, hi, step);
            sl.setDoubleClickReturnValue (true, def);
            sl.onValueChange = std::move (onChange);
            addAndMakeVisible (sl);
        };

        configSlider (levelSlider, -60.0, 6.0, 0.1, 0.0, [this]
        {
            state.monitorLevelDb = static_cast<float> (levelSlider.getValue());
            pushToStudio();
        });

        auto wireToggleBtn = [this] (juce::TextButton& b, bool& flag)
        {
            b.setClickingTogglesState (false);
            b.onClick = [this, &flag] { flag = ! flag; pushToStudio(); };
            addAndMakeVisible (b);
        };
        wireToggleBtn (dimButton, state.dim);
        wireToggleBtn (muteButton, state.mute);
        wireToggleBtn (monoButton, state.mono);
        wireToggleBtn (swapButton, state.swapLR);
        wireToggleBtn (diffButton, state.invertLeft);

        for (int i = 0; i < 3; ++i)
        {
            spkButtons[i].onClick = [this, i]
            {
                state.activeSpeaker = i;
                spkPairBox.setSelectedId (state.speakers[static_cast<size_t> (i)].outputPair + 1, juce::dontSendNotification);
                spkTrimSlider.setValue (state.speakers[static_cast<size_t> (i)].trimDb, juce::dontSendNotification);
                pushToStudio();
            };
            addAndMakeVisible (spkButtons[i]);
        }

        spkPairBox.onChange = [this]
        {
            const int spk = std::clamp (state.activeSpeaker, 0, 2);
            state.speakers[static_cast<size_t> (spk)].outputPair = std::max (0, spkPairBox.getSelectedId() - 1);
            pushToStudio();
        };
        addAndMakeVisible (spkPairBox);

        configSlider (spkTrimSlider, -18.0, 12.0, 0.1, 0.0, [this]
        {
            const int spk = std::clamp (state.activeSpeaker, 0, 2);
            state.speakers[static_cast<size_t> (spk)].trimDb = static_cast<float> (spkTrimSlider.getValue());
            pushToStudio();
        });

        eqEnableToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        eqEnableToggle.onClick = [this] { state.roomEqEnabled = eqEnableToggle.getToggleState(); pushToStudio(); };
        addAndMakeVisible (eqEnableToggle);

        eqFlatButton.onClick = [this]
        {
            state.lowGainDb = 0.0f;
            state.midGainDb = 0.0f;
            state.highGainDb = 0.0f;
            lowGainSlider.setValue (0.0, juce::dontSendNotification);
            midGainSlider.setValue (0.0, juce::dontSendNotification);
            highGainSlider.setValue (0.0, juce::dontSendNotification);
            pushToStudio();
        };
        addAndMakeVisible (eqFlatButton);

        configSlider (lowFreqSlider, 30.0, 350.0, 1.0, 100.0, [this] { state.lowFreqHz = static_cast<float> (lowFreqSlider.getValue()); pushToStudio(); });
        configSlider (lowGainSlider, -12.0, 12.0, 0.1, 0.0, [this] { state.lowGainDb = static_cast<float> (lowGainSlider.getValue()); pushToStudio(); });
        configSlider (midFreqSlider, 200.0, 5000.0, 5.0, 600.0, [this] { state.midFreqHz = static_cast<float> (midFreqSlider.getValue()); pushToStudio(); });
        configSlider (midGainSlider, -12.0, 12.0, 0.1, 0.0, [this] { state.midGainDb = static_cast<float> (midGainSlider.getValue()); pushToStudio(); });
        configSlider (highFreqSlider, 2500.0, 15000.0, 50.0, 8000.0, [this] { state.highFreqHz = static_cast<float> (highFreqSlider.getValue()); pushToStudio(); });
        configSlider (highGainSlider, -12.0, 12.0, 0.1, 0.0, [this] { state.highGainDb = static_cast<float> (highGainSlider.getValue()); pushToStudio(); });

        cueEnableToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        cueEnableToggle.onClick = [this] { state.cueEnabled = cueEnableToggle.getToggleState(); pushToStudio(); };
        addAndMakeVisible (cueEnableToggle);

        cuePairBox.onChange = [this]
        {
            state.cueOutputPair = std::max (1, cuePairBox.getSelectedId());
            pushToStudio();
        };
        addAndMakeVisible (cuePairBox);

        configSlider (cueLevelSlider, -60.0, 6.0, 0.1, 0.0, [this]
        {
            state.cueLevelDb = static_cast<float> (cueLevelSlider.getValue());
            pushToStudio();
        });
        wireToggleBtn (cueDimButton, state.cueDim);

        openTranslateButton.setTitle ("Open Mr Translate");
        openTranslateButton.setTooltip ("Open monitor-only Mr Translate inside Master > Verify");
        openTranslateButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        openTranslateButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        openTranslateButton.setWantsKeyboardFocus (true);
        openTranslateButton.onClick = [this]
        {
            auto openFn = studio.onOpenMrTranslate;
            if (closeCallback)
                closeCallback();
            if (openFn)
                juce::MessageManager::callAsync (std::move (openFn));
        };
        addAndMakeVisible (openTranslateButton);

        closeButton.onClick = [this] { if (closeCallback) closeCallback(); };
        addAndMakeVisible (closeButton);

        populateOutputPairs();
        loadFromStudio();
    }

    void ControlRoomDialog::populateOutputPairs()
    {
        spkPairBox.clear (juce::dontSendNotification);
        cuePairBox.clear (juce::dontSendNotification);

        const auto names = studio.outputNames();
        const int numPairs = std::max (4, static_cast<int> (names.size() + 1) / 2);
        for (int p = 0; p < numPairs; ++p)
        {
            juce::String label = "Out " + juce::String (p * 2 + 1) + "-" + juce::String (p * 2 + 2);
            if (p * 2 < static_cast<int> (names.size()))
                label += " (" + juce::String::fromUTF8 (names[static_cast<size_t> (p * 2)].c_str()) + ")";
            spkPairBox.addItem (label, p + 1);
            if (p >= 1)
                cuePairBox.addItem (label, p);
        }
    }

    void ControlRoomDialog::loadFromStudio()
    {
        state = studio.controlRoom();
        enableToggle.setToggleState (state.enabled, juce::dontSendNotification);
        levelSlider.setValue (state.monitorLevelDb, juce::dontSendNotification);

        const int spk = std::clamp (state.activeSpeaker, 0, 2);
        spkPairBox.setSelectedId (state.speakers[static_cast<size_t> (spk)].outputPair + 1, juce::dontSendNotification);
        spkTrimSlider.setValue (state.speakers[static_cast<size_t> (spk)].trimDb, juce::dontSendNotification);

        eqEnableToggle.setToggleState (state.roomEqEnabled, juce::dontSendNotification);
        lowFreqSlider.setValue (state.lowFreqHz, juce::dontSendNotification);
        lowGainSlider.setValue (state.lowGainDb, juce::dontSendNotification);
        midFreqSlider.setValue (state.midFreqHz, juce::dontSendNotification);
        midGainSlider.setValue (state.midGainDb, juce::dontSendNotification);
        highFreqSlider.setValue (state.highFreqHz, juce::dontSendNotification);
        highGainSlider.setValue (state.highGainDb, juce::dontSendNotification);

        cueEnableToggle.setToggleState (state.cueEnabled, juce::dontSendNotification);
        cuePairBox.setSelectedId (std::max (1, state.cueOutputPair), juce::dontSendNotification);
        cueLevelSlider.setValue (state.cueLevelDb, juce::dontSendNotification);
        updateReadouts();
    }

    void ControlRoomDialog::pushToStudio()
    {
        studio.setControlRoom (state);
        updateReadouts();
        repaint();
    }

    void ControlRoomDialog::updateReadouts()
    {
        levelReadout.setText (state.monitorLevelDb <= -59.9f ? "-inf dB" : (juce::String (state.monitorLevelDb, 1) + " dB"),
                              juce::dontSendNotification);
        const int spk = std::clamp (state.activeSpeaker, 0, 2);
        const float tr = state.speakers[static_cast<size_t> (spk)].trimDb;
        spkTrimReadout.setText ((tr >= 0.0f ? "+" : "") + juce::String (tr, 1) + " dB", juce::dontSendNotification);

        lowReadout.setText (juce::String (static_cast<int> (state.lowFreqHz)) + " Hz  "
                            + (state.lowGainDb >= 0.0f ? "+" : "") + juce::String (state.lowGainDb, 1) + " dB", juce::dontSendNotification);
        midReadout.setText (juce::String (static_cast<int> (state.midFreqHz)) + " Hz  "
                            + (state.midGainDb >= 0.0f ? "+" : "") + juce::String (state.midGainDb, 1) + " dB", juce::dontSendNotification);
        highReadout.setText (juce::String (static_cast<int> (state.highFreqHz)) + " Hz  "
                             + (state.highGainDb >= 0.0f ? "+" : "") + juce::String (state.highGainDb, 1) + " dB", juce::dontSendNotification);
        cueLevelReadout.setText (state.cueLevelDb <= -59.9f ? "-inf dB" : (juce::String (state.cueLevelDb, 1) + " dB"),
                                 juce::dontSendNotification);

        styleToggleButton (dimButton, state.dim, colour::warning);
        styleToggleButton (muteButton, state.mute, colour::danger);
        styleToggleButton (monoButton, state.mono, colour::accent);
        styleToggleButton (swapButton, state.swapLR, colour::accent);
        styleToggleButton (diffButton, state.invertLeft, colour::warning);
        styleToggleButton (cueDimButton, state.cueDim, colour::warning);
        for (int i = 0; i < 3; ++i)
            styleToggleButton (spkButtons[i], state.activeSpeaker == i, colour::accent);
    }

    void ControlRoomDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
    }

    void ControlRoomDialog::resized()
    {
        auto r = getLocalBounds().reduced (16);
        enableToggle.setBounds (r.removeFromTop (26));
        r.removeFromTop (10);

        auto rowLevel = r.removeFromTop (28);
        levelLabel.setBounds (rowLevel.removeFromLeft (110));
        levelReadout.setBounds (rowLevel.removeFromRight (72));
        levelSlider.setBounds (rowLevel.reduced (6, 0));
        r.removeFromTop (8);

        auto rowBtns = r.removeFromTop (30);
        const int bw = 112;
        dimButton.setBounds (rowBtns.removeFromLeft (bw)); rowBtns.removeFromLeft (8);
        muteButton.setBounds (rowBtns.removeFromLeft (84)); rowBtns.removeFromLeft (8);
        monoButton.setBounds (rowBtns.removeFromLeft (84)); rowBtns.removeFromLeft (8);
        swapButton.setBounds (rowBtns.removeFromLeft (96)); rowBtns.removeFromLeft (8);
        diffButton.setBounds (rowBtns.removeFromLeft (96));
        r.removeFromTop (16);

        speakerHeading.setBounds (r.removeFromTop (18));
        r.removeFromTop (4);
        auto rowSpk = r.removeFromTop (28);
        for (int i = 0; i < 3; ++i)
        {
            spkButtons[i].setBounds (rowSpk.removeFromLeft (104));
            rowSpk.removeFromLeft (8);
        }
        r.removeFromTop (8);
        auto rowSpkCfg = r.removeFromTop (26);
        spkPairLabel.setBounds (rowSpkCfg.removeFromLeft (84));
        spkPairBox.setBounds (rowSpkCfg.removeFromLeft (200));
        rowSpkCfg.removeFromLeft (14);
        spkTrimLabel.setBounds (rowSpkCfg.removeFromLeft (44));
        spkTrimReadout.setBounds (rowSpkCfg.removeFromRight (66));
        spkTrimSlider.setBounds (rowSpkCfg.reduced (4, 0));
        r.removeFromTop (16);

        auto rowEqHead = r.removeFromTop (24);
        eqFlatButton.setBounds (rowEqHead.removeFromRight (64));
        rowEqHead.removeFromRight (8);
        eqEnableToggle.setBounds (rowEqHead.removeFromRight (140));
        eqHeading.setBounds (rowEqHead);
        r.removeFromTop (6);

        auto placeEqBand = [&] (juce::Label& lbl, juce::Slider& fSl, juce::Slider& gSl, juce::Label& rd)
        {
            auto row = r.removeFromTop (26);
            lbl.setBounds (row.removeFromLeft (84));
            rd.setBounds (row.removeFromRight (140));
            const int half = row.getWidth() / 2;
            fSl.setBounds (row.removeFromLeft (half).reduced (4, 0));
            gSl.setBounds (row.reduced (4, 0));
            r.removeFromTop (6);
        };
        placeEqBand (lowLabel, lowFreqSlider, lowGainSlider, lowReadout);
        placeEqBand (midLabel, midFreqSlider, midGainSlider, midReadout);
        placeEqBand (highLabel, highFreqSlider, highGainSlider, highReadout);
        r.removeFromTop (10);

        cueHeading.setBounds (r.removeFromTop (18));
        r.removeFromTop (6);
        auto rowCue = r.removeFromTop (28);
        cueEnableToggle.setBounds (rowCue.removeFromLeft (104));
        cuePairBox.setBounds (rowCue.removeFromLeft (160));
        rowCue.removeFromLeft (10);
        cueDimButton.setBounds (rowCue.removeFromRight (122));
        rowCue.removeFromRight (8);
        cueLevelReadout.setBounds (rowCue.removeFromRight (64));
        cueLevelSlider.setBounds (rowCue.reduced (4, 0));

        auto bottom = r.removeFromBottom (30);
        openTranslateButton.setBounds (bottom.removeFromLeft (168));
        closeButton.setBounds (bottom.removeFromRight (88));
    }
}
