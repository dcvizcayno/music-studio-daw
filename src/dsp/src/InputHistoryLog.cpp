#include <ms/dsp/InputHistoryLog.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace ms::dsp
{
    namespace
    {
        constexpr double stagingWindowSeconds = 4.0;
        constexpr std::uint64_t minStageSamples = 4096;
        constexpr std::uint64_t stageMetaSlots = 4096;   // power of two

        std::uint64_t nextPowerOfTwo (std::uint64_t v) noexcept
        {
            if (v <= 1)
                return 1;
            --v;
            v |= v >> 1;
            v |= v >> 2;
            v |= v >> 4;
            v |= v >> 8;
            v |= v >> 16;
            v |= v >> 32;
            return v + 1;
        }

        std::uint64_t computeStageSampleCap (double sampleRate, double durationSeconds) noexcept
        {
            if (sampleRate <= 0.0 || durationSeconds <= 0.0)
                return 0;
            const auto targetSeconds = std::min (stagingWindowSeconds, std::max (0.5, durationSeconds));
            const auto frames = static_cast<std::uint64_t> (std::ceil (sampleRate * targetSeconds));
            return nextPowerOfTwo (std::max (minStageSamples, frames));
        }
    }

    const char* inputGapReasonText (InputGapReason r) noexcept
    {
        switch (r)
        {
            case InputGapReason::droppedBlocks:       return "dropped blocks (buffer overflow)";
            case InputGapReason::deviceDiscontinuity: return "audio device frame discontinuity";
            case InputGapReason::rateChanged:         return "sample rate changed";
            case InputGapReason::deviceRestarted:     return "audio device restarted";
        }
        return "discontinuity";
    }

    // ---- InputHistorySnapshot ----------------------------------------------------------------

    InputHistorySnapshot::RangeExtraction InputHistorySnapshot::extractRange (std::int64_t startFrame,
                                                                              std::int64_t endFrame) const
    {
        RangeExtraction out;
        if (empty() || sampleRate <= 0.0)
        {
            out.placementReason = "No captured audio in input history.";
            return out;
        }

        startFrame = std::clamp<std::int64_t> (startFrame, 0, totalFrames);
        endFrame = std::clamp<std::int64_t> (endFrame, 0, totalFrames);
        if (endFrame <= startFrame)
        {
            out.placementReason = "Select a non-empty range to recover.";
            return out;
        }

        // Locate which segment(s) [startFrame, endFrame) touches.
        std::int64_t cursor = 0;
        int firstSeg = -1;
        int lastSeg = -1;
        std::int64_t localStart = 0;
        std::int64_t localEnd = 0;

        for (size_t i = 0; i < segments.size(); ++i)
        {
            const auto segLen = segments[i].numFrames();
            const auto segEnd = cursor + segLen;
            if (firstSeg < 0 && startFrame < segEnd)
            {
                firstSeg = static_cast<int> (i);
                localStart = startFrame - cursor;
            }
            if (endFrame > cursor && endFrame <= segEnd)
            {
                lastSeg = static_cast<int> (i);
                localEnd = endFrame - cursor;
                break;
            }
            cursor = segEnd;
        }

        if (firstSeg < 0 || lastSeg < 0)
        {
            out.placementReason = "Selected range is outside the captured history.";
            return out;
        }

        if (firstSeg != lastSeg)
        {
            out.crossesGap = true;
            out.valid = false;
            out.placementReason = "Selection crosses a recording gap. Choose a continuous range inside one segment.";
            return out;
        }

        const auto& seg = segments[static_cast<size_t> (firstSeg)];
        const auto count = localEnd - localStart;
        if (count <= 0 || localStart < 0 || localEnd > seg.numFrames())
        {
            out.placementReason = "Selected range is empty.";
            return out;
        }

        out.valid = true;
        out.numFrames = count;
        out.numChannels = seg.numChannels;
        out.durationSeconds = static_cast<double> (count) / seg.sampleRate;
        out.left.assign (seg.left.begin() + localStart, seg.left.begin() + localEnd);
        if (seg.numChannels >= 2 && seg.right.size() == seg.left.size())
            out.right.assign (seg.right.begin() + localStart, seg.right.begin() + localEnd);

        // Evaluate timeline continuity strictly across the blocks overlapping [localStart, localEnd).
        bool allPlaying = true;
        bool singleEpoch = true;
        bool sawAnyBlock = false;
        std::uint64_t epoch = 0;
        double firstBpm = 0.0;
        double prevEndBeat = 0.0;
        bool monotonicBeats = true;

        std::int64_t blockCursor = 0;
        for (const auto& b : seg.blocks)
        {
            const auto bStart = blockCursor;
            const auto bEnd = blockCursor + b.numFrames;
            blockCursor = bEnd;

            if (bEnd <= localStart || bStart >= localEnd)
                continue;

            if (! sawAnyBlock)
            {
                sawAnyBlock = true;
                epoch = b.transportEpoch;
                firstBpm = b.bpm;
                // Interpolate start beat within the first overlapping block.
                const double frac = b.numFrames > 0
                                        ? static_cast<double> (std::max<std::int64_t> (0, localStart - bStart))
                                              / static_cast<double> (b.numFrames)
                                        : 0.0;
                out.originalStartBeat = b.startBeat + frac * (b.endBeat - b.startBeat);
                prevEndBeat = b.endBeat;
                if (! b.transportPlaying)
                    allPlaying = false;
                if (b.loopWrapped)
                    out.hadLoopWrap = true;
            }
            else
            {
                if (! b.transportPlaying)
                    allPlaying = false;
                if (b.transportEpoch != epoch)
                    singleEpoch = false;
                if (b.loopWrapped || (b.transportPlaying && b.startBeat < prevEndBeat - 1.0e-3))
                    out.hadLoopWrap = true;
                if (std::abs (b.bpm - firstBpm) > 1.0e-3)
                    out.hadTempoChange = true;
                if (b.transportPlaying && std::abs (b.startBeat - prevEndBeat) > 0.25)
                    monotonicBeats = false;
                prevEndBeat = b.endBeat;
            }
        }

        if (! sawAnyBlock)
        {
            out.unambiguousOriginalPlacement = false;
            out.placementReason = "Timeline metadata unavailable — placing at playhead.";
        }
        else if (! allPlaying)
        {
            out.unambiguousOriginalPlacement = false;
            out.placementReason = "Captured while transport was stopped — placing at playhead.";
        }
        else if (out.hadLoopWrap)
        {
            out.unambiguousOriginalPlacement = false;
            out.placementReason = "Selection crosses a loop wrap — placing at playhead.";
        }
        else if (! singleEpoch || ! monotonicBeats)
        {
            out.unambiguousOriginalPlacement = false;
            out.placementReason = "Transport jumped or restarted during selection — placing at playhead.";
        }
        else
        {
            out.unambiguousOriginalPlacement = true;
            out.placementReason = out.hadTempoChange
                                      ? "Continuous playback across a tempo change — original timeline position available."
                                      : "Continuous playback — original timeline position available.";
        }

        return out;
    }

    AudibleSpan InputHistorySnapshot::findAudibleSpan (float threshold, double padSeconds) const noexcept
    {
        if (empty() || sampleRate <= 0.0)
            return {};
        const auto padFrames = static_cast<std::int64_t> (std::llround (std::max (0.0, padSeconds) * sampleRate));

        // Walk segments from newest to oldest so we return a clean, gap-free audible span.
        std::int64_t segStart = totalFrames;
        for (size_t rev = segments.size(); rev > 0; --rev)
        {
            const auto& seg = segments[rev - 1];
            segStart -= seg.numFrames();
            const auto& rRef = seg.right.size() == seg.left.size() ? seg.right : seg.left;
            const auto local = audibleSpan (seg.left, rRef, threshold, padFrames);
            if (local.last > local.first)
                return { segStart + local.first, segStart + local.last };
        }
        return {};
    }

    AudibleSpan InputHistorySnapshot::latestContiguousSpan() const noexcept
    {
        if (empty())
            return {};
        const auto lastLen = segments.back().numFrames();
        return { totalFrames - lastLen, totalFrames };
    }

    // ---- InputHistoryLog ---------------------------------------------------------------------

    std::uint64_t InputHistoryLog::payloadMemoryBytes (double sampleRate, int numChannels,
                                                       double durationSeconds) noexcept
    {
        if (sampleRate <= 0.0 || numChannels <= 0 || durationSeconds <= 0.0)
            return 0;
        const auto ch = static_cast<std::uint64_t> (std::clamp (numChannels, 1, 2));
        const auto frames = static_cast<std::uint64_t> (std::llround (sampleRate * durationSeconds));
        return frames * ch * sizeof (float);
    }

    std::uint64_t InputHistoryLog::estimatedMemoryBytes (double sampleRate, int numChannels,
                                                         double durationSeconds) noexcept
    {
        const auto payload = payloadMemoryBytes (sampleRate, numChannels, durationSeconds);
        if (payload == 0)
            return 0;
        const auto ch = static_cast<std::uint64_t> (std::clamp (numChannels, 1, 2));
        const auto stageSamples = computeStageSampleCap (sampleRate, durationSeconds);
        const auto stageBytes = stageSamples * ch * sizeof (float) + stageMetaSlots * sizeof (StagedMeta);
        return payload + stageBytes;
    }

    void InputHistoryLog::stopAcceptingAndWait() noexcept
    {
        accepting.store (false, std::memory_order_release);
        while (inWrite.load (std::memory_order_acquire) != 0)
            std::this_thread::yield();
    }

    void InputHistoryLog::configure (bool enabled, double sampleRate, int numChannels, double durationSeconds)
    {
        numChannels = std::clamp (numChannels, 1, 2);
        durationSeconds = std::max (0.0, durationSeconds);

        const bool valid = enabled && sampleRate > 0.0 && durationSeconds > 0.0;
        const auto newMaxFrames = valid ? static_cast<std::int64_t> (std::llround (sampleRate * durationSeconds)) : std::int64_t { 0 };

        stopAcceptingAndWait();

        const bool topologyChanged = (! valid)
                                     || (std::abs (sampleRate - configuredRate) > 1.0e-3)
                                     || (numChannels != configuredChannels);

        if (topologyChanged)
        {
            retainedSegments.clear();
            retainedGaps.clear();
            retainedFrames = 0;
            lastDrainedSeq = 0;
            lastDrainedDeviceEnd = 0;
            lastDrainedRate = 0.0;
            hasPendingExplicitGap = false;
            approxHeldFrames.store (0, std::memory_order_relaxed);
            gapCount.store (0, std::memory_order_relaxed);
        }

        stageSampleHead.store (0, std::memory_order_relaxed);
        stageSampleTail.store (0, std::memory_order_relaxed);
        stageMetaHead.store (0, std::memory_order_relaxed);
        stageMetaTail.store (0, std::memory_order_relaxed);
        droppedCount.store (0, std::memory_order_relaxed);

        if (! valid)
        {
            stageLeft.clear();
            stageLeft.shrink_to_fit();
            stageRight.clear();
            stageRight.shrink_to_fit();
            stageMeta.clear();
            stageMeta.shrink_to_fit();
            stageSampleCap = 0;
            stageSampleMask = 0;
            stageMetaCap = 0;
            stageMetaMask = 0;

            configuredRate = 0.0;
            configuredChannels = numChannels;
            configuredSeconds = 0.0;
            maxRetainedFrames = 0;
            allocatedBytes = 0;
            audioNextSeq = 1;
            audioDeviceFrame = 0;
            enabledFlag.store (false, std::memory_order_release);
            return;
        }

        const auto newStageCap = computeStageSampleCap (sampleRate, durationSeconds);
        stageLeft.assign (static_cast<size_t> (newStageCap), 0.0f);
        if (numChannels >= 2)
            stageRight.assign (static_cast<size_t> (newStageCap), 0.0f);
        else
        {
            stageRight.clear();
            stageRight.shrink_to_fit();
        }
        stageSampleCap = newStageCap;
        stageSampleMask = newStageCap - 1;

        stageMeta.assign (static_cast<size_t> (stageMetaSlots), StagedMeta {});
        stageMetaCap = stageMetaSlots;
        stageMetaMask = stageMetaSlots - 1;

        configuredRate = sampleRate;
        configuredChannels = numChannels;
        configuredSeconds = durationSeconds;
        maxRetainedFrames = newMaxFrames;
        allocatedBytes = estimatedMemoryBytes (sampleRate, numChannels, durationSeconds);

        if (topologyChanged)
        {
            audioNextSeq = 1;
            audioDeviceFrame = 0;
        }
        else
        {
            trimRetainedToCapacity();
        }

        enabledFlag.store (true, std::memory_order_release);
        accepting.store (true, std::memory_order_release);
    }

    void InputHistoryLog::clear()
    {
        const bool wasEnabled = enabledFlag.load (std::memory_order_acquire);
        stopAcceptingAndWait();

        stageSampleHead.store (0, std::memory_order_relaxed);
        stageSampleTail.store (0, std::memory_order_relaxed);
        stageMetaHead.store (0, std::memory_order_relaxed);
        stageMetaTail.store (0, std::memory_order_relaxed);
        droppedCount.store (0, std::memory_order_relaxed);
        audioNextSeq = 1;
        audioDeviceFrame = 0;

        retainedSegments.clear();
        retainedGaps.clear();
        retainedFrames = 0;
        lastDrainedSeq = 0;
        lastDrainedDeviceEnd = 0;
        lastDrainedRate = 0.0;
        hasPendingExplicitGap = false;
        approxHeldFrames.store (0, std::memory_order_relaxed);
        gapCount.store (0, std::memory_order_relaxed);

        if (wasEnabled && maxRetainedFrames > 0 && stageSampleCap > 0)
            accepting.store (true, std::memory_order_release);
    }

    void InputHistoryLog::markDeviceDiscontinuity (InputGapReason reason)
    {
        drain();
        if (! retainedSegments.empty())
        {
            hasPendingExplicitGap = true;
            pendingExplicitGapReason = reason;
        }
    }

    void InputHistoryLog::writeBlock (const float* ch0, const float* ch1, int numFrames,
                                      double startBeat, double endBeat, double bpm,
                                      bool transportPlaying, bool loopWrapped,
                                      std::uint64_t transportEpoch) noexcept
    {
        if (numFrames <= 0 || ch0 == nullptr || ! accepting.load (std::memory_order_acquire))
            return;

        inWrite.fetch_add (1, std::memory_order_acq_rel);
        if (! accepting.load (std::memory_order_acquire))
        {
            inWrite.fetch_sub (1, std::memory_order_release);
            return;
        }

        const auto n = static_cast<std::uint64_t> (numFrames);
        const auto sHead = stageSampleHead.load (std::memory_order_relaxed);
        const auto sTail = stageSampleTail.load (std::memory_order_acquire);
        const auto mHead = stageMetaHead.load (std::memory_order_relaxed);
        const auto mTail = stageMetaTail.load (std::memory_order_acquire);

        const auto freeSamples = stageSampleCap - (sHead - sTail);
        const auto freeMeta = stageMetaCap - (mHead - mTail);

        const auto seq = audioNextSeq++;
        const auto devFrame = audioDeviceFrame;
        audioDeviceFrame += n;

        if (n > freeSamples || freeMeta == 0)
        {
            // Staging ring full (e.g. message thread stalled): record explicit drop and advance
            // sequence + deviceFrame so the consumer detects the exact gap and never stitches across it.
            droppedCount.fetch_add (1, std::memory_order_relaxed);
            inWrite.fetch_sub (1, std::memory_order_release);
            return;
        }

        // Write samples into power-of-two staging ring (at most two contiguous runs).
        const auto startIdx = sHead & stageSampleMask;
        const auto firstRun = std::min (n, stageSampleCap - startIdx);
        std::copy (ch0, ch0 + firstRun, stageLeft.begin() + static_cast<std::ptrdiff_t> (startIdx));
        if (firstRun < n)
            std::copy (ch0 + firstRun, ch0 + n, stageLeft.begin());

        if (configuredChannels >= 2)
        {
            const float* srcR = ch1 != nullptr ? ch1 : ch0;
            std::copy (srcR, srcR + firstRun, stageRight.begin() + static_cast<std::ptrdiff_t> (startIdx));
            if (firstRun < n)
                std::copy (srcR + firstRun, srcR + n, stageRight.begin());
        }

        StagedMeta sm;
        sm.sampleStart = sHead;
        sm.meta.sequence = seq;
        sm.meta.deviceFrame = devFrame;
        sm.meta.numFrames = numFrames;
        sm.meta.sampleRate = configuredRate;
        sm.meta.startBeat = startBeat;
        sm.meta.endBeat = endBeat;
        sm.meta.bpm = bpm;
        sm.meta.transportEpoch = transportEpoch;
        sm.meta.transportPlaying = transportPlaying;
        sm.meta.loopWrapped = loopWrapped;

        stageMeta[static_cast<size_t> (mHead & stageMetaMask)] = sm;

        // Publish samples before metadata so consumer acquires complete sample data.
        stageSampleHead.store (sHead + n, std::memory_order_release);
        stageMetaHead.store (mHead + 1, std::memory_order_release);

        inWrite.fetch_sub (1, std::memory_order_release);
    }

    void InputHistoryLog::drain()
    {
        if (! enabledFlag.load (std::memory_order_acquire) || stageMetaCap == 0 || stageSampleCap == 0)
            return;

        auto mTail = stageMetaTail.load (std::memory_order_relaxed);
        const auto mHead = stageMetaHead.load (std::memory_order_acquire);
        if (mTail == mHead)
            return;

        auto sTail = stageSampleTail.load (std::memory_order_relaxed);

        while (mTail < mHead)
        {
            const auto sm = stageMeta[static_cast<size_t> (mTail & stageMetaMask)];
            const auto n = static_cast<std::uint64_t> (std::max (0, sm.meta.numFrames));

            bool startNewSegment = retainedSegments.empty();
            InputGapReason gapReason = InputGapReason::droppedBlocks;
            std::uint64_t missingFrames = 0;

            if (! retainedSegments.empty())
            {
                if (hasPendingExplicitGap)
                {
                    startNewSegment = true;
                    gapReason = pendingExplicitGapReason;
                    missingFrames = sm.meta.deviceFrame > lastDrainedDeviceEnd
                                        ? (sm.meta.deviceFrame - lastDrainedDeviceEnd)
                                        : 0;
                    hasPendingExplicitGap = false;
                }
                else if (lastDrainedRate > 0.0 && std::abs (sm.meta.sampleRate - lastDrainedRate) > 1.0e-3)
                {
                    startNewSegment = true;
                    gapReason = InputGapReason::rateChanged;
                }
                else if (lastDrainedSeq > 0 && sm.meta.sequence != lastDrainedSeq + 1)
                {
                    startNewSegment = true;
                    gapReason = InputGapReason::droppedBlocks;
                    missingFrames = sm.meta.deviceFrame > lastDrainedDeviceEnd
                                        ? (sm.meta.deviceFrame - lastDrainedDeviceEnd)
                                        : 0;
                }
                else if (lastDrainedSeq > 0 && sm.meta.deviceFrame != lastDrainedDeviceEnd)
                {
                    startNewSegment = true;
                    gapReason = InputGapReason::deviceDiscontinuity;
                    missingFrames = sm.meta.deviceFrame > lastDrainedDeviceEnd
                                        ? (sm.meta.deviceFrame - lastDrainedDeviceEnd)
                                        : 0;
                }
            }
            else
            {
                hasPendingExplicitGap = false;
            }

            if (startNewSegment)
            {
                if (! retainedSegments.empty())
                {
                    InputHistoryGap gap;
                    gap.beforeSegment = retainedSegments.size() - 1;
                    gap.afterSegment = retainedSegments.size();
                    gap.missingFrames = missingFrames;
                    gap.reason = gapReason;
                    retainedGaps.push_back (gap);
                }
                InputHistorySegment seg;
                seg.numChannels = configuredChannels;
                seg.sampleRate = sm.meta.sampleRate;
                seg.startSequence = sm.meta.sequence;
                seg.endSequence = sm.meta.sequence;
                seg.startDeviceFrame = sm.meta.deviceFrame;
                seg.endDeviceFrame = sm.meta.deviceFrame;
                retainedSegments.push_back (std::move (seg));
            }

            auto& seg = retainedSegments.back();
            const auto oldSize = seg.left.size();
            seg.left.resize (oldSize + static_cast<size_t> (n));
            const auto startIdx = sm.sampleStart & stageSampleMask;
            const auto firstRun = std::min (n, stageSampleCap - startIdx);
            std::copy (stageLeft.begin() + static_cast<std::ptrdiff_t> (startIdx),
                       stageLeft.begin() + static_cast<std::ptrdiff_t> (startIdx + firstRun),
                       seg.left.begin() + static_cast<std::ptrdiff_t> (oldSize));
            if (firstRun < n)
                std::copy (stageLeft.begin(), stageLeft.begin() + static_cast<std::ptrdiff_t> (n - firstRun),
                           seg.left.begin() + static_cast<std::ptrdiff_t> (oldSize + firstRun));

            if (configuredChannels >= 2)
            {
                seg.right.resize (oldSize + static_cast<size_t> (n));
                std::copy (stageRight.begin() + static_cast<std::ptrdiff_t> (startIdx),
                           stageRight.begin() + static_cast<std::ptrdiff_t> (startIdx + firstRun),
                           seg.right.begin() + static_cast<std::ptrdiff_t> (oldSize));
                if (firstRun < n)
                    std::copy (stageRight.begin(), stageRight.begin() + static_cast<std::ptrdiff_t> (n - firstRun),
                               seg.right.begin() + static_cast<std::ptrdiff_t> (oldSize + firstRun));
            }

            seg.endSequence = sm.meta.sequence;
            seg.endDeviceFrame = sm.meta.deviceFrame + n;
            seg.blocks.push_back (sm.meta);

            retainedFrames += static_cast<std::int64_t> (n);
            lastDrainedSeq = sm.meta.sequence;
            lastDrainedDeviceEnd = sm.meta.deviceFrame + n;
            lastDrainedRate = sm.meta.sampleRate;

            sTail = sm.sampleStart + n;
            ++mTail;
        }

        stageSampleTail.store (sTail, std::memory_order_release);
        stageMetaTail.store (mTail, std::memory_order_release);

        trimRetainedToCapacity();
    }

    void InputHistoryLog::trimRetainedToCapacity()
    {
        if (maxRetainedFrames <= 0)
        {
            retainedSegments.clear();
            retainedGaps.clear();
            retainedFrames = 0;
            approxHeldFrames.store (0, std::memory_order_relaxed);
            gapCount.store (0, std::memory_order_relaxed);
            return;
        }

        size_t droppedSegments = 0;
        while (retainedFrames > maxRetainedFrames && ! retainedSegments.empty())
        {
            const auto excess = retainedFrames - maxRetainedFrames;
            auto& front = retainedSegments.front();
            const auto frontLen = front.numFrames();
            if (frontLen <= excess)
            {
                retainedFrames -= frontLen;
                retainedSegments.pop_front();
                ++droppedSegments;
                continue;
            }

            // Trim `excess` frames from the front of the oldest segment and keep its blocks aligned.
            front.left.erase (front.left.begin(), front.left.begin() + static_cast<std::ptrdiff_t> (excess));
            if (front.right.size() >= static_cast<size_t> (excess))
                front.right.erase (front.right.begin(), front.right.begin() + static_cast<std::ptrdiff_t> (excess));
            front.startDeviceFrame += static_cast<std::uint64_t> (excess);

            std::int64_t toDrop = excess;
            while (toDrop > 0 && ! front.blocks.empty())
            {
                auto& b = front.blocks.front();
                if (b.numFrames <= toDrop)
                {
                    toDrop -= b.numFrames;
                    front.blocks.erase (front.blocks.begin());
                }
                else
                {
                    const double frac = static_cast<double> (toDrop) / static_cast<double> (b.numFrames);
                    b.startBeat += frac * (b.endBeat - b.startBeat);
                    b.deviceFrame += static_cast<std::uint64_t> (toDrop);
                    b.numFrames -= static_cast<std::int32_t> (toDrop);
                    toDrop = 0;
                }
            }
            if (! front.blocks.empty())
                front.startSequence = front.blocks.front().sequence;
            retainedFrames -= excess;
        }

        if (droppedSegments > 0)
        {
            std::vector<InputHistoryGap> kept;
            for (auto g : retainedGaps)
            {
                if (g.beforeSegment >= droppedSegments)
                {
                    g.beforeSegment -= droppedSegments;
                    g.afterSegment -= droppedSegments;
                    kept.push_back (g);
                }
            }
            retainedGaps = std::move (kept);
        }

        approxHeldFrames.store (retainedFrames, std::memory_order_relaxed);
        gapCount.store (retainedGaps.size(), std::memory_order_relaxed);
    }

    InputHistorySnapshot InputHistoryLog::snapshot()
    {
        drain();
        InputHistorySnapshot snap;
        snap.sampleRate = configuredRate;
        snap.numChannels = configuredChannels;
        snap.totalFrames = retainedFrames;
        snap.segments.assign (retainedSegments.begin(), retainedSegments.end());
        snap.gaps = retainedGaps;
        return snap;
    }

    std::int64_t InputHistoryLog::heldFrames() const noexcept
    {
        const auto sHead = stageSampleHead.load (std::memory_order_acquire);
        const auto sTail = stageSampleTail.load (std::memory_order_acquire);
        const auto pending = static_cast<std::int64_t> (sHead >= sTail ? (sHead - sTail) : 0);
        const auto total = approxHeldFrames.load (std::memory_order_relaxed) + pending;
        return maxRetainedFrames > 0 ? std::min (maxRetainedFrames, total) : 0;
    }

    double InputHistoryLog::heldSeconds() const noexcept
    {
        return configuredRate > 0.0 ? static_cast<double> (heldFrames()) / configuredRate : 0.0;
    }
}
