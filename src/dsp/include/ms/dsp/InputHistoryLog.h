#pragma once

#include <ms/dsp/AudioLog.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace ms::dsp
{
    /** Why a discontinuity split the retrospective input history into separate segments (P3-F01). */
    enum class InputGapReason
    {
        droppedBlocks,
        deviceDiscontinuity,
        rateChanged,
        deviceRestarted,
    };

    [[nodiscard]] const char* inputGapReasonText (InputGapReason) noexcept;

    /** Timeline metadata stamped per audio callback block on the selected physical input. */
    struct InputHistoryBlockMeta
    {
        std::uint64_t sequence = 0;
        std::uint64_t deviceFrame = 0;
        std::int32_t numFrames = 0;
        double sampleRate = 0.0;
        double startBeat = 0.0;
        double endBeat = 0.0;
        double bpm = 120.0;
        std::uint64_t transportEpoch = 0;
        bool transportPlaying = false;
        bool loopWrapped = false;
    };

    /** One contiguous run of captured physical input samples (no dropped blocks or device jumps). */
    struct InputHistorySegment
    {
        std::vector<float> left;
        std::vector<float> right;   ///< empty for mono capture (numChannels == 1)
        int numChannels = 1;
        double sampleRate = 48000.0;
        std::uint64_t startSequence = 0;
        std::uint64_t endSequence = 0;
        std::uint64_t startDeviceFrame = 0;
        std::uint64_t endDeviceFrame = 0;
        std::vector<InputHistoryBlockMeta> blocks;

        [[nodiscard]] std::int64_t numFrames() const noexcept { return static_cast<std::int64_t> (left.size()); }
    };

    /** Recorded discontinuity between two contiguous segments. Disconnected audio is never joined. */
    struct InputHistoryGap
    {
        size_t beforeSegment = 0;
        size_t afterSegment = 0;
        std::uint64_t missingFrames = 0;
        InputGapReason reason = InputGapReason::droppedBlocks;
    };

    /** Immutable snapshot of the volatile retrospective input history, safe for UI preview and recovery. */
    struct InputHistorySnapshot
    {
        std::vector<InputHistorySegment> segments;
        std::vector<InputHistoryGap> gaps;
        double sampleRate = 0.0;
        int numChannels = 1;
        std::int64_t totalFrames = 0;

        [[nodiscard]] bool empty() const noexcept { return totalFrames <= 0 || segments.empty(); }
        [[nodiscard]] bool hasGaps() const noexcept { return ! gaps.empty(); }
        [[nodiscard]] double durationSeconds() const noexcept
        {
            return sampleRate > 0.0 ? static_cast<double> (totalFrames) / sampleRate : 0.0;
        }

        /** Result of inspecting and extracting [startFrame, endFrame) across the snapshot timeline. */
        struct RangeExtraction
        {
            bool valid = false;
            bool crossesGap = false;
            bool unambiguousOriginalPlacement = false;
            bool hadLoopWrap = false;
            bool hadTempoChange = false;
            std::string placementReason;
            double originalStartBeat = 0.0;
            double durationSeconds = 0.0;
            std::int64_t numFrames = 0;
            int numChannels = 1;
            std::vector<float> left;
            std::vector<float> right;
        };

        /** Extracts [startFrame, endFrame) in snapshot-local frame coordinates (concatenated segment frames).
            Refuses to silently stitch across a gap: when the range spans a gap, `crossesGap` is true
            and `valid` is false. */
        [[nodiscard]] RangeExtraction extractRange (std::int64_t startFrame, std::int64_t endFrame) const;

        /** Returns the frame span [first, last) of the most recent contiguous segment containing audible signal,
            or the audible span within the last segment when gaps are present. */
        [[nodiscard]] AudibleSpan findAudibleSpan (float threshold = 1.0e-4f, double padSeconds = 0.25) const noexcept;

        /** Returns the [first, last) frame span of the latest contiguous segment (gap-free). */
        [[nodiscard]] AudibleSpan latestContiguousSpan() const noexcept;
    };

    /** Retrospective physical-input ring buffer (P3-F01).

        Architecture:
        - Strictly independent from the master AudioLog (ADR-0084) and MIDI score log.
        - Default state is OFF with zero bytes allocated and zero samples retained.
        - Audio thread (`writeBlock`) pushes samples + timeline metadata into a bounded, wait-free
          SPSC staging ring (zero locks, zero allocations, zero skipped blocks during UI snapshot).
        - Message thread (`drain` / `snapshot`) drains blocks into the bounded retained history ring,
          splitting into separate `InputHistorySegment`s whenever a sequence jump, device-frame gap,
          rate change, or device restart occurs. Disconnected audio is never joined silently. */
    class InputHistoryLog
    {
    public:
        InputHistoryLog() = default;
        ~InputHistoryLog() = default;
        InputHistoryLog (const InputHistoryLog&) = delete;
        InputHistoryLog& operator= (const InputHistoryLog&) = delete;

        /** Exact bounded RAM estimate in bytes: sampleRate * channels * seconds * sizeof(float)
            plus bounded staging ring overhead. Returns 0 when disabled / invalid. */
        [[nodiscard]] static std::uint64_t estimatedMemoryBytes (double sampleRate, int numChannels,
                                                                 double durationSeconds) noexcept;

        /** Pure sample-payload byte estimate: sampleRate * storedChannels * seconds * sizeof(float). */
        [[nodiscard]] static std::uint64_t payloadMemoryBytes (double sampleRate, int numChannels,
                                                               double durationSeconds) noexcept;

        /** Configures capture parameters and allocates (or frees when disabled/0) bounded buffers.
            Clears any previous volatile history when sample rate, channel count, or enabled state
            changes. Message thread only. */
        void configure (bool enabled, double sampleRate, int numChannels, double durationSeconds);

        /** Clears all volatile captured audio and resets sequence tracking without changing settings.
            Message thread only. */
        void clear();

        /** Flags an explicit device interruption/restart so the next captured block starts a new
            segment with a recorded gap rather than stitching across the outage. Message thread only. */
        void markDeviceDiscontinuity (InputGapReason reason = InputGapReason::deviceRestarted);

        /** Audio thread only. Wait-free, lock-free, allocation-free.
            When disabled, returns immediately and retains zero samples.
            `ch1` may be nullptr for mono capture. */
        void writeBlock (const float* ch0, const float* ch1, int numFrames,
                         double startBeat, double endBeat, double bpm,
                         bool transportPlaying, bool loopWrapped,
                         std::uint64_t transportEpoch) noexcept;

        /** Drains pending blocks from the SPSC staging ring into the bounded message-thread history.
            Message thread only. */
        void drain();

        /** Drains and returns an immutable snapshot for preview or explicit recovery.
            Message thread only. */
        [[nodiscard]] InputHistorySnapshot snapshot();

        [[nodiscard]] bool isEnabled() const noexcept { return enabledFlag.load (std::memory_order_acquire); }
        [[nodiscard]] double sampleRate() const noexcept { return configuredRate; }
        [[nodiscard]] int numChannels() const noexcept { return configuredChannels; }
        [[nodiscard]] double capacitySeconds() const noexcept { return configuredSeconds; }
        [[nodiscard]] std::int64_t capacityFrames() const noexcept { return maxRetainedFrames; }
        [[nodiscard]] std::int64_t heldFrames() const noexcept;
        [[nodiscard]] double heldSeconds() const noexcept;
        [[nodiscard]] std::uint64_t droppedBlocks() const noexcept { return droppedCount.load (std::memory_order_relaxed); }
        [[nodiscard]] std::uint64_t memoryBytes() const noexcept { return allocatedBytes; }
        [[nodiscard]] bool hasPendingGaps() const noexcept { return gapCount.load (std::memory_order_relaxed) > 0; }

    private:
        struct StagedMeta
        {
            InputHistoryBlockMeta meta;
            std::uint64_t sampleStart = 0;   ///< monotonic SPSC sample index where this block starts
        };

        void stopAcceptingAndWait() noexcept;
        void trimRetainedToCapacity();

        // Audio-thread synchronization (wait-free on audio thread)
        std::atomic<bool> enabledFlag { false };
        std::atomic<bool> accepting { false };
        std::atomic<std::uint32_t> inWrite { 0 };

        // Lock-free SPSC staging rings (power-of-two sizes)
        std::vector<float> stageLeft;
        std::vector<float> stageRight;
        std::uint64_t stageSampleMask = 0;
        std::uint64_t stageSampleCap = 0;
        std::atomic<std::uint64_t> stageSampleHead { 0 };
        std::atomic<std::uint64_t> stageSampleTail { 0 };

        std::vector<StagedMeta> stageMeta;
        std::uint64_t stageMetaMask = 0;
        std::uint64_t stageMetaCap = 0;
        std::atomic<std::uint64_t> stageMetaHead { 0 };
        std::atomic<std::uint64_t> stageMetaTail { 0 };

        // Audio-thread-owned monotonic counters (reset only when accepting == false)
        std::uint64_t audioNextSeq = 1;
        std::uint64_t audioDeviceFrame = 0;
        std::atomic<std::uint64_t> droppedCount { 0 };

        // Message-thread-owned bounded history
        double configuredRate = 0.0;
        int configuredChannels = 1;
        double configuredSeconds = 0.0;
        std::int64_t maxRetainedFrames = 0;
        std::uint64_t allocatedBytes = 0;

        std::deque<InputHistorySegment> retainedSegments;
        std::vector<InputHistoryGap> retainedGaps;
        std::int64_t retainedFrames = 0;
        std::uint64_t lastDrainedSeq = 0;
        std::uint64_t lastDrainedDeviceEnd = 0;
        double lastDrainedRate = 0.0;
        bool hasPendingExplicitGap = false;
        InputGapReason pendingExplicitGapReason = InputGapReason::deviceRestarted;

        std::atomic<std::int64_t> approxHeldFrames { 0 };
        std::atomic<std::uint64_t> gapCount { 0 };
    };
}
