#pragma once

#include "ViewUtils.h"

#include <ms/dsp/DeReverb.h>
#include <ms/dsp/MouthRepair.h>
#include <ms/dsp/SpectralRepair.h>

namespace ms::app
{
    /** The audio clip editor: the selected audio clip's sound as a large waveform.
        Drag to select a range, then cut, copy, paste, delete, silence, crop, fade,
        normalize, reverse, change gain or flip polarity. Every edit writes a new file next
        to the song (the original recording is kept), so Undo restores it exactly. */
    class AudioEditorView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        explicit AudioEditorView (Studio&);
        ~AudioEditorView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

        /** Selects a range in seconds from the clip's start (for screenshots and tests). */
        void setSelection (double fromSeconds, double toSeconds);
        /** Opens Spectral Repair spectrogram mode with a rectangular selection (for screenshots and tests). */
        void openSpectralRepairForPreview (double fromSeconds, double toSeconds, float lowHz, float highHz);
        /** Opens Mr DeReverb room-tail reduction bar and estimates decay (for screenshots and tests). */
        void openDeReverbForPreview();
        /** Opens Mouth Click & Plosive Repair review mode and scans events (for screenshots and tests). */
        void openMouthRepairForPreview();

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void timerCallback() override;
        void refresh();

        [[nodiscard]] model::Clip* clip() const;
        /** Seconds the clip plays (its window on the file). */
        [[nodiscard]] double clipSeconds() const;
        [[nodiscard]] juce::Rectangle<int> waveArea() const;
        [[nodiscard]] juce::Rectangle<int> toolbarArea() const;
        [[nodiscard]] juce::Rectangle<int> spectralBarArea() const;
        [[nodiscard]] juce::Rectangle<int> freqAxisArea() const;
        [[nodiscard]] double xToSeconds (float x) const;
        [[nodiscard]] float secondsToX (double seconds) const;
        [[nodiscard]] float yToHz (float y) const;
        [[nodiscard]] float hzToY (float hz) const;
        [[nodiscard]] bool hasRange() const noexcept;
        [[nodiscard]] bool hasSpectralSelection() const noexcept;
        [[nodiscard]] dsp::spectralRepair::Request buildSpectralRequest (dsp::spectralRepair::Operation opOverride, bool useOverride) const;
        void rebuildSpectrogramImage();
        void previewSpectral (bool removedOnly);
        void stopSpectralPreview();
        void applySpectral();
        void clearSpectralSelection();

        // F04 · Room Tail Reduction — Mr DeReverb (ADR-0155)
        [[nodiscard]] juce::Rectangle<int> deReverbBarArea() const;
        [[nodiscard]] dsp::deReverb::Request buildDeReverbRequest (bool removedOnly) const;
        void estimateDeReverb();
        void previewDeReverb (bool removedOnly);
        void stopDeReverbPreview();
        void applyDeReverb();

        // F05 · Mouth Click & Plosive Repair (ADR-0156)
        [[nodiscard]] juce::Rectangle<int> mouthBarArea() const;
        void scanMouthEvents();
        void selectMouthEvent (int index);
        void toggleCurrentMouthEventAccepted();
        void previewMouthRepair (bool removedOnly);
        void stopMouthPreview();
        void applyMouthRepair (bool selectedOnly);

        void run (AudioEdit op, float amount = 0.0f);
        void cut();
        void copy();
        void paste();
        void showNormalizeMenu();
        void showGainMenu();
        void showProcessMenu();
        void showClipMenu();
        void askSourceTempo();
        void togglePlay();
        /** Runs an edit on the selection, or on the whole clip when nothing is selected. */
        void runOnSelectionOrClip (AudioEdit op);
        /** Runs a prepared edit, asking first when other clips play the same file. */
        void submit (const AudioEditRequest&);
        void after (const AudioEditRequest&, double from, double to);
        [[nodiscard]] double snapped (double seconds) const;
        void updateFileInfo();
        void drawChannels (juce::Graphics&, const model::Clip&, juce::Rectangle<float> area, juce::Colour tint) const;
        void zoomToFit();
        void updateButtons();

