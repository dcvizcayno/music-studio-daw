#pragma once

#include "ViewUtils.h"

#include <ms/dsp/ControlRoom.h>

#include <functional>

namespace ms::app
{
    /** Isolated Control Room / Monitor Bus controller window (P2-1, ADR-0175).
        Controls live monitor level, Dim, Mute, Mono, Swap L/R, Diff (Invert L),
        Speaker A/B/C output pair switching with per-speaker level trim, 3-band Monitor Room-EQ,
        and Performer Cue Mix. Strictly isolated from Master offline export, stems, and freeze. */
    class ControlRoomDialog final : public juce::Component
    {
    public:
        explicit ControlRoomDialog (Studio&, std::function<void()> onClose = {});
        ~ControlRoomDialog() override = default;

        static void open (Studio&);

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        void populateOutputPairs();
        void loadFromStudio();
        void pushToStudio();
        void updateReadouts();

        Studio& studio;
        std::function<void()> closeCallback;
        dsp::ControlRoomState state;

        juce::ToggleButton enableToggle { "Enable Control Room (strictly isolated from Master export & stems)" };

        juce::Label levelLabel { {}, "Monitor level" };
        juce::Slider levelSlider;
        juce::Label levelReadout;
        juce::TextButton dimButton { "DIM -20 dB" };
        juce::TextButton muteButton { "MUTE" };
        juce::TextButton monoButton { "MONO" };
        juce::TextButton swapButton { "SWAP L/R" };
        juce::TextButton diffButton { "INVERT L" };

        juce::Label speakerHeading { {}, "SPEAKERS (A / B / C)" };
        juce::TextButton spkButtons[3] { juce::TextButton ("Speaker A"),
                                         juce::TextButton ("Speaker B"),
                                         juce::TextButton ("Speaker C") };
        juce::Label spkPairLabel { {}, "Output pair" };
        juce::ComboBox spkPairBox;
        juce::Label spkTrimLabel { {}, "Trim" };
        juce::Slider spkTrimSlider;
        juce::Label spkTrimReadout;

        juce::Label eqHeading { {}, "MONITOR ROOM-EQ (LIVE SPEAKERS ONLY)" };
        juce::ToggleButton eqEnableToggle { "Room-EQ active" };
        juce::TextButton eqFlatButton { "Flat" };
        juce::Label lowLabel { {}, "Low Shelf" };
        juce::Slider lowFreqSlider, lowGainSlider;
        juce::Label lowReadout;
        juce::Label midLabel { {}, "Mid Bell" };
        juce::Slider midFreqSlider, midGainSlider;
        juce::Label midReadout;
        juce::Label highLabel { {}, "High Shelf" };
        juce::Slider highFreqSlider, highGainSlider;
        juce::Label highReadout;

        juce::Label cueHeading { {}, "PERFORMER CUE MIX (PRE-ROOM-EQ, PRE-DIM)" };
        juce::ToggleButton cueEnableToggle { "Cue active" };
        juce::ComboBox cuePairBox;
        juce::Slider cueLevelSlider;
        juce::Label cueLevelReadout;
        juce::TextButton cueDimButton { "Cue Dim -18 dB" };

        juce::TextButton openTranslateButton { "Open Mr Translate" };
        juce::TextButton closeButton { "Close" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ControlRoomDialog)
    };
}
