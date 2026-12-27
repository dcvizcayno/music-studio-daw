#pragma once

#include "ViewUtils.h"

#include <set>

namespace ms::app
{
    /** Channel strips for every mixer channel and the master: effects (built-in or
        VST3 / CLAP / AU / LV2), sends, output routing to the master or a bus, pan, mute,
        solo, fader and meter. The master shows EBU R 128 loudness.

        FL-style mixer work (ADR-0069): click a strip's name to select it (Ctrl or Shift adds
        more; selected faders move together), route the selected channel into any other from
        that channel's "from" cell, drag effects to reorder them, switch all of a channel's
        effects off at once, dock strips left or right, F2 renames and Alt+Left/Right moves the
        selected channel. The channel panel on the right holds the selected channel's EQ,
        stereo controls, track delay, dock and saved states. */
    class MixerView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        explicit MixerView (Studio&);
        ~MixerView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Runs one UI refresh immediately (headless screenshots). */
        void tick() { timerCallback(); }
        void visibilityChanged() override { if (isShowing()) rebuild(); }
        bool keyPressed (const juce::KeyPress&) override;

        // Selection (ADR-0069): the current channel feeds the channel panel and the route cells.
        [[nodiscard]] int currentChannel() const noexcept { return current; }
        [[nodiscard]] const std::set<int>& selectedChannels() const noexcept { return selection; }
        [[nodiscard]] bool isSelected (int channel) const noexcept { return selection.count (channel) != 0; }
        /** Selects one channel (adding = keep the others, toggling it). */
        void selectChannel (int channel, bool adding = false);
        /** Moves the current channel one place left (-1) or right (+1). */
        void moveCurrent (int direction);
        /** What Alt+Left/Right moves: every selected channel, or the current one (ADR-0224). */
        [[nodiscard]] std::vector<int> channelsToMove() const;
        void renameCurrent();
        /** Opens the master's loudness meter (momentary, range, target), as a click on its readout does. */
        void openMasterLoudness();
        /** Shows or hides the channel panel. */
        void setPanelVisible (bool);
        /** What the mixer shows: the strips, the Stage (ADR-0079), the Frequency view (ADR-0080) or the signal chains (ADR-0093). */
        enum class Mode { strips, stage, frequency, chains };
        void setMode (Mode);
        [[nodiscard]] Mode mode() const noexcept { return viewMode; }
        void setStageMode (bool on) { setMode (on ? Mode::stage : Mode::strips); }
        [[nodiscard]] bool isStageMode() const noexcept { return viewMode == Mode::stage; }
        [[nodiscard]] class FrequencyView& frequencyView() noexcept { return *frequency; }
        [[nodiscard]] class ChainsView& chainsView() noexcept { return *chains; }

        /** The "Load chains on new channels" switch changed (ADR-0093), to save it. */
        std::function<void (bool)> onAutoChainsChanged;
        /** "New factory routing" was switched on or off (ADR-0215), to save it. */
        std::function<void (bool)> onFactoryRoutingChanged;

    private:
        class Strip;
        class StripRow;

        void projectChanged() override;
        void selectionChanged() override;
        void timerCallback() override;
        void rebuild();
        void layoutRows();
        /** Adds an empty channel named "Bus N" for sends and routing. Returns it, or -1 if full. */
        /** "+ Channel": a new channel, a channel for each audio track, or remove the unused ones. */
        void showChannelMenu();
        void showSnapshotsMenu();
        int createBus();
        /** A bus with one built-in effect fully wet ("Reverb bus"). Returns it, or -1 if full. */
        int createEffectsBus (const std::string& type, const std::string& label);

        [[nodiscard]] Strip* stripFor (int channel) const;

        Studio& studio;
        std::unique_ptr<StripRow> row, leftRow, rightRow;   // middle (scrolls), docked left, docked right
        std::unique_ptr<Strip> master;
        std::unique_ptr<class ChannelPanel> panel;
        std::unique_ptr<class StageView> stage;
        std::unique_ptr<class FrequencyView> frequency;
        std::unique_ptr<class ChainsView> chains;
        Mode viewMode = Mode::strips;
        juce::Viewport viewport;
        std::set<int> selection;
        int current = 1;
        bool panelShown = true;
        ui::IconButton panelButton { "Channel panel: EQ, stereo, delay, dock and states of the selected channel", ui::icons::gear() };
        ui::IconButton stageButton { "Stage: place each channel left to right and front to back", ui::icons::stage() };
        ui::IconButton frequencyButton { "Frequency: the selected channel's live spectrum, its Studio EQ and the parts it clashes with", ui::icons::eqCurve() };
        ui::IconButton controlRoomButton { "Control Room / Monitor Bus: Room-EQ, Dim, Mono, Speaker A/B/C and Cue Mix (strictly isolated from Master export)", ui::icons::listen() };
        ui::IconButton snapshotsButton { "Mix Snapshots: capture and recall mixer states for instant A/B comparison", ui::icons::reference() };
        ui::IconButton chainsButton { "Signal chains: the starting effects and default bus for each role", ui::icons::sections() };
        ui::IconButton addChannelButton { "Channels: add one, give each audio track its own, remove unused ones, or set up signal chains and buses", ui::icons::plus() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerView)
    };
}
