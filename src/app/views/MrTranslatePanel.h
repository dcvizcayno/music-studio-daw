#pragma once

#include "../Studio.h"
#include "../TranslationAnalysis.h"
#include "../ui/Widgets.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Native JUCE v5.1 monitor-only Mr Translate mastering view (ADR-0200).
        Expands in-place inside MasterView (or focused from Control Room shortcut).
        Never dirties the song, never pushes to song undo, and always disengages cleanly on exit. */
    class MrTranslatePanel final : public juce::Component,
                                   private juce::Timer
    {
    public:
        enum class DialId : int
        {
            lowCut = 0,
            highCut = 1,
            width = 2,
            level = 3,
            bass = 4,
            presence = 5,
            air = 6,
            count = 7
        };

        /** Focusable rotary dial with immediate unfocused hover-wheel, Shift precision,
            double-click reset, inline numeric entry, arrow keys, and single-event wheel handling. */
        class TranslateDial final : public juce::Component, public juce::SettableTooltipClient
        {
        public:
            TranslateDial (juce::String name, double minVal, double maxVal, double defaultVal,
                           double stepVal, bool logarithmic, bool isHeroCenter,
                           const juce::Colour& arcColourToken);
            TranslateDial (juce::String, double, double, double, double, bool, bool, juce::Colour&&) = delete;

            void setValue (double v, bool notify = false);
            [[nodiscard]] double getValue() const noexcept { return value; }
            [[nodiscard]] double getDefaultValue() const noexcept { return defaultValue; }
            void setOverrideDisplayText (const juce::String& text);
            void setFormatter (std::function<juce::String (double)> fmt) { formatter = std::move (fmt); repaint(); }
            void setParser (std::function<std::optional<double> (const juce::String&)> p) { parser = std::move (p); }

            std::function<void()> onGestureBegin;
            std::function<void (double)> onValueChanged;
            std::function<void()> onGestureEnd;
            std::function<void (double)> onWheelEdited;   ///< coalesced wheel edit notification

            void showInlineEditor();
            [[nodiscard]] bool isEditingInline() const noexcept { return inlineEditor != nullptr; }
            void cancelInlineEditor();

            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;
            void mouseUp (const juce::MouseEvent&) override;
            void mouseDoubleClick (const juce::MouseEvent&) override;
            void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
            bool keyPressed (const juce::KeyPress&) override;
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

        private:
            [[nodiscard]] double valueToNorm (double v) const noexcept;
            [[nodiscard]] double normToValue (double n) const noexcept;
            [[nodiscard]] double snapValue (double v) const noexcept;
            void commitInlineEditor();

            juce::String title;
            double minValue = 0.0;
            double maxValue = 1.0;
            double defaultValue = 0.0;
            double step = 0.1;
            double value = 0.0;
            bool logScale = false;
            bool hero = false;
            const juce::Colour* arcColour = &ui::colour::accent;
            juce::String overrideText;
            std::function<juce::String (double)> formatter;
            std::function<std::optional<double> (const juce::String&)> parser;

            bool dragging = false;
            bool movedDuringDrag = false;
            double dragStartNorm = 0.0;
            int dragStartY = 0;
            double wheelAccum = 0.0;
            std::unique_ptr<juce::TextEditor> inlineEditor;
        };

        /** Focusable device profile tile with vector icon, active indicator, and accessible name. */
        class DeviceTileButton final : public juce::Button
        {
        public:
            DeviceTileButton (const dsp::TranslateFactoryPreset& preset);
            void setSelectedTile (bool selected);
            [[nodiscard]] bool isSelectedTile() const noexcept { return selected; }
            void paintButton (juce::Graphics&, bool highlighted, bool down) override;
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

        private:
            dsp::TranslateFactoryId factoryId;
            juce::String label;
            bool selected = false;
        };

        /** Interactive Response (dual-axis filter + monitored spectrum + 5 draggable handles)
            and Compare (mint Mix vs dashed amber Reference) graph canvas. */
        class TranslateGraph final : public juce::Component
        {
        public:
            TranslateGraph();

            void setMode (bool isCompare) { compareMode = isCompare; repaint(); }
            [[nodiscard]] bool isCompareMode() const noexcept { return compareMode; }
            void setProfile (const dsp::TranslateProfile& p, bool active, double sampleRate);
            void setCurves (const TranslationAnalysis::Curves& c);
            void setReferenceStatus (bool hasRef, bool pastEof, const juce::String& notice);

            std::function<void()> onGestureBegin;
            std::function<void (const dsp::TranslateProfile&)> onProfileEdited;
            std::function<void()> onGestureEnd;
            std::function<void()> onLoadReference;

            void paint (juce::Graphics&) override;
            void resized() override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;
            void mouseUp (const juce::MouseEvent&) override;
            void mouseDoubleClick (const juce::MouseEvent&) override;

        private:
            enum class Handle { none = -1, lowCut = 0, highCut = 1, bass = 2, presence = 3, air = 4 };

            [[nodiscard]] juce::Rectangle<float> plotRect() const noexcept;
            [[nodiscard]] float freqToX (double hz, juce::Rectangle<float> r) const noexcept;
            [[nodiscard]] double xToFreq (float x, juce::Rectangle<float> r) const noexcept;
            [[nodiscard]] float filterDbToY (double db, juce::Rectangle<float> r) const noexcept;
            [[nodiscard]] double yToFilterDb (float y, juce::Rectangle<float> r) const noexcept;
            [[nodiscard]] float specDbToY (double db, juce::Rectangle<float> r) const noexcept;
            [[nodiscard]] juce::Point<float> handlePoint (Handle h, juce::Rectangle<float> r) const noexcept;
            [[nodiscard]] Handle hitTestHandle (juce::Point<float> pos) const noexcept;

            bool compareMode = false;
            bool activeProfile = false;
            bool hasReference = false;
            bool refPastEof = false;
            juce::String refNotice;
            double sampleRate = 48000.0;
            dsp::TranslateProfile profile {};
            dsp::TranslateFilterChain chain {};
            TranslationAnalysis::Curves curves {};
            Handle hoverHandle = Handle::none;
            Handle dragHandle = Handle::none;
            bool mouseInside = false;
            juce::Point<float> mousePos {};
            juce::TextButton loadRefInlineButton { "Load reference..." };
        };

        explicit MrTranslatePanel (Studio&);
        ~MrTranslatePanel() override;

        /** Enters expanded monitor-only Mr Translate workspace (opens bypassed in clean Mix by default). */
        void enterWorkspace (bool transferFromLegacyRef = false);
        /** Exits cleanly: disengages audition, returns to Mix + bypass, stops analysis, keeps transport. */
        void exitWorkspace (bool invokeBackCallback = true);
        [[nodiscard]] bool isWorkspaceOpen() const noexcept { return workspaceOpen; }

        /** Notifies the panel that MasterView loaded/cleared or updated the shared Reference track. */
        void syncReferenceAvailability();

        /** Callbacks coordinated with MasterView / MainComponent. */
        std::function<void()> onBackToVerify;
        std::function<void()> onLoadReference;
        std::function<void()> onOpenHelp;

        // UI & programmatic accessors for QA / automated tests
        void selectDeviceTile (std::size_t tileIndex);
        void selectFactoryPreset (const std::string& key);
        void selectUserPreset (const std::string& id);
        void setActiveAudition (bool on);
        /** Shows Off when recording, a song change or an audio restart switched the engine off (timer). */
        void syncLiveStateFromEngine();
        void setSource (dsp::TranslateSource source);
        void setActiveBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActivePreset();
        void saveCurrentAsUserPreset (const juce::String& name);
        void deleteActiveUserPreset();
        [[nodiscard]] bool canLocalUndo() const noexcept { return ! localUndoStack.empty(); }
        [[nodiscard]] bool canLocalRedo() const noexcept { return ! localRedoStack.empty(); }
        bool localUndo();
        bool localRedo();

        [[nodiscard]] dsp::TranslateProfile currentProfile() const noexcept { return prefs.currentBank().profile; }
        [[nodiscard]] const TranslatePreferences& preferences() const noexcept { return prefs; }
        [[nodiscard]] dsp::TranslateSource currentSource() const noexcept { return liveSource; }
        [[nodiscard]] bool isActiveAudition() const noexcept { return liveActive; }

        [[nodiscard]] TranslateDial& dial (DialId id) noexcept { return *dials[static_cast<std::size_t> (id)]; }
        [[nodiscard]] DeviceTileButton& deviceTile (std::size_t i) noexcept { return *tiles[i]; }
        [[nodiscard]] juce::TextButton& backButtonComponent() noexcept { return backButton; }
        [[nodiscard]] juce::TextButton& activeButtonComponent() noexcept { return activeButton; }
        [[nodiscard]] juce::TextButton& copyBankButtonComponent() noexcept { return copyBankButton; }
        [[nodiscard]] juce::TextButton& matchButtonComponent() noexcept { return matchButton; }
        [[nodiscard]] juce::TextButton& monoButtonComponent() noexcept { return monoButton; }
        [[nodiscard]] ui::Segmented& sourceSegmentedComponent() noexcept { return sourceSeg; }
        [[nodiscard]] ui::Segmented& bankSegmentedComponent() noexcept { return bankSeg; }

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;

    private:
        void timerCallback() override;
        void pushLiveStateToEngine();
        void refreshUiFromState();
        void pushLocalUndoCheckpoint();
        void showPresetMenu();
        void showMoreMenu();
        void promptSaveUserPreset();
        void applyProfileEdit (const dsp::TranslateProfile& next, bool fromDialWheel = false);
        [[nodiscard]] juce::String activePresetDisplayName() const;
        [[nodiscard]] juce::String activeDeviceTitle() const;
        [[nodiscard]] juce::String activeListeningPrompt() const;
        void styleAccentToggle (juce::TextButton& b, bool on);
        void engageForChosenDevice();

        Studio& studio;
        TranslatePreferences prefs;
        bool workspaceOpen = false;
        bool liveActive = false;
        dsp::TranslateSource liveSource = dsp::TranslateSource::mix;
        double uiScale = 1.0;
        bool compactControlsTab = false;
        juce::String transientNotice;

        // Local Translate undo/redo (strictly separate from song undo, never dirties song)
        std::vector<TranslatePreferences> localUndoStack;
        std::vector<TranslatePreferences> localRedoStack;
        juce::uint32 lastWheelUndoMs = 0;
        bool wheelCoalescing = false;

        // Background bounded FFT worker & telemetry cache
        TranslationAnalysis analysis;
        dsp::TranslateMonitor::AnalysisTap tapScratch;
        dsp::TranslateTelemetry lastTelemetry {};
        std::uint64_t lastCurveRevision = 0;

        // Header controls
        juce::TextButton backButton { "<  Back to Verify" };
        ui::Segmented sourceSeg { { { "Mix", {}, "Audition your mix through the selected device simulation" },
                                    { "Reference", {}, "Audition the loaded reference track synced to the DAW playhead" } } };
        juce::TextButton presetButton { "Phone" };
        ui::Segmented bankSeg { { { "A", {}, "Monitor bank A" },
                                  { "B", {}, "Monitor bank B" } } };
        juce::TextButton copyBankButton { "A -> B" };
        juce::TextButton activeButton { "Off" };
        juce::TextButton moreButton { "..." };

        // Compact-height tab switcher (Graph | Controls) shown only when viewport height is tight
        ui::Segmented compactSectionSeg { { { "Graph", {}, "Response and Compare graph + status" },
                                            { "Controls", {}, "Seven device tone and monitor level dials" } } };

        // 6 Device Tiles
        std::array<std::unique_ptr<DeviceTileButton>, dsp::translateTileCount> tiles;

        // Graph card
        ui::Segmented graphTabSeg { { { "Response", {}, "Device filter response and monitored output spectrum" },
                                      { "Compare", {}, "Aligned Mix vs Reference spectra under the same profile" } } };
        TranslateGraph graph;

        // Status card controls
        juce::TextButton matchButton { "Match levels" };
        juce::TextButton monoButton { "Mono" };

        // 7 Rotary Dials
        std::array<std::unique_ptr<TranslateDial>, static_cast<std::size_t> (DialId::count)> dials;

        // Cached layout rectangles for paint()
        juce::Rectangle<int> headerArea;
        juce::Rectangle<int> titleBadgeArea;
        juce::Rectangle<int> graphCardArea;
        juce::Rectangle<int> statusCardArea;
        juce::Rectangle<int> controlsCardArea;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTranslatePanel)
    };
}