        Studio& studio;
        model::Id clipId = model::invalidId;
        double viewStart = 0.0, viewLength = 1.0;   // seconds from the clip's start
        double selFrom = 0.0, selTo = 0.0;          // a cursor when equal
        double anchor = 0.0;
        bool dragging = false;
        double lastPlayhead = -1.0;
        FadeCurve curve = FadeCurve::smooth;
        bool splitChannels = false;
        std::string infoFile;      // the file fileInfo describes
        juce::String fileInfo;     // "WAV, 48 kHz, 24-bit, stereo"
        double fileSeconds = 0.0;

        juce::Label clipLabel;
        juce::TextButton cutButton { "Cut" }, copyButton { "Copy" }, pasteButton { "Paste" }, deleteButton { "Delete" },
                         silenceButton { "Silence" }, cropButton { "Crop" },
                         fadeInButton { "Fade in" }, fadeOutButton { "Fade out" },
                         normalizeButton { "Normalize" }, reverseButton { "Reverse" }, invertButton { "Invert" },
                         gainButton { "Gain" }, fitButton { "Fit" },
                         processButton { "Process" }, clipButton { "Clip" }, playButton { "Play" }, splitButton { "L/R" },
                         spectralButton { "Spectral" }, deReverbButton { "DeReverb" }, mouthButton { "Mouth" };
        juce::ComboBox curveBox, snapBox;

        // F02 · Spectral Repair controls & state (ADR-0153)
        bool spectralMode = false;
        dsp::spectralRepair::SelectionShape specTool = dsp::spectralRepair::SelectionShape::rectangle;
        float specMinHz = 40.0f, specMaxHz = 20000.0f;
        float specSelLowHz = 0.0f, specSelHighHz = 0.0f, specAnchorHz = 0.0f;
        std::vector<std::pair<double, float>> specPolygon;
        std::string specSelSourceFile;
        std::uint64_t specSelRevision = 0;
        bool specPreviewActive = false;
        bool specPreviewRemoved = false;
        juce::File specPreviewFile;
        juce::String specStatus;

        // Cached spectrogram image (regenerated only when source, zoom, or size changes)
        juce::Image specImage;
        std::string specCacheFile;
        double specCacheStart = -1.0, specCacheLength = -1.0;
        float specCacheMinHz = -1.0f, specCacheMaxHz = -1.0f;
        int specCacheW = 0, specCacheH = 0;
        juce::String specCacheLookId;

        juce::ComboBox specToolBox, specOpBox, specAttenBox, specFeatherBox;
        juce::TextButton specPreviewBtn { "Preview" }, specRemovedBtn { "Removed" },
                         specApplyBtn { "Apply" }, specClearBtn { "Clear" };

        // F04 · Room Tail Reduction — Mr DeReverb controls & state (ADR-0155)
        bool deReverbMode = false;
        bool deReverbPreviewActive = false;
        bool deReverbPreviewRemoved = false;
        juce::File deReverbPreviewFile;
        dsp::deReverb::DecayEstimate deReverbEstimate;
        std::string deReverbEstimateFile;
        juce::String deReverbStatus;
        juce::ComboBox deRevRedBox, deRevDryBox;
        juce::TextButton deRevEstBtn { "Estimate" }, deRevPrevBtn { "Preview" },
                         deRevRemBtn { "Removed" }, deRevApplyBtn { "Apply" };

        // F05 · Mouth Click & Plosive Repair controls & state (ADR-0156)
        bool mouthMode = false;
        bool mouthPreviewActive = false;
        bool mouthPreviewRemoved = false;
        juce::File mouthPreviewFile;
        std::vector<dsp::mouthRepair::Event> mouthEvents;
        double mouthScanSampleRate = 48000.0;
        std::string mouthScanFile;
        int selectedMouthIdx = -1;
        juce::String mouthStatus;
        juce::TextButton mouthScanBtn { "Scan" }, mouthPrevEvBtn { "Prev" }, mouthNextEvBtn { "Next" },
                         mouthToggleBtn { "Skip" }, mouthPreviewBtn { "Preview" }, mouthRemBtn { "Removed" },
                         mouthApplyOneBtn { "Apply One" }, mouthApplyAllBtn { "Apply Accepted" };

        juce::String emptyText;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEditorView)
    };
}
