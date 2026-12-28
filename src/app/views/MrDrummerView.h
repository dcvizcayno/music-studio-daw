#pragma once

#include "ViewUtils.h"

#include <ms/model/PadDrummer.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Mr Drummer's window (ADR-0226): 16 pads per bank to play and pick, and for the picked pad its
        mix, velocity layers, sample and envelopes. Kits, starter beats, pad note layouts and Learn
        (tap the pads of a controller once, in order) sit in the header. Edits are heard at once. */
    class MrDrummerView final : public juce::Component,
                                public juce::DragAndDropTarget,
                                public juce::FileDragAndDropTarget,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrDrummerView (Studio&, model::Id instrumentId);
        ~MrDrummerView() override;

        static constexpr int defaultWidth = 1160, defaultHeight = 720, minWidth = 1040, minHeight = 660;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;
        void lookAndFeelChanged() override { refresh(); }

        // Samples and MIDI files dropped from the browser or the computer
        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragEnter (const SourceDetails& d) override { itemDragMove (d); }
        void itemDragMove (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override { setDropPad (-1); }
        void itemDropped (const SourceDetails&) override;
        bool isInterestedInFileDrag (const juce::StringArray&) override;
        void fileDragMove (const juce::StringArray&, int x, int y) override;
        void fileDragExit (const juce::StringArray&) override { setDropPad (-1); }
        void filesDropped (const juce::StringArray&, int x, int y) override;

        // What the controls do; the menus and the tests call these. Each is one undo step.
        void selectPad (int pad);
        [[nodiscard]] int selectedPad() const noexcept { return pad; }
        void selectLayer (int layer);
        void setBank (int newBank);
        [[nodiscard]] int bank() const noexcept { return bankIndex; }
        void loadStarterKit (const juce::String& presetId);
        void loadKitFile (const juce::File&);
        void saveKitFile (const juce::File&);
        /** Puts one built-in pad (its name, colour and layers) on the picked pad. When another pad has
            that drum already, the two pads trade places first, so the beats follow it. */
        void loadPadSound (const juce::String& presetId, int sourcePad);
        /** Two pads trade drums; beats already written keep theirs. Picks pad `to`. */
        void swapPads (int from, int to);
        /** Puts another pad's drum on the picked pad as well; written notes stay as they are. */
        void copyPadSound (int from);
        void addSamplesTo (int targetPad, const juce::Array<juce::File>&, bool replace);
        /** Writes a starter beat over this instrument's notes in the selected pattern. */
        void writeBeat (const juce::String& beatId);
        void writeMidiBeat (const juce::File&);
        void setLayout (const juce::String& layoutId);

        /** Learn: the next notes from a controller become the notes of `count` pads from `first`. */
        void startLearn (int first, int count);
        /** Keeps what was learned so far (`keep`) or drops it. */
        void finishLearn (bool keep);
        [[nodiscard]] bool isLearning() const noexcept { return learnCount > 0; }
        /** A note arriving from a controller. */
        void controllerNote (int note);
        [[nodiscard]] juce::String statusText() const { return status; }

        struct MidiBeat
        {
            std::vector<model::drummer::Hit> hits;
            int steps = 16;
        };
        /** The drums of a MIDI file (channel 10 when it has any), by their General MIDI notes. */
        [[nodiscard]] static std::optional<MidiBeat> readMidiBeat (const juce::File&, juce::String& error);

    private:
        class PadGrid;
        class LayerRow;
        class VelocityStrip;
        class WaveView;
        class EnvelopeView;
        class DialBox;

        void projectChanged() override;
        void selectionChanged() override;
        void transportChanged() override;
        void timerCallback() override;
        void updateTimer();
        void refresh();
        void rebuildRows();
        [[nodiscard]] const model::Instrument* target() const;
        [[nodiscard]] const model::drummer::Kit* kit() const;
        [[nodiscard]] const model::drummer::Pad* currentPad() const;

        using KitEdit = std::function<void (model::drummer::Kit&)>;
        using PadEdit = std::function<void (model::drummer::Pad&)>;
        /** One finished edit: an undo step of its own. */
        void editKit (const KitEdit&);
        void editPad (const PadEdit& e);
        /** Part of a drag, a wheel turn or arrow keys on control `key`: one undo step per gesture,
            heard live, and committed by endGesture() (or soon after the last wheel turn). */
        void editPadLive (const juce::String& key, const PadEdit&);
        void beginGesture() { dragging = true; gestureKey.clear(); }
        void endGesture();
        void commitGesture();

        void writeHitsNamed (const std::vector<model::drummer::Hit>&, int steps, const juce::String& name);

        void playPad (int index, int velocity, bool on);
        void releasePad();
        void setStatus (const juce::String&);
        void setDropPad (int index);
        void showKitMenu();
        void showBeatMenu();
        void showNotesMenu();
        void showPadNoteMenu();
        void showOutputMenu();
        void showSoundMenu();
        void stepKit (int delta);
        void chooseSamples();
        [[nodiscard]] juce::File kitsFolder() const;
        [[nodiscard]] std::shared_ptr<const engine::AudioAsset> soundOf (const model::drummer::Layer&) const;
        [[nodiscard]] static juce::String layerName (const model::drummer::Layer&);
        void showMenu (juce::PopupMenu&, juce::Component& target, std::function<void (int)> onPick);

        Studio& studio;
        model::Id instrumentId;
        int pad = 0, layer = 0, bankIndex = 0, dropPad = -1;
        bool refreshing = false, dragging = false, uncommitted = false, committing = false, panEnvelope = false;
        juce::String gestureKey, status;
        juce::uint32 lastTurn = 0;
        int soundingPad = -1, soundingNote = -1;

        int learnFirst = 0, learnCount = 0;
        std::vector<int> learned;
        std::uint64_t midiSeen = 0;

        // Header
        ui::IconButton play;
        juce::TextButton prevKit, nextKit, kitButton, beatButton, notesButton, learnButton;
        // Pads
        ui::Segmented bankPick;
        std::unique_ptr<PadGrid> grid;
        // The picked pad
        juce::Label padName;
        std::unique_ptr<DialBox> volumeDial, panDial, pitchDial;
        ui::PillToggle muteButton, soloButton;
        ui::PillSwitch scaleSwitch;
        juce::TextButton noteButton, outputButton, soundButton;
        ui::DragNumber cutNumber, cutByNumber;
        // Layers
        juce::TextButton addButton, removeButton, upButton, downButton, spreadButton, reverseButton;
        ui::PillToggle lockButton;
        juce::ComboBox playMode;
        std::unique_ptr<VelocityStrip> strip;
        juce::Viewport rowsView;
        juce::Component rowsHolder;
        std::vector<std::unique_ptr<LayerRow>> rows;
        // Sample and envelope
        std::unique_ptr<WaveView> wave;
        ui::Segmented envelopePick;
        ui::PillSwitch envelopeSwitch;
        std::unique_ptr<EnvelopeView> envelope;
        ui::DragNumber attackNumber, decayNumber, sustainNumber, releaseNumber, amountNumber;

        juce::Rectangle<int> headerArea, padsArea, padArea, layersArea, waveArea, envelopeArea, statusArea;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDrummerView)
    };

    /** Mr Drummer's floating window: one per instrument, not modal, so the song keeps playing and
        recording while it is open. It closes when its instrument is deleted. */
    namespace drummerWindow
    {
        void open (Studio&, model::Id instrumentId);
        void closeAll();
    }
}
