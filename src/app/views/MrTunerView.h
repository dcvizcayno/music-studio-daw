#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrTuner.h>
#include <ms/dsp/PitchDetector.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for A1 - Mr Tuner (ADR-0135 / v5.1).
        960x560 logical artboard using shared v5.1 tokens, Tabler iconography, and host presets/A-B/undo:
          - Header (0, 0, 960x58): tuning fork badge, Mr Tuner title & subtitle, searchable preset
            navigation (< / selector / > / Restore), solid-accent A|B banks, directional A->B / B->A
            copy, and Active / Bypass switch.
          - Display card (12, 69, 936x334) with inset plot (22, 79, 916x314):
              * Meter / Strobe mode tabs, live status badge, 20-segment confidence meter & percentage.
              * Center-zero curved arc around (480, 1005) r=880 (0.54 deg/cent, +/-2 ct green center,
                teal flat, amber sharp, cached static ticks/labels) OR 3-band directional strobe
                (15/30/60 px stripes, 0.07 cyc/s/cent, frozen in +/-2 ct, Hold, or Reduced Motion).
              * Center target note & octave, status pill (IN TUNE / TUNE UP / TUNE DOWN / NO SIGNAL /
                BYPASSED), Frequency + Target Hz readout (x=280), signed Deviation + Off scale readout (x=680).
              * Six-second Pitch Trail (121 samples @ 50 ms, 0.68 px/cent around y=339) with Hold/Release.
          - Controls card (12, 414, 936x94): Local A4 reference (-, exact numeric readout, +),
            Target Note instrument selector (Chromatic, Guitar, Drop D, Bass, Ukulele) + Auto & string
            pins (per-instance view preferences), and Output Mute button.
          - Footer (12, 519, 936x41): Controls - 2 drawer, Init, Save, Delete (user presets only),
            Help (mr-tuner guide), Look switcher, Undo/Redo, effective output status pill (0 smp - Dry /
            Muted / Bypass), Zoom menu, and 50%-200% drag/double-click resize handle. */
    class MrTunerView final : public juce::Component,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        MrTunerView (Studio&, model::Id effectId);
        ~MrTunerView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 560;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Called when the user drags the bottom-right corner handle or picks a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Per-instance view preferences (never automatable DSP parameters)
        enum class DisplayMode
        {
            meter = 0,
            strobe = 1
        };

        enum class InstrumentMode
        {
            chromatic = 0,
            guitar = 1,
            dropD = 2,
            bass = 3,
            ukulele = 4
        };

        struct TargetString
        {
            int midi = 69;
            const char* label = "A4";
        };

        struct PitchEvaluation
        {
            bool valid = false;
            double frequencyHz = 0.0;
            double targetHz = 440.0;
            int targetMidi = -1;
            juce::String noteLabel;
            double cents = 0.0;
            double clampedCents = 0.0;
            bool inTune = false;
            bool offScale = false;
            float confidence = 0.0f;
        };

        // Pure math, target & formatting helpers (callable directly in headless tests)
        [[nodiscard]] static const char* instrumentName (InstrumentMode m) noexcept;
        [[nodiscard]] static std::vector<TargetString> stringsForInstrument (InstrumentMode m);
        [[nodiscard]] static double targetFrequencyHz (int midiNote, double refA4Hz) noexcept;
        [[nodiscard]] static juce::String formatNoteLabel (int midiNote, bool unicodeSharp = true);
        [[nodiscard]] static juce::String formatSignedCents (double cents);
        [[nodiscard]] static PitchEvaluation evaluatePitch (double frequencyHz,
                                                            double refA4Hz,
                                                            std::optional<int> pinnedMidi,
                                                            float confidence) noexcept;
        [[nodiscard]] static double advanceStrobePhase (double currentPhase,
                                                        double clampedCents,
                                                        bool inTune,
                                                        double dtSeconds,
                                                        bool reducedMotionActive) noexcept;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Public control & view-state API (also exercised by headless tests & QA captures)
        void setDisplayMode (DisplayMode m);
        [[nodiscard]] DisplayMode displayMode() const noexcept { return dispMode; }

        void setInstrumentMode (InstrumentMode m);
        [[nodiscard]] InstrumentMode instrumentMode() const noexcept { return instMode; }

        void setPinnedMidi (std::optional<int> midi);
        [[nodiscard]] std::optional<int> pinnedMidi() const noexcept { return pinnedTargetMidi; }

        void setHold (bool enableHold);
        [[nodiscard]] bool isHeld() const noexcept { return holdActive; }

        void setReducedMotionOverride (std::optional<bool> reduced);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;

        // Host parameter edits (refHz & mute only)
        [[nodiscard]] bool commitRefHzText (const juce::String& text);
        void stepRefHz (float deltaHz);
        void setMuted (bool shouldMute);
        void setBypassed (bool shouldBypass);
        [[nodiscard]] float currentRefHz() const noexcept { return refHz; }
        [[nodiscard]] bool isMuted() const noexcept { return muted; }
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }

        // Preset, A/B bank & footer actions
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        void initCurrentBank();
        void stepPreset (int delta);
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        [[nodiscard]] bool saveUserPresetByName (const juce::String& name, juce::String& errorOut);
        [[nodiscard]] bool deleteCurrentUserPreset();

        // Owner-contained non-modal overlays (never spawn top-level native windows)
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;

        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;

        void setLookPickerOpen (bool open);
        [[nodiscard]] bool isLookPickerOpen() const noexcept;

        void setSaveOverlayOpen (bool open);
        [[nodiscard]] bool isSaveOverlayOpen() const noexcept;

        void setDeleteOverlayOpen (bool open);
        [[nodiscard]] bool isDeleteOverlayOpen() const noexcept;

        void closeAllOverlays();

        // Effective output & accessibility readouts
        [[nodiscard]] juce::String effectiveStatusText() const;
        [[nodiscard]] PitchEvaluation currentDisplayedPitch() const noexcept;
        [[nodiscard]] double currentStrobePhase() const noexcept { return holdActive ? heldStrobePhase : strobePhase; }
        [[nodiscard]] const std::deque<double>& currentTrailFrequencies() const noexcept { return holdActive ? heldTrail : liveTrail; }
        [[nodiscard]] juce::String lastAnnouncementForTest() const { return lastAnnouncement; }

        // Headless test & QA capture hooks (never alter audio path)
        void injectReadingForTest (const dsp::PitchReading& r, bool appendToTrail = true);
        void clearInjectedReadingForTest();
        void setTrailFrequenciesForTest (const std::vector<double>& freqs);
        void setStrobePhaseForTest (double phase01);
        void stepTimerForTest (double dtSeconds = 1.0 / 30.0);
        void syncAutomationNow();
        [[nodiscard]] bool isEditorTimerRunning() const noexcept { return isTimerRunning(); }
        [[nodiscard]] int staleIdleTicksForTest() const noexcept { return idleTicks; }

        // Geometry inspection for automated layout/overlap tests
        [[nodiscard]] juce::Rectangle<int> meterTabBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> strobeTabBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> holdButtonBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> refReadoutBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> muteButtonBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> helpButtonBounds() const noexcept;

    private:
        struct LayoutGeom
        {
            float s = 1.0f;
            float ox = 0.0f;
            float oy = 0.0f;
            bool compact = false;

            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (ox + x * s),
                         juce::roundToInt (oy + y * s),
                         std::max (1, juce::roundToInt (w * s)),
                         std::max (1, juce::roundToInt (h * s)) };
            }

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * s, oy + y * s, w * s, h * s };
            }

            [[nodiscard]] float px (float x) const noexcept { return ox + x * s; }
            [[nodiscard]] float py (float y) const noexcept { return oy + y * s; }
        };

        struct ActionButton;
        struct HeaderSwitch;
        struct BankToggle;
        struct RefReadout;
        struct ResizeHandle;
        struct ControlsDrawer;
        struct HelpOverlay;
        struct LookPickerOverlay;
        struct SavePresetOverlay;
        struct DeletePresetOverlay;

        struct PresetEntry
        {
            juce::String id;
            juce::String name;
            juce::String group;
            bool isFactory = true;
            std::map<std::string, float> params;
            juce::File file;
        };

        [[nodiscard]] LayoutGeom computeGeom() const noexcept;
        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void advanceTimerLogic (double dtSeconds, bool pollAudioEngine);
        void refresh();
        void reloadPresets();
        void updatePresetMatch (const model::Effect& fx);
        void clearHoldState();
        void updateAnnouncement (bool force);
        void invalidateArcCache();
        void ensureArcCache (const LayoutGeom& g) const;
        void showInstrumentMenu (juce::Component& anchor);
        void showZoomMenu (juce::Point<int> screenPos);
        void layoutTargetRow (const LayoutGeom& g);
        void updateControlStates();

        void paintHeader (juce::Graphics&, const LayoutGeom&) const;
        void paintDisplayCard (juce::Graphics&, const LayoutGeom&) const;
        void paintMeterArc (juce::Graphics&, const LayoutGeom&, const PitchEvaluation&, juce::Colour hi) const;
        void paintStrobeDisplay (juce::Graphics&, const LayoutGeom&, const PitchEvaluation&, juce::Colour hi) const;
        void paintPitchTrail (juce::Graphics&, const LayoutGeom&, const PitchEvaluation&, juce::Colour hi) const;
        void paintControlsCard (juce::Graphics&, const LayoutGeom&) const;
        void paintFooter (juce::Graphics&, const LayoutGeom&) const;

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        Studio& studio;
        model::Id effectId;

        // Detector & real-time bridge (always off audio thread)
        dsp::PitchDetector detector;
        double preparedRate = 0.0;
        std::vector<float> analysisBuffer;
        dsp::PitchReading liveReading;
        std::uint64_t lastSamplesSeen = 0;
        int idleTicks = 0;

        // Test injection state (inactive in production)
        bool hasInjectedReading = false;
        dsp::PitchReading injectedReading;

        // Host parameter mirror (exactly 2 params: refHz, mute + host bypass)
        float refHz = 440.0f;
        bool muted = false;
        bool bypassed = false;

        // Host A/B bank & preset state
        int activeBank = 0;
        std::array<std::map<std::string, float>, 2> bankParams {};
        std::array<bool, 2> bankInitialised { false, false };
        std::vector<PresetEntry> presetList;
        int currentPresetIndex = 0;
        std::map<std::string, float> loadedPresetBaseline;
        juce::String loadedPresetName { "Standard A440" };
        bool presetModified = false;

        // Per-instance view preferences (never serialized as DSP params)
        DisplayMode dispMode = DisplayMode::meter;
        InstrumentMode instMode = InstrumentMode::chromatic;
        std::optional<int> pinnedTargetMidi;
        std::optional<bool> reducedMotionOverride;

        // Transient pitch trail, strobe & Hold snapshot
        static constexpr size_t maxTrailSamples = 121;
        std::deque<double> liveTrail;
        std::deque<double> heldTrail;
        dsp::PitchReading heldReading;
        bool holdActive = false;
        double strobePhase = 0.0;
        double heldStrobePhase = 0.0;
        double trailAccumSec = 0.0;
        double announceAccumSec = 0.0;
        std::chrono::steady_clock::time_point lastTimerClock {};
        bool hasTimerClock = false;
        juce::String lastAnnouncement;

        // Static arc ticks/labels offscreen cache
        mutable juce::Image arcCache;
        mutable int arcCacheW = 0;
        mutable int arcCacheH = 0;
        mutable juce::String arcCacheLookId;
        mutable juce::uint32 arcCacheAccentArgb = 0;
        mutable juce::uint32 arcCachePlotArgb = 0;

        // Header interactive controls
        std::unique_ptr<ActionButton> logoLookBtn;
        std::unique_ptr<ActionButton> prevPresetBtn;
        std::unique_ptr<ActionButton> presetBrowserBtn;
        std::unique_ptr<ActionButton> nextPresetBtn;
        std::unique_ptr<ActionButton> restorePresetBtn;
        std::unique_ptr<BankToggle> abToggle;
        std::unique_ptr<ActionButton> copyBankBtn;
        std::unique_ptr<HeaderSwitch> activeSwitch;

        // Display card interactive controls
        std::unique_ptr<ActionButton> meterTabBtn;
        std::unique_ptr<ActionButton> strobeTabBtn;
        std::unique_ptr<ActionButton> holdBtn;

        // Controls card interactive controls
        std::unique_ptr<ActionButton> refDownBtn;
        std::unique_ptr<RefReadout> refReadout;
        std::unique_ptr<ActionButton> refUpBtn;
        std::unique_ptr<ActionButton> instrumentBtn;
        std::unique_ptr<ActionButton> autoTargetBtn;
        std::array<std::unique_ptr<ActionButton>, 6> stringBtns;
        std::unique_ptr<ActionButton> muteBtn;

        // Footer interactive controls
        std::unique_ptr<ActionButton> controlsDrawerBtn;
        std::unique_ptr<ActionButton> initBtn;
        std::unique_ptr<ActionButton> saveBtn;
        std::unique_ptr<ActionButton> deleteBtn;
        std::unique_ptr<ActionButton> helpBtn;
        std::unique_ptr<ActionButton> lookBtn;
        std::unique_ptr<ActionButton> undoBtn;
        std::unique_ptr<ActionButton> redoBtn;
        std::unique_ptr<ActionButton> zoomBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Owner-contained non-modal overlays
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<LookPickerOverlay> lookPickerOverlay;
        std::unique_ptr<SavePresetOverlay> savePresetOverlay;
        std::unique_ptr<DeletePresetOverlay> deletePresetOverlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTunerView)
    };
}
