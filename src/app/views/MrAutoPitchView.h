#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrAutoPitch.h>
#include <ms/model/Scales.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    class VocalPitchEditorView;

    /** Custom scalable native v5.1 editor for Mr Vocal PitchTune (`dsp::EffectType::mrAutoPitch`).
        960x680 logical artboard (50%-200% aspect-locked across all 14 factory + custom JSON Looks):
          - Unified 58 px v5.1 header: waveform badge, title & subtitle, searchable preset navigation
            (< | selector | > | Restore), solid-accent A|B bank switch, directional A->B / B->A copy,
            and framed Active / Bypassed switch.
          - Live Setup card (12, 70, 604x269): Live / Note Editor switcher, Follow Song Info, Key,
            Scale, Formant toggle, 7 Vocal Range profiles (Bass..Generic + Legacy recall in Controls),
            A4 Reference stepper (430.00-450.00 Hz, 0.10 / Shift 0.01 Hz + typed entry), and Song Info readout.
          - Graduated circular +/-100-cent meter card (626, 70, 322x269): 280-deg sweep, 25 ct labels,
            target note, unclamped signed cents, measured Hz from the same tap, and Hold toggle.
          - Single C2-C5 keyboard card (12, 350, 936x139): exact 37 playable target switches (MIDI 36..72,
            22 white + 15 black, black hit-tested first), scale indicators, target highlight, edge arrow
            for out-of-range octaves, and 1-undo Manual+Custom override without modifying Song Info.
          - 9 Live Rotary Knobs deck (12, 499, 936x130): Retune, Amount, Free Zone, Sustain, Slide Protect,
            Vibrato, Gate, Formant, Out Trim (clickable readouts for typed numeric entry).
          - Foreground layered Note Editor hosting VocalPitchEditorView in the SAME window peer above Live.
          - Unified 41 px footer: Controls drawer (28 Live / 8 Note), Init, Save, Delete, Help overlay
            (mr-vocal-pitchtune guide), Look switcher, Undo/Redo, Status pill, Zoom menu, and resize grip. */
    class MrAutoPitchView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrAutoPitchView (Studio&, model::Id effectId);
        ~MrAutoPitchView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 680;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;
        static constexpr int keyboardKeyCount = 37; // MIDI 36 (C2) .. 72 (C5) inclusive
        static constexpr int keyboardMinMidi = 36;
        static constexpr int keyboardMaxMidi = 72;

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Pure math helpers for meter and keyboard geometry (callable in headless tests)
        struct MeterReading
        {
            bool valid = false;
            int targetMidi = -1;
            int inputMidi = -1;
            double measuredHz = 0.0;
            double targetHz = 440.0;
            double signedCents = 0.0;   ///< accurate unclamped 1200 * log2(measuredHz / targetHz)
            double clampedCents = 0.0;  ///< clamped to [-100, +100] for arc sweep only
            juce::String targetLabel;
            juce::String inputLabel;
            int outOfRangeDir = 0;      ///< -1 below C2, 0 inside C2..C5, +1 above C5
        };

        struct KeyRect
        {
            int midi = 36;
            bool black = false;
            juce::Rectangle<float> logicalBounds;
        };

        [[nodiscard]] static double targetFrequencyHz (int midiNote, double refA4Hz) noexcept;
        [[nodiscard]] static double residualCents (double measuredHz, int targetMidi, double refA4Hz) noexcept;
        [[nodiscard]] static const std::array<KeyRect, keyboardKeyCount>& keyboardLayout() noexcept;
        [[nodiscard]] static int hitTestKeyboardLogical (juce::Point<float> logicalPt) noexcept;

        // Foreground embedded Note Editor lifecycle (Requirement 1)
        [[nodiscard]] bool openEmbeddedNoteEditor (model::Id clipId);
        void closeEmbeddedNoteEditor (bool restoreFocusToButton = true);
        [[nodiscard]] bool isNoteEditorOpen() const noexcept;
        [[nodiscard]] VocalPitchEditorView* embeddedNoteEditor() const noexcept;
        void openNoteEditorFromLive();

        // Programmatic controls & inspection API (for UI, accessibility, and headless regression tests)
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        void initCurrentBank();
        void stepPreset (int delta);
        void recallFactoryPreset (int factoryIndex);
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        void setBypassed (bool bypass);

        void setFollowSongInfo (bool follow);
        void setManualKey (int keyIndex0To11);
        void setManualScale (int scaleIndex0To6);
        void setFormantPreserve (bool preserve);
        void setVocalProfile (int profileIndex0To7);
        void setLegacyVoiceRange (int legacyIndex0To3);
        void stepRefHz (double deltaHz);
        bool commitRefHzText (const juce::String& text);
        [[nodiscard]] double currentRefHz() const noexcept;
        void togglePianoKeyMidi (int midiNote);
        void setHoldEnabled (bool hold);
        [[nodiscard]] bool isHoldEnabled() const noexcept { return holdActive; }

        bool commitLiveKnobText (int knobIndex0To8, const juce::String& text);
        [[nodiscard]] double liveKnobValue (int knobIndex0To8) const noexcept;
        [[nodiscard]] juce::String formatLiveKnobValue (int knobIndex0To8, double value) const;

        // Owner-contained overlays (zero native DialogWindow)
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        void setHelpOverlayOpen (bool open);
        [[nodiscard]] bool isHelpOverlayOpen() const noexcept;
        void setLookOverlayOpen (bool open);
        [[nodiscard]] bool isLookOverlayOpen() const noexcept;
        void setPresetOverlayOpen (bool open);
        [[nodiscard]] bool isPresetOverlayOpen() const noexcept;
        void setSaveOverlayOpen (bool open);
        [[nodiscard]] bool isSaveOverlayOpen() const noexcept;
        void dismissAllOverlays();
        [[nodiscard]] bool hasAnyOverlayOpen() const noexcept;

        /** Optional preview telemetry injection for deterministic tests/screenshots. */
        void setPreviewTelemetry (std::optional<dsp::mrAutoPitch::Telemetry> preview);
        [[nodiscard]] MeterReading currentMeterReading() const;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct ActionButton;
        struct HeaderSwitch;
        struct BankToggle;
        struct RefReadout;
        struct LiveRotaryKnob;
        struct ResizeHandle;
        struct ChoiceOverlay;
        struct ControlsDrawer;
        struct HelpOverlay;
        struct SavePresetOverlay;
        struct ConfirmOverlay;

        struct BankState
        {
            juce::String presetName { "Natural Lead" };
            int presetIndex = 0; // 0..4 factory, >=5 user
            bool isUserPreset = false;
            std::map<std::string, float> params;
            std::map<std::string, float> presetBaseline;
        };

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        [[nodiscard]] float readParam (const char* id, float fallback) const noexcept;
        void syncBankFromEffect();
        void reloadUserPresets();
        [[nodiscard]] bool activeBankChangedFromPreset() const;
        [[nodiscard]] juce::String spellPitchClass (int pc, bool unicodeSharp = true) const;
        [[nodiscard]] juce::String spellMidiNote (int midi, bool unicodeSharp = true) const;
        [[nodiscard]] juce::Rectangle<float> logicalToLocal (float lx, float ly, float lw, float lh) const noexcept;
        [[nodiscard]] juce::Point<float> localToLogical (juce::Point<float> p) const noexcept;
        void setLiveBodyInteractive (bool interactive);
        void showScaleMenu (juce::Point<int> screenPoint);
        void openKeyChoiceOverlay();
        void openScaleChoiceOverlay();
        void openClipChooserOverlay (const std::vector<std::pair<model::Id, juce::String>>& choices);
        void openCompDetachConfirmOverlay (model::Id compClipId);
        void deleteActiveUserPreset();

        void paintHeader (juce::Graphics& g, float s) const;
        void paintLiveBody (juce::Graphics& g, float s) const;
        void paintCircularMeter (juce::Graphics& g, float s) const;
        void paintKeyboard (juce::Graphics& g, float s) const;
        void paintFooter (juce::Graphics& g, float s) const;

        Studio& studio;
        model::Id effectId;
        int songGenAtOpen = 0;

        bool bypassed = false;
        bool followSongKey = true;
        std::optional<model::scale::SongKey> linkedSongKey;
        int currentKey = 0;
        int currentScaleIdx = 1;
        int currentVoiceRange = 0;
        int currentVocalProfile = 0;
        bool formantPreserveOn = true;
        double refHzValue = 440.0;
        std::uint16_t activeMask = 0b101010110101u;

        dsp::mrAutoPitch::Telemetry tel;
        std::optional<dsp::mrAutoPitch::Telemetry> previewTelemetry;
        bool holdActive = false;
        MeterReading heldReading;

        int activeBank = 0;
        std::array<BankState, 2> banks;
        struct UserPresetEntry { juce::String name; juce::File file; std::map<std::string, float> params; };
        std::vector<UserPresetEntry> userPresets;

        bool draggingScale = false;
        float liveDragScale = 1.0f;
        float preEditorScale = 1.0f;
        bool adjustedScaleForEditor = false;

        // Header interactive controls
        std::unique_ptr<ActionButton> logoBtn;
        std::unique_ptr<ActionButton> prevPresetBtn;
        std::unique_ptr<ActionButton> presetBtn;
        std::unique_ptr<ActionButton> nextPresetBtn;
        std::unique_ptr<ActionButton> restorePresetBtn;
        std::unique_ptr<BankToggle> bankToggle;
        std::unique_ptr<ActionButton> copyBankBtn;
        std::unique_ptr<HeaderSwitch> activeSwitch;

        // Live setup interactive controls
        std::unique_ptr<ActionButton> liveModeBtn;
        std::unique_ptr<ActionButton> noteEditorBtn;
        std::unique_ptr<ActionButton> followBtn;
        std::unique_ptr<ActionButton> keyBtn;
        std::unique_ptr<ActionButton> scaleBtn;
        std::unique_ptr<ActionButton> formantBtn;
        std::array<std::unique_ptr<ActionButton>, 7> vocalRangeBtns;
        std::unique_ptr<ActionButton> refMinusBtn;
        std::unique_ptr<RefReadout> refReadout;
        std::unique_ptr<ActionButton> refPlusBtn;
        std::unique_ptr<ActionButton> holdBtn;

        // 9 Live Rotary Knobs
        std::array<std::unique_ptr<LiveRotaryKnob>, 9> liveKnobs;

        // Footer interactive controls
        std::unique_ptr<ActionButton> controlsBtn;
        std::unique_ptr<ActionButton> initBtn;
        std::unique_ptr<ActionButton> saveBtn;
        std::unique_ptr<ActionButton> deleteBtn;
        std::unique_ptr<ActionButton> helpBtn;
        std::unique_ptr<ActionButton> lookBtn;
        std::unique_ptr<ActionButton> undoBtn;
        std::unique_ptr<ActionButton> redoBtn;
        std::unique_ptr<ActionButton> zoomBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Foreground embedded Note Editor child layer (same OS peer!)
        std::unique_ptr<VocalPitchEditorView> embeddedEditor;
        bool editorVisible = false;

        // Owner-contained non-modal overlays
        std::unique_ptr<ChoiceOverlay> choiceOverlay;
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<SavePresetOverlay> saveOverlay;
        std::unique_ptr<ConfirmOverlay> confirmOverlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrAutoPitchView)
    };
}
