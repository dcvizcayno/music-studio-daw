#pragma once

#include "MvsPresetFormat.h"
#include "MvsProductInfo.h"

#include <ms/dsp/MrSoother.h>
#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ms::mvs
{
    struct HostCapabilities
    {
        bool isStandalone         = false;
        bool isPlugin             = false;
        bool canRecordAudio       = false;
        bool canSyncSongInfo      = false;
        bool hasHostTransport     = false;
        bool hasExternalSidechain = false;
    };

    struct StandaloneStatus
    {
        bool playing = false;
        bool recording = false;
        bool armed = false;
        bool monitorEnabled = false;
        bool outputMuted = true;
        bool loopEnabled = false;
        bool feedbackRiskWarning = false;
        double positionSec = 0.0;
        double durationSec = 0.0;
        double bpm = 120.0;
        int activeTakeIndex = -1;
        int takeCount = 0;
        std::string deviceSummary;
        std::string sessionName;
        bool sessionDirty = false;
        bool readOnlyNewerSchema = false;
    };

    /** Pure abstract bridge connecting the shared 6-workspace MvsEditorComponent
        to either MrVocalStudioPlugin (VST3/AU) or MrVocalStudioApp (Standalone). */
    class MvsHostBridge
    {
    public:
        virtual ~MvsHostBridge() = default;

        [[nodiscard]] virtual HostCapabilities capabilities() const noexcept = 0;

        // ---- Outer Parameters & Global Bypass ------------------------------------------------
        [[nodiscard]] virtual float getOuterParam (int index) const noexcept = 0;
        virtual void setOuterParam (int index, float value) = 0;
        virtual void beginParamGesture (int /*pluginParamIndex*/) {}
        virtual void endParamGesture (int /*pluginParamIndex*/) {}

        [[nodiscard]] virtual bool isBypassed() const noexcept = 0;
        virtual void setBypassed (bool bypassed) = 0;

        // ---- Signal Rack Configuration -------------------------------------------------------
        [[nodiscard]] virtual ms::dsp::mrVocalStudio::RackState readRackState() const = 0;
        virtual bool applyRackState (const ms::dsp::mrVocalStudio::RackState& state, std::string* errorOut = nullptr) = 0;

        virtual std::string insertChild (std::string_view effectType, int insertIndex = -1, std::string* errorOut = nullptr) = 0;
        virtual bool removeChild (std::string_view childId) = 0;
        virtual bool moveChild (std::string_view childId, int newIndex) = 0;
        virtual bool setChildBypass (std::string_view childId, bool bypassed) = 0;
        virtual bool setChildLocked (std::string_view childId, bool locked) = 0;
        virtual bool setChildMacroLinked (std::string_view childId, bool linked) = 0;
        virtual bool setChildParam (std::string_view childId, std::string_view paramId, float value) = 0;
        [[nodiscard]] virtual std::optional<float> getChildParam (std::string_view childId, std::string_view paramId) const = 0;
        virtual bool applyChildPreset (std::string_view childId, std::string_view presetId) = 0;

        virtual void setSoloChild (std::string_view childId) = 0;
        [[nodiscard]] virtual std::string soloChildId() const = 0;
        virtual void setSootherAudition (std::string_view childId, ms::dsp::mrSoother::AuditionMode mode, int listenBand = 0) = 0;
        virtual void clearTemporaryMonitorModes() = 0;

        virtual void captureAbSlot (int slot) = 0;
        virtual void switchAbSlot (int slot) = 0;
        virtual void copyAbSlot (int fromSlot, int toSlot) = 0;
        virtual void resetClip() = 0;

        // ---- Real-Time Telemetry -------------------------------------------------------------
        [[nodiscard]] virtual ms::dsp::mrVocalStudio::Telemetry readTelemetry() const noexcept = 0;

        // ---- Presets -------------------------------------------------------------------------
        virtual bool loadFactoryPreset (std::string_view presetId) = 0;
        virtual void loadInitPreset() = 0;
        [[nodiscard]] virtual PresetFileData exportPresetData (std::string_view name,
                                                               std::string_view role,
                                                               std::string_view collection) const = 0;
        virtual bool importPresetData (const PresetFileData& data, std::string* errorOut = nullptr) = 0;

        // ---- Local Analysis, Key Finder, Reference Match & Moments ---------------------------
        virtual void triggerAnalyze() = 0;
        virtual void triggerKeyFinder() = 0;
        virtual void triggerReferenceMatch (const std::vector<float>& refL,
                                            const std::vector<float>& refR,
                                            double refSampleRate,
                                            const ms::dsp::mrVocalStudio::ReferenceMatchOptions& options) = 0;
        virtual void cancelBackgroundAnalysis() = 0;
        [[nodiscard]] virtual bool isAnalysisBusy() const noexcept = 0;

        [[nodiscard]] virtual std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> lastTakeAnalysis() const = 0;
        virtual void applyTakeAnalysis (float analyzerMix01, const ms::dsp::mrVocalStudio::AnalysisApplySelection& sel) = 0;

        [[nodiscard]] virtual std::optional<ms::dsp::mrVocalStudio::AudioKeyAnalysis> lastKeyAnalysis() const = 0;
        virtual void applyDetectedKey (int tonic, int scaleIndex) = 0;

        [[nodiscard]] virtual std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> lastReferenceReport() const = 0;
        virtual void applyReferenceMatch (float strength01) = 0;
        virtual void restoreReferenceMatch() = 0;

        virtual void triggerMoment (ms::dsp::mrVocalStudio::MomentKind kind) = 0;

        // ---- Assignable Host Automation Slots (16 slots) -------------------------------------
        [[nodiscard]] virtual AssignableMap getAssignableMap() const = 0;
        virtual bool setAssignableBinding (int slotIndex, const AssignableBinding& binding) = 0;
        virtual void clearAssignableBinding (int slotIndex) = 0;

        // ---- Optional Standalone Transport / Device / Session / Export Hooks -----------------
        [[nodiscard]] virtual StandaloneStatus standaloneStatus() const { return {}; }
        virtual void standalonePlayToggle() {}
        virtual void standaloneStop() {}
        virtual void standaloneRecordToggle() {}
        virtual void standaloneArmToggle() {}
        virtual void standaloneMonitorToggle() {}
        virtual void standaloneOpenAudioSettings() {}
        virtual void standaloneSaveSession() {}
        virtual void standaloneOpenSession() {}
        virtual void standaloneExportAudio() {}
    };
}
