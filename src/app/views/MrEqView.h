#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrEq.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Native 960x640 scalable v5.1 Dynamic editor for Mr EQ (dsp::EffectType::eq).
        Reuses shared ms::app::PluginChrome for presets, A/B comparison, directional copy,
        active-bank restore, host Active/Bypass, Controls drawer (all 76 parameters), Zoom
        menu and 50%-200% aspect-locked corner resize grip.
        Supports Classic (3-band + cuts, bit-identical legacy compatibility) and 6 Band
        (independent 12/24/48 dB/oct cuts, 6 parametric bands with Bell/Low shelf/High shelf/
        Notch/Band pass, stereo-linked dry-input Dynamic EQ with signed Range/Threshold/Attack/
        Release, hollow range handles, shaded dynamic limits, temporary Band Solo, real off-thread
        Pre/Post FFT spectra, Hold, post-trim stereo L/R output meters, inline numeric entry,
        user preset Save/Delete, native Undo/Redo and non-modal in-editor Help). */
    class MrEqView final : public juce::Component,
                           private Studio::Listener,
                           private juce::Timer
    {
    public:
        MrEqView (Studio&, model::Id effectId);
        ~MrEqView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 640;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // ---- Programmatic controls & inspection helpers (used by UI tests and QA captures) ----
        void setEngineMode (int modeIndex); // 0 Classic, 1 6 Band
        [[nodiscard]] int engineMode() const noexcept;
        void selectBand (int slotId);       // 0=LC, 1..6=Bands 1..6, 7=HC
        [[nodiscard]] int selectedBand() const noexcept { return selectedSlot; }
        void toggleBandEnabled (int slotId);
        void setSoloActive (bool soloOn);
        [[nodiscard]] bool isSoloActive() const noexcept { return soloActive; }
        void setGraphSpanDb (int spanDb);   // 6, 12, 18, 24
        [[nodiscard]] int graphSpanDb() const noexcept { return graphSpan; }
        void setHoldEnabled (bool held);
        [[nodiscard]] bool isHoldEnabled() const noexcept { return holdActive; }
        void setShowPre (bool on);
        void setShowPost (bool on);
        void setShowBands (bool on);
        [[nodiscard]] bool isShowingPre() const noexcept { return showPre; }
        [[nodiscard]] bool isShowingPost() const noexcept { return showPost; }
        [[nodiscard]] bool isShowingBands() const noexcept { return showBands; }

        void loadAuditionExample (int exampleIndex); // 0..3: Vocal Detail, Resonance Control, Air & Body, Violet Arc
        void initializeBank();
        bool saveUserPresetByName (const juce::String& name);
        bool deleteCurrentUserPreset();
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;

        bool commitValueText (int paramIndex, const juce::String& text);
        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;

        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool isTelemetryTimerRunning() const noexcept { return isTimerRunning(); }

        /** Feeds real stereo pre/post audio buffers (e.g. from offline DSP render in tests) into the
            UI-thread FFT analyzer and output peak meters, plus optional live per-band dynamic deltas. */
        void feedRealAudioSnapshot (const float* preL, const float* preR,
                                    const float* postL, const float* postR,
                                    int numSamples, double sampleRate,
                                    const std::array<float, dsp::mrEq::bandCount>& bandDeltasDb = {});
        void clearAudioSnapshot();

        [[nodiscard]] static juce::String formatFrequency (double hz);
        [[nodiscard]] static juce::String formatDb (double db);
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static std::optional<float> parseParamText (int paramIndex, const juce::String& text);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct EqGraphComponent;
        struct BandTabRow;
        struct EqDialControl;
        struct HelpOverlay;
        struct ValueEntryOverlay;
        struct SavePresetOverlay;
        struct DeletePresetOverlay;

        struct Geom
        {
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { x * sx, y * sy, w * sx, h * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return rectF (x, y, w, h).toNearestInt();
            }
        };

        [[nodiscard]] Geom geom() const noexcept;
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;

        void projectChanged() override;
        void timerCallback() override;
        void updateTimerState();
        void refreshFromModel();
        void syncSoloToEngine();
        void clearSoloEverywhere();
        void updateSpectrumFromBuffers();

        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        void setParamValue (int paramIndex, float value, bool checkpoint, bool withGesture = false);
        void beginParamGesture (int paramIndex);
        void updateParamGesture (int paramIndex, float value);
        void endParamGesture (int paramIndex);
        void openValueEditor (const std::vector<int>& paramIndices, const juce::String& title);
        void openSavePresetOverlay();
        void openDeletePresetOverlay();
        void showShapeOrSlopeMenu();
        void showSpanMenu();

        [[nodiscard]] float readParam (int paramIndex) const noexcept;
        [[nodiscard]] std::array<float, dsp::mrEq::paramCount> readAllParams() const noexcept;
        [[nodiscard]] juce::Colour bandColour (int slotId) const noexcept;
        [[nodiscard]] juce::Colour activeBandColour() const noexcept;
        [[nodiscard]] bool isHostBypassed() const noexcept;

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;

        // UI-only view preferences (never alter audio)
        int selectedSlot = 4; // 0=LC, 1..6=Bands, 7=HC
        int graphSpan = 12;   // 6, 12, 18, 24 dB
        bool showPre = true;
        bool showPost = true;
        bool showBands = true;
        bool holdActive = false;
        bool soloActive = false;
        bool hostBypassed = false;
        int reducedMotionDivider = 0;

        // Live off-thread spectrum & meter state
        static constexpr int kFftSize = 4096;
        static constexpr int kSpecPoints = 280;
        double activeSampleRate = 48000.0;
        std::vector<float> preHistL, preHistR, postHistL, postHistR;
        int histWritePos = 0;
        bool histHasData = false;
        std::array<float, kSpecPoints> preSpecDb {};
        std::array<float, kSpecPoints> postSpecDb {};
        std::array<float, kSpecPoints> heldPreSpecDb {};
        std::array<float, kSpecPoints> heldPostSpecDb {};
        float meterPeakDbL = -120.0f;
        float meterPeakDbR = -120.0f;
        std::array<float, dsp::mrEq::bandCount> liveBandDeltaDb {};

        // Cached parameter snapshot for fast paint
        std::array<float, dsp::mrEq::paramCount> cachedParams {};

        // Toolbar controls
        juce::TextButton classicBtn { "Classic" };
        juce::TextButton sixBandBtn { "6 Band" };
        juce::TextButton preToggleBtn { "Pre" };
        juce::TextButton postToggleBtn { "Post" };
        juce::TextButton bandsToggleBtn { "Bands" };
        juce::TextButton spanBtn { "+/-12 dB" };
        juce::TextButton holdBtn { "Hold" };

        // Graph & Band tab strip
        std::unique_ptr<EqGraphComponent> graph;
        std::unique_ptr<BandTabRow> tabRow;

        // Inspector controls
        juce::TextButton shapeBtn { "Bell" };
        juce::TextButton bandOnBtn { "On" };
        juce::TextButton soloBtn { "Solo" };
        std::array<juce::TextButton, 3> slopeBtns;
        std::array<std::unique_ptr<EqDialControl>, 9> dials;

        // Footer controls
        juce::TextButton initBtn { "Init" };
        juce::TextButton saveBtn { "Save" };
        juce::TextButton deleteBtn { "Delete" };
        juce::TextButton undoBtn { "Undo" };
        juce::TextButton redoBtn { "Redo" };
        juce::TextButton helpBtn { "Help" };
        juce::TextButton dynamicBtn { "Dynamic" };

        // Non-modal in-editor overlays (never spawn native DialogWindow)
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<ValueEntryOverlay> valueOverlay;
        std::unique_ptr<SavePresetOverlay> saveOverlay;
        std::unique_ptr<DeletePresetOverlay> deleteOverlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrEqView)
    };
}
