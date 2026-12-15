#include "ms/engine/PluginSandbox.h"

#include <ms/core/Paths.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#if ! JUCE_WINDOWS
 #include <sys/types.h>
 #include <unistd.h>
#endif

namespace ms::engine
{
    namespace
    {
        constexpr std::uint32_t frameMagic = 0x4D535342u;   // 'MSSB'
        constexpr std::uint32_t helloMagic = 0x4D534849u;   // 'MSHI'
        constexpr size_t frameHeaderBytes = 12;
        constexpr std::uint32_t maxFramePayloadBytes = static_cast<std::uint32_t> (HostedPlugin::maxStateBytes + 1024ull * 1024ull);
        constexpr int maxSandboxChannels = 32;
        constexpr int maxSandboxBlockSize = 65536;

        enum class MsgType : std::uint8_t
        {
            init      = 1,
            prepare   = 2,
            release   = 3,
            process   = 4,
            saveState = 5,
            loadState = 6,
            getParam  = 7,
            shutdown  = 8,
        };

        class ByteWriter
        {
        public:
            explicit ByteWriter (std::vector<std::uint8_t>& target) noexcept : buf (target) { buf.clear(); }

            void appendBytes (const void* src, size_t n)
            {
                if (n == 0)
                    return;
                const size_t oldSize = buf.size();
                buf.resize (oldSize + n);
                std::memcpy (buf.data() + oldSize, src, n);
            }

            template <typename T>
            void appendPod (const T& v)
            {
                static_assert (std::is_trivially_copyable_v<T>);
                appendBytes (&v, sizeof (T));
            }

            void appendString (const std::string& s)
            {
                const auto len = static_cast<std::uint32_t> (std::min<size_t> (s.size(), 1024u * 1024u));
                appendPod (len);
                appendBytes (s.data(), len);
            }

            void appendTransport (const HostTransport& t)
            {
                appendPod (static_cast<std::uint8_t> (t.playing ? 1 : 0));
                appendPod (static_cast<std::uint8_t> (t.recording ? 1 : 0));
                appendPod (static_cast<std::uint8_t> (t.looping ? 1 : 0));
                appendPod (t.bpm);
                appendPod (t.beat);
                appendPod (t.seconds);
                appendPod (t.samples);
                appendPod (t.barStartBeat);
                appendPod (static_cast<std::int32_t> (t.barNumber));
                appendPod (static_cast<std::int32_t> (t.timeSigNumerator));
                appendPod (static_cast<std::int32_t> (t.timeSigDenominator));
                appendPod (t.loopStartBeat);
                appendPod (t.loopEndBeat);
                appendPod (t.loopStartSeconds);
                appendPod (t.loopEndSeconds);
            }

        private:
            std::vector<std::uint8_t>& buf;
        };

        class ByteReader
        {
        public:
            ByteReader (const std::uint8_t* ptr, size_t len) noexcept : data (ptr), size (len) {}

            [[nodiscard]] bool readBytes (void* dst, size_t n) noexcept
            {
                if (n > size - pos)
                    return false;
                if (n > 0)
                    std::memcpy (dst, data + pos, n);
                pos += n;
                return true;
            }

            template <typename T>
            [[nodiscard]] bool readPod (T& out) noexcept
            {
                static_assert (std::is_trivially_copyable_v<T>);
                return readBytes (&out, sizeof (T));
            }

            [[nodiscard]] bool readString (std::string& out)
            {
                std::uint32_t len = 0;
                if (! readPod (len) || len > size - pos || len > 1024u * 1024u)
                    return false;
                out.assign (reinterpret_cast<const char*> (data + pos), len);
                pos += len;
                return true;
            }

            [[nodiscard]] bool readTransport (HostTransport& t) noexcept
            {
                std::uint8_t playing = 0, recording = 0, looping = 0;
                std::int32_t barNumber = 0, num = 4, den = 4;
                if (! readPod (playing) || ! readPod (recording) || ! readPod (looping)
                    || ! readPod (t.bpm) || ! readPod (t.beat) || ! readPod (t.seconds)
                    || ! readPod (t.samples) || ! readPod (t.barStartBeat)
                    || ! readPod (barNumber) || ! readPod (num) || ! readPod (den)
                    || ! readPod (t.loopStartBeat) || ! readPod (t.loopEndBeat)
                    || ! readPod (t.loopStartSeconds) || ! readPod (t.loopEndSeconds))
                    return false;
                t.playing = (playing != 0);
                t.recording = (recording != 0);
                t.looping = (looping != 0);
                t.barNumber = barNumber;
                t.timeSigNumerator = num;
                t.timeSigDenominator = den;
                return true;
            }

            [[nodiscard]] const std::uint8_t* remainingPtr (size_t n) noexcept
            {
                if (n > size - pos)
                    return nullptr;
                const auto* p = data + pos;
                pos += n;
                return p;
            }

        private:
            const std::uint8_t* data = nullptr;
            size_t size = 0;
            size_t pos = 0;
        };

        int remainingTimeoutMs (std::chrono::steady_clock::time_point deadline, bool infinite) noexcept
        {
            if (infinite)
                return -1;
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
                return 0;
            const auto rem = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now).count();
            return static_cast<int> (std::clamp<std::int64_t> (rem, 1, std::numeric_limits<int>::max()));
        }

        bool writeExact (juce::NamedPipe& pipe, const void* src, size_t totalBytes, int timeoutMs)
        {
            const auto* bytes = static_cast<const std::uint8_t*> (src);
            const bool infinite = (timeoutMs < 0);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (std::max (0, timeoutMs));
            size_t written = 0;
            while (written < totalBytes)
            {
                const int remMs = remainingTimeoutMs (deadline, infinite);
                if (! infinite && remMs <= 0)
                    return false;
                const int chunk = static_cast<int> (std::min<size_t> (totalBytes - written, 1024u * 1024u));
                const int n = pipe.write (bytes + written, chunk, remMs);
                if (n <= 0)
                    return false;
                written += static_cast<size_t> (n);
            }
            return true;
        }

        bool readExact (juce::NamedPipe& pipe, void* dst, size_t totalBytes, int timeoutMs)
        {
            auto* bytes = static_cast<std::uint8_t*> (dst);
            const bool infinite = (timeoutMs < 0);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (std::max (0, timeoutMs));
            size_t got = 0;
            while (got < totalBytes)
            {
                const int remMs = remainingTimeoutMs (deadline, infinite);
                if (! infinite && remMs <= 0)
                    return false;
                const int chunk = static_cast<int> (std::min<size_t> (totalBytes - got, 1024u * 1024u));
                const int n = pipe.read (bytes + got, chunk, remMs);
                if (n <= 0)
                    return false;
                got += static_cast<size_t> (n);
            }
            return true;
        }

        bool sendFrame (juce::NamedPipe& pipe, MsgType type, std::uint8_t status,
                        const std::vector<std::uint8_t>& payload,
                        std::vector<std::uint8_t>& wireBuf, int timeoutMs)
        {
            if (payload.size() > maxFramePayloadBytes)
                return false;
            wireBuf.resize (frameHeaderBytes + payload.size());
            const std::uint32_t magic = frameMagic;
            const auto typeByte = static_cast<std::uint8_t> (type);
            const std::uint16_t reserved = 0;
            const auto payloadSize = static_cast<std::uint32_t> (payload.size());
            std::memcpy (wireBuf.data() + 0, &magic, 4);
            wireBuf[4] = typeByte;
            wireBuf[5] = status;
            std::memcpy (wireBuf.data() + 6, &reserved, 2);
            std::memcpy (wireBuf.data() + 8, &payloadSize, 4);
            if (! payload.empty())
                std::memcpy (wireBuf.data() + frameHeaderBytes, payload.data(), payload.size());
            return writeExact (pipe, wireBuf.data(), wireBuf.size(), timeoutMs);
        }

        bool parseHeader (const std::uint8_t hdr[frameHeaderBytes],
                          MsgType& typeOut, std::uint8_t& statusOut, std::uint32_t& payloadSizeOut) noexcept
        {
            std::uint32_t magic = 0;
            std::memcpy (&magic, hdr, 4);
            if (magic != frameMagic)
                return false;
            typeOut = static_cast<MsgType> (hdr[4]);
            statusOut = hdr[5];
            std::memcpy (&payloadSizeOut, hdr + 8, 4);
            return payloadSizeOut <= maxFramePayloadBytes;
        }

        bool recvFrame (juce::NamedPipe& pipe, MsgType& typeOut, std::uint8_t& statusOut,
                        std::vector<std::uint8_t>& payloadOut, int timeoutMs)
        {
            std::uint8_t hdr[frameHeaderBytes] {};
            if (! readExact (pipe, hdr, frameHeaderBytes, timeoutMs))
                return false;
            std::uint32_t payloadSize = 0;
            if (! parseHeader (hdr, typeOut, statusOut, payloadSize))
                return false;
            payloadOut.resize (payloadSize);
            if (payloadSize == 0)
                return true;
            return readExact (pipe, payloadOut.data(), payloadSize, timeoutMs);
        }

        void zeroChannels (float* const* channels, int numChannels, int numSamples) noexcept
        {
            if (channels == nullptr || numChannels <= 0 || numSamples <= 0)
                return;
            for (int ch = 0; ch < numChannels; ++ch)
                if (channels[ch] != nullptr)
                    std::fill_n (channels[ch], numSamples, 0.0f);
        }
    }

    // ========================================================================= SandboxedHostedPlugin
    SandboxedHostedPlugin::~SandboxedHostedPlugin()
    {
        shutdownWorker();
    }

    void SandboxedHostedPlugin::shutdownWorker() noexcept
    {
        try
        {
            std::unique_lock<std::mutex> lock (ipcMutex);
            if (pipe != nullptr && pipe->isOpen() && ! crashed.load (std::memory_order_acquire))
            {
                txPayload.clear();
                MsgType replyType {};
                std::uint8_t replyStatus = 0;
                if (sendFrame (*pipe, MsgType::shutdown, 0, txPayload, txWire, 500))
                    (void) recvFrame (*pipe, replyType, replyStatus, rxPayload, 500);
            }
            if (pipe != nullptr)
                pipe->close();
            if (child != nullptr)
            {
                if (! crashed.load (std::memory_order_acquire))
                    (void) child->waitForProcessToFinish (800);
                if (child->isRunning())
                    child->kill();
                (void) child->waitForProcessToFinish (200);
            }
            pipe.reset();
            child.reset();
        }
        catch (...)
        {
        }
    }

    void SandboxedHostedPlugin::handleWorkerFault (const char* reason) noexcept
    {
        const bool firstFault = ! crashed.exchange (true, std::memory_order_acq_rel);
        prepared.store (false, std::memory_order_release);

        std::string reasonStr;
        try
        {
            reasonStr = reason != nullptr ? std::string (reason) : std::string ("worker fault");
            if (firstFault)
            {
                const std::lock_guard<std::mutex> fl (faultMutex);
                faultReason = reasonStr;
            }
            if (pipe != nullptr)
                pipe->close();
            if (child != nullptr && child->isRunning())
                child->kill();
        }
        catch (...)
        {
        }

        if (firstFault && onCrashCallback)
        {
            try
            {
                onCrashCallback (reasonStr);
            }
            catch (...)
            {
            }
        }
    }

    PluginInfo SandboxedHostedPlugin::info() const
    {
        PluginInfo out = cachedInfo;
        out.latencySamples = reportedLatency.load (std::memory_order_relaxed);
        out.hasSidechainInput = sidechainSupported.load (std::memory_order_relaxed);
        return out;
    }

    bool SandboxedHostedPlugin::prepare (double sampleRate, int maximumBlockSize, std::string& error)
    {
        if (crashed.load (std::memory_order_acquire))
        {
            error = "sandboxed plugin worker has crashed";
            return false;
        }
        if (sampleRate <= 0.0 || maximumBlockSize <= 0 || maximumBlockSize > maxSandboxBlockSize)
        {
            error = "invalid prepare parameters for sandboxed plugin";
            return false;
        }

        const std::lock_guard<std::mutex> lock (ipcMutex);
        if (crashed.load (std::memory_order_acquire) || pipe == nullptr || ! pipe->isOpen())
        {
            error = "sandboxed plugin worker is not connected";
            return false;
        }

        // Pre-allocate IPC buffers generously so audio-thread process() avoids heap allocations.
        const size_t audioBytes = static_cast<size_t> (maximumBlockSize) * static_cast<size_t> (maxSandboxChannels) * sizeof (float);
        const size_t reserveBytes = 65536u + audioBytes + static_cast<size_t> (maximumBlockSize) * 2u * sizeof (float);
        txPayload.reserve (reserveBytes);
        txWire.reserve (reserveBytes + frameHeaderBytes);
        rxPayload.reserve (reserveBytes);

        ByteWriter w (txPayload);
        w.appendPod (sampleRate);
        w.appendPod (static_cast<std::int32_t> (maximumBlockSize));

        if (! sendFrame (*pipe, MsgType::prepare, 0, txPayload, txWire, defaultControlTimeoutMs))
        {
            handleWorkerFault ("sandbox worker disconnected during prepare");
            error = "sandbox worker disconnected during prepare";
            return false;
        }

        MsgType replyType {};
        std::uint8_t replyStatus = 0;
        if (! recvFrame (*pipe, replyType, replyStatus, rxPayload, defaultControlTimeoutMs)
            || replyType != MsgType::prepare)
        {
            handleWorkerFault ("sandbox worker crashed or timed out during prepare");
            error = "sandbox worker crashed or timed out during prepare";
            return false;
        }

        ByteReader r (rxPayload.data(), rxPayload.size());
        std::uint8_t ok = 0;
        std::string workerErr;
        std::int32_t latency = 0;
        std::uint8_t takesExpr = 0;
        std::uint8_t hasSc = 0;
        if (! r.readPod (ok) || ! r.readString (workerErr) || ! r.readPod (latency)
            || ! r.readPod (takesExpr) || ! r.readPod (hasSc))
        {
            handleWorkerFault ("malformed prepare reply from sandbox worker");
            error = "malformed prepare reply from sandbox worker";
            return false;
        }
        if (ok == 0)
        {
            error = workerErr.empty() ? "sandboxed plugin failed to prepare" : workerErr;
            return false;
        }

        reportedLatency.store (latency, std::memory_order_relaxed);
        noteExpressions.store (takesExpr != 0, std::memory_order_relaxed);
        sidechainSupported.store (hasSc != 0, std::memory_order_relaxed);
        prepared.store (true, std::memory_order_release);
        return true;
    }

    void SandboxedHostedPlugin::release()
    {
        if (! prepared.exchange (false, std::memory_order_acq_rel))
            return;
        if (crashed.load (std::memory_order_acquire))
            return;

        const std::lock_guard<std::mutex> lock (ipcMutex);
        if (crashed.load (std::memory_order_acquire) || pipe == nullptr || ! pipe->isOpen())
            return;

        txPayload.clear();
        MsgType replyType {};
        std::uint8_t replyStatus = 0;
        if (sendFrame (*pipe, MsgType::release, 0, txPayload, txWire, 1000))
            (void) recvFrame (*pipe, replyType, replyStatus, rxPayload, 1000);
    }

    void SandboxedHostedPlugin::setTransport (const HostTransport& transport) noexcept
    {
        pendingTransport = transport;
        hasPendingTransport = true;
    }

    void SandboxedHostedPlugin::setSidechain (const float* left, const float* right) noexcept
    {
        pendingSidechainL = left;
        pendingSidechainR = right;
    }

    void SandboxedHostedPlugin::process (float* const* channels, int numChannels, int numSamples,
                                         const juce::MidiBuffer& midi) noexcept
    {
        const auto startTime = std::chrono::steady_clock::now();
        const auto* scL = pendingSidechainL;
        const auto* scR = pendingSidechainR;
        pendingSidechainL = nullptr;
        pendingSidechainR = nullptr;

        if (channels == nullptr || numChannels <= 0 || numSamples <= 0)
            return;

        if (crashed.load (std::memory_order_acquire) || ! prepared.load (std::memory_order_acquire))
        {
            zeroChannels (channels, numChannels, numSamples);
            return;
        }

        const int clampedChannels = std::min (numChannels, maxSandboxChannels);

        try
        {
            const std::lock_guard<std::mutex> lock (ipcMutex);
            if (crashed.load (std::memory_order_acquire) || ! prepared.load (std::memory_order_acquire)
                || pipe == nullptr || ! pipe->isOpen())
            {
                zeroChannels (channels, numChannels, numSamples);
                return;
            }

            if (child != nullptr && ! child->isRunning())
            {
                zeroChannels (channels, numChannels, numSamples);
                handleWorkerFault ("sandbox worker process exited unexpectedly");
                return;
            }

            ByteWriter w (txPayload);
            w.appendPod (static_cast<std::int32_t> (clampedChannels));
            w.appendPod (static_cast<std::int32_t> (numSamples));

            // Transport
            w.appendPod (static_cast<std::uint8_t> (hasPendingTransport ? 1 : 0));
            if (hasPendingTransport)
                w.appendTransport (pendingTransport);

            // Sidechain (optional stereo key)
            const bool hasSc = (scL != nullptr || scR != nullptr);
            w.appendPod (static_cast<std::uint8_t> (hasSc ? 1 : 0));
            if (hasSc)
            {
                if (scL != nullptr)
                    w.appendBytes (scL, static_cast<size_t> (numSamples) * sizeof (float));
                else
                {
                    const size_t oldSz = txPayload.size();
                    txPayload.resize (oldSz + static_cast<size_t> (numSamples) * sizeof (float), 0);
                }
                if (scR != nullptr)
                    w.appendBytes (scR, static_cast<size_t> (numSamples) * sizeof (float));
                else
                {
                    const size_t oldSz = txPayload.size();
                    txPayload.resize (oldSz + static_cast<size_t> (numSamples) * sizeof (float), 0);
                }
            }

            // Parameter updates staged from any thread
            const size_t paramCountOffset = txPayload.size();
            std::uint32_t paramUpdates = 0;
            w.appendPod (paramUpdates);
            for (size_t i = 0; i < stagedParamCount; ++i)
            {
                if (stagedParamDirty[i].exchange (0, std::memory_order_acquire) != 0)
                {
                    w.appendPod (static_cast<std::int32_t> (i));
                    w.appendPod (stagedParamValues[i].load (std::memory_order_relaxed));
                    ++paramUpdates;
                }
            }
            if (paramUpdates > 0)
                std::memcpy (txPayload.data() + paramCountOffset, &paramUpdates, sizeof (paramUpdates));

            // MIDI events
            const size_t midiCountOffset = txPayload.size();
            std::uint32_t midiCount = 0;
            w.appendPod (midiCount);
            for (const auto meta : midi)
            {
                if (meta.numBytes <= 0)
                    continue;
                w.appendPod (static_cast<std::int32_t> (meta.samplePosition));
                w.appendPod (static_cast<std::uint32_t> (meta.numBytes));
                w.appendBytes (meta.data, static_cast<size_t> (meta.numBytes));
                ++midiCount;
            }
            if (midiCount > 0)
                std::memcpy (txPayload.data() + midiCountOffset, &midiCount, sizeof (midiCount));

            // Audio input samples
            for (int ch = 0; ch < clampedChannels; ++ch)
            {
                if (channels[ch] != nullptr)
                    w.appendBytes (channels[ch], static_cast<size_t> (numSamples) * sizeof (float));
                else
                {
                    const size_t oldSz = txPayload.size();
                    txPayload.resize (oldSz + static_cast<size_t> (numSamples) * sizeof (float), 0);
                }
            }

            const int timeoutMs = blockWatchdogMs.load (std::memory_order_relaxed);
            if (! sendFrame (*pipe, MsgType::process, 0, txPayload, txWire, timeoutMs))
            {
                zeroChannels (channels, numChannels, numSamples);
                handleWorkerFault ("sandbox worker write failed or timed out during process");
                return;
            }

            MsgType replyType {};
            std::uint8_t replyStatus = 0;
            if (! recvFrame (*pipe, replyType, replyStatus, rxPayload, timeoutMs)
                || replyType != MsgType::process)
            {
                zeroChannels (channels, numChannels, numSamples);
                const bool exited = (child != nullptr && ! child->isRunning());
                handleWorkerFault (exited ? "sandbox worker crashed during process"
                                          : "sandbox worker exceeded block watchdog timeout");
                return;
            }

            ByteReader r (rxPayload.data(), rxPayload.size());
            std::uint8_t ok = 0;
            std::int32_t latency = 0;
            std::uint8_t latChanged = 0;
            if (! r.readPod (ok) || ! r.readPod (latency) || ! r.readPod (latChanged) || ok == 0)
            {
                zeroChannels (channels, numChannels, numSamples);
                handleWorkerFault ("sandbox worker returned invalid process reply");
                return;
            }

            const size_t chBytes = static_cast<size_t> (numSamples) * sizeof (float);
            const auto* audioPtr = r.remainingPtr (static_cast<size_t> (clampedChannels) * chBytes);
            if (audioPtr == nullptr)
            {
                zeroChannels (channels, numChannels, numSamples);
                handleWorkerFault ("sandbox worker returned truncated audio block");
                return;
            }

            for (int ch = 0; ch < clampedChannels; ++ch)
                if (channels[ch] != nullptr)
                    std::memcpy (channels[ch], audioPtr + static_cast<size_t> (ch) * chBytes, chBytes);
            for (int ch = clampedChannels; ch < numChannels; ++ch)
                if (channels[ch] != nullptr)
                    std::fill_n (channels[ch], numSamples, 0.0f);

            reportedLatency.store (latency, std::memory_order_relaxed);
            if (latChanged != 0)
                latencyChangedFlag.store (true, std::memory_order_release);

            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds> (
                std::chrono::steady_clock::now() - startTime).count();
            lastProcessMicros.store (std::max<std::int64_t> (0, elapsed), std::memory_order_relaxed);
        }
        catch (...)
        {
            zeroChannels (channels, numChannels, numSamples);
            handleWorkerFault ("unexpected host IPC error during sandbox process");
        }
    }

    bool SandboxedHostedPlugin::takeLatencyChanged() noexcept
    {
        return latencyChangedFlag.exchange (false, std::memory_order_acq_rel);
    }

    std::unique_ptr<juce::Component> SandboxedHostedPlugin::createEditor()
    {
        return nullptr;
    }

    bool SandboxedHostedPlugin::saveState (std::vector<std::uint8_t>& out)
    {
        if (crashed.load (std::memory_order_acquire))
            return false;

        const std::lock_guard<std::mutex> lock (ipcMutex);
        if (crashed.load (std::memory_order_acquire) || pipe == nullptr || ! pipe->isOpen())
            return false;

        txPayload.clear();
        if (! sendFrame (*pipe, MsgType::saveState, 0, txPayload, txWire, defaultControlTimeoutMs))
        {
            handleWorkerFault ("sandbox worker disconnected during saveState");
            return false;
        }

        MsgType replyType {};
        std::uint8_t replyStatus = 0;
        if (! recvFrame (*pipe, replyType, replyStatus, rxPayload, defaultControlTimeoutMs)
            || replyType != MsgType::saveState)
        {
            handleWorkerFault ("sandbox worker failed during saveState");
            return false;
        }

        ByteReader r (rxPayload.data(), rxPayload.size());
        std::uint8_t ok = 0;
        std::uint32_t stateSize = 0;
        if (! r.readPod (ok) || ! r.readPod (stateSize) || ok == 0 || stateSize > maxStateBytes)
            return false;
        const auto* bytes = r.remainingPtr (stateSize);
        if (bytes == nullptr)
            return false;
        out.assign (bytes, bytes + stateSize);
        return true;
    }

    bool SandboxedHostedPlugin::loadState (const std::vector<std::uint8_t>& data)
    {
        if (crashed.load (std::memory_order_acquire) || data.size() > maxStateBytes)
            return false;

        const std::lock_guard<std::mutex> lock (ipcMutex);
        if (crashed.load (std::memory_order_acquire) || pipe == nullptr || ! pipe->isOpen())
            return false;

        ByteWriter w (txPayload);
        w.appendPod (static_cast<std::uint32_t> (data.size()));
        if (! data.empty())
            w.appendBytes (data.data(), data.size());

        if (! sendFrame (*pipe, MsgType::loadState, 0, txPayload, txWire, defaultControlTimeoutMs))
        {
            handleWorkerFault ("sandbox worker disconnected during loadState");
            return false;
        }

        MsgType replyType {};
        std::uint8_t replyStatus = 0;
        if (! recvFrame (*pipe, replyType, replyStatus, rxPayload, defaultControlTimeoutMs)
            || replyType != MsgType::loadState)
        {
            handleWorkerFault ("sandbox worker failed during loadState");
            return false;
        }

        ByteReader r (rxPayload.data(), rxPayload.size());
        std::uint8_t ok = 0;
        return r.readPod (ok) && ok != 0;
    }

    std::vector<PluginParameter> SandboxedHostedPlugin::parameters()
    {
        return cachedParams;
    }

    float SandboxedHostedPlugin::parameterValue (int index)
    {
        if (index < 0 || static_cast<size_t> (index) >= stagedParamCount)
            return 0.0f;
        if (stagedParamDirty[static_cast<size_t> (index)].load (std::memory_order_acquire) != 0)
            return stagedParamValues[static_cast<size_t> (index)].load (std::memory_order_relaxed);
        if (crashed.load (std::memory_order_acquire))
            return stagedParamValues[static_cast<size_t> (index)].load (std::memory_order_relaxed);

        const std::lock_guard<std::mutex> lock (ipcMutex);
        if (crashed.load (std::memory_order_acquire) || pipe == nullptr || ! pipe->isOpen())
            return stagedParamValues[static_cast<size_t> (index)].load (std::memory_order_relaxed);

        ByteWriter w (txPayload);
        w.appendPod (static_cast<std::int32_t> (index));
        if (! sendFrame (*pipe, MsgType::getParam, 0, txPayload, txWire, defaultControlTimeoutMs))
        {
            handleWorkerFault ("sandbox worker disconnected during getParam");
            return 0.0f;
        }

        MsgType replyType {};
        std::uint8_t replyStatus = 0;
        if (! recvFrame (*pipe, replyType, replyStatus, rxPayload, defaultControlTimeoutMs)
            || replyType != MsgType::getParam)
        {
            handleWorkerFault ("sandbox worker failed during getParam");
            return 0.0f;
        }

        ByteReader r (rxPayload.data(), rxPayload.size());
        std::uint8_t ok = 0;
        float val = 0.0f;
        if (! r.readPod (ok) || ! r.readPod (val) || ok == 0)
            return 0.0f;
        return val;
    }

    void SandboxedHostedPlugin::setParameter (int index, float normalized) noexcept
    {
        if (index < 0 || static_cast<size_t> (index) >= stagedParamCount)
            return;
        const auto idx = static_cast<size_t> (index);
        stagedParamValues[idx].store (std::clamp (normalized, 0.0f, 1.0f), std::memory_order_relaxed);
        stagedParamDirty[idx].store (1, std::memory_order_release);
    }

    bool SandboxedHostedPlugin::takesNoteExpressions() const noexcept
    {
        return noteExpressions.load (std::memory_order_relaxed);
    }

    std::string SandboxedHostedPlugin::crashReason() const
    {
        const std::lock_guard<std::mutex> fl (faultMutex);
        return faultReason;
    }

    bool SandboxedHostedPlugin::isWorkerRunning() const noexcept
    {
        return child != nullptr && child->isRunning();
    }

    void SandboxedHostedPlugin::setWatchdogTimeoutMs (int timeoutMs) noexcept
    {
        blockWatchdogMs.store (std::max (20, timeoutMs), std::memory_order_relaxed);
    }

    std::unique_ptr<SandboxedHostedPlugin> SandboxedHostedPlugin::load (
        const juce::File& helperExe,
        const std::filesystem::path& file,
        double sampleRate,
        int blockSize,
        std::string& error,
        PluginRole prefer,
        SandboxCrashCallback onCrash,
        const juce::StringArray& extraWorkerArgs,
        int blockWatchdogMs,
        bool* helperLaunchFailedOut)
    {
        if (helperLaunchFailedOut != nullptr)
            *helperLaunchFailedOut = false;

        if (! helperExe.existsAsFile())
        {
            if (helperLaunchFailedOut != nullptr)
                *helperLaunchFailedOut = true;
            error = "sandbox helper executable not found: " + helperExe.getFullPathName().toStdString();
            return nullptr;
        }

        const auto utf8PluginPath = core::pathToUtf8 (file);
        if (utf8PluginPath.empty())
        {
            error = "empty plugin file path";
            return nullptr;
        }

        const auto pipeName = "ms_sandbox_" + juce::Uuid().toString().substring (0, 16);
        auto instance = std::unique_ptr<SandboxedHostedPlugin> (new SandboxedHostedPlugin());
        instance->onCrashCallback = std::move (onCrash);
        instance->blockWatchdogMs.store (std::max (20, blockWatchdogMs), std::memory_order_relaxed);
        instance->pipe = std::make_unique<juce::NamedPipe>();
        if (! instance->pipe->createNewPipe (pipeName, true))
        {
            error = "failed to create sandbox IPC pipe";
            return nullptr;
        }

        juce::StringArray args;
        args.add (helperExe.getFullPathName());
        args.add ("--plugin-host-worker");
        args.add (pipeName);
        args.add ("--plugin-file");
        args.add (juce::String::fromUTF8 (utf8PluginPath.c_str()));
        args.add ("--role");
        args.add (prefer == PluginRole::effect ? "effect" : "instrument");
        for (const auto& extra : extraWorkerArgs)
            args.add (extra);

        instance->child = std::make_unique<juce::ChildProcess>();
        if (! instance->child->start (args, 0))
        {
            if (helperLaunchFailedOut != nullptr)
                *helperLaunchFailedOut = true;
            error = "failed to launch sandbox worker process";
            return nullptr;
        }

        // Wait for worker HELLO handshake (4-byte atomic write) while monitoring worker liveness.
        const auto handshakeDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (defaultInitTimeoutMs);
        std::uint32_t hello = 0;
        bool connected = false;
        while (std::chrono::steady_clock::now() < handshakeDeadline)
        {
            const int got = instance->pipe->read (&hello, sizeof (hello), 50);
            if (got == static_cast<int> (sizeof (hello)))
            {
                connected = (hello == helloMagic);
                break;
            }
            if (! instance->child->isRunning())
            {
                if (helperLaunchFailedOut != nullptr)
                    *helperLaunchFailedOut = true;
                error = "sandbox worker exited before connecting";
                return nullptr;
            }
        }
        if (! connected)
        {
            if (helperLaunchFailedOut != nullptr)
                *helperLaunchFailedOut = true;
            instance->child->kill();
            error = "sandbox worker timed out during startup handshake";
            return nullptr;
        }

        // Send Init request with initial sampleRate / blockSize.
        ByteWriter w (instance->txPayload);
        w.appendPod (sampleRate > 0.0 ? sampleRate : 48000.0);
        w.appendPod (static_cast<std::int32_t> (blockSize > 0 ? blockSize : 512));

        if (! sendFrame (*instance->pipe, MsgType::init, 0, instance->txPayload, instance->txWire, defaultInitTimeoutMs))
        {
            instance->child->kill();
            error = "failed to send Init to sandbox worker";
            return nullptr;
        }

        MsgType replyType {};
        std::uint8_t replyStatus = 0;
        if (! recvFrame (*instance->pipe, replyType, replyStatus, instance->rxPayload, defaultInitTimeoutMs)
            || replyType != MsgType::init)
        {
            instance->child->kill();
            error = "sandbox worker crashed or timed out while loading plugin";
            return nullptr;
        }

        ByteReader r (instance->rxPayload.data(), instance->rxPayload.size());
        std::uint8_t ok = 0;
        std::string workerError;
        if (! r.readPod (ok) || ! r.readString (workerError))
        {
            instance->child->kill();
            error = "malformed Init reply from sandbox worker";
            return nullptr;
        }
        if (ok == 0)
        {
            error = workerError.empty() ? "sandbox worker could not load plugin" : workerError;
            return nullptr;
        }

        std::uint8_t isInstrument = 0, hasEditor = 0, hasSidechain = 0, takesExpr = 0;
        std::int32_t latency = 0;
        std::uint32_t paramCount = 0;
        if (! r.readString (instance->cachedInfo.name)
            || ! r.readString (instance->cachedInfo.vendor)
            || ! r.readString (instance->cachedInfo.version)
            || ! r.readString (instance->cachedInfo.format)
            || ! r.readString (instance->cachedInfo.stableId)
            || ! r.readString (instance->cachedInfo.category)
            || ! r.readPod (isInstrument)
            || ! r.readPod (hasEditor)
            || ! r.readPod (latency)
            || ! r.readPod (hasSidechain)
            || ! r.readPod (takesExpr)
            || ! r.readPod (paramCount)
            || paramCount > 16384u)
        {
            instance->child->kill();
            error = "truncated metadata in sandbox Init reply";
            return nullptr;
        }

        instance->cachedInfo.isInstrument = (isInstrument != 0);
        // Out-of-process native GUI embedding is not exposed through createEditor() yet.
        instance->cachedInfo.hasEditor = false;
        instance->cachedInfo.latencySamples = latency;
        instance->cachedInfo.hasSidechainInput = (hasSidechain != 0);
        instance->sidechainSupported.store (hasSidechain != 0, std::memory_order_relaxed);
        instance->reportedLatency.store (latency, std::memory_order_relaxed);
        instance->noteExpressions.store (takesExpr != 0, std::memory_order_relaxed);

        instance->cachedParams.resize (paramCount);
        instance->stagedParamCount = paramCount;
        if (paramCount > 0)
        {
            instance->stagedParamValues = std::make_unique<std::atomic<float>[]> (paramCount);
            instance->stagedParamDirty = std::make_unique<std::atomic<std::uint8_t>[]> (paramCount);
        }
        for (std::uint32_t i = 0; i < paramCount; ++i)
        {
            auto& p = instance->cachedParams[i];
            std::int32_t steps = 0;
            if (! r.readString (p.id) || ! r.readString (p.name)
                || ! r.readPod (p.defaultValue) || ! r.readPod (steps))
            {
                instance->child->kill();
                error = "truncated parameter list in sandbox Init reply";
                return nullptr;
            }
            p.steps = steps;
            instance->stagedParamValues[i].store (p.defaultValue, std::memory_order_relaxed);
            instance->stagedParamDirty[i].store (0, std::memory_order_relaxed);
        }

        return instance;
    }

    std::unique_ptr<SandboxedHostedPlugin> loadPluginFileSandboxed (
        const juce::File& helperExe,
        const std::filesystem::path& file,
        double sampleRate,
        int blockSize,
        std::string& error,
        PluginRole prefer,
        SandboxCrashCallback onCrash,
        const juce::StringArray& extraWorkerArgs,
        int blockWatchdogMs,
        bool* helperLaunchFailedOut)
    {
        return SandboxedHostedPlugin::load (helperExe, file, sampleRate, blockSize, error, prefer,
                                            std::move (onCrash), extraWorkerArgs, blockWatchdogMs,
                                            helperLaunchFailedOut);
    }

    // ========================================================================= runPluginHostWorker
    int runPluginHostWorker (const juce::String& pipeName,
                             const juce::File& pluginFile,
                             PluginRole prefer,
                             int crashAfterBlocks,
                             bool hangOnProcess)
    {
        if (pipeName.isEmpty() || ! pluginFile.exists())
            return 2;

       #if ! JUCE_WINDOWS
        const pid_t parentPid = ::getppid();
       #endif

        juce::NamedPipe pipe;
        const auto connectDeadline = std::chrono::steady_clock::now() + std::chrono::seconds (5);
        bool opened = false;
        while (std::chrono::steady_clock::now() < connectDeadline)
        {
            if (pipe.openExisting (pipeName))
            {
                opened = true;
                break;
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        if (! opened)
            return 3;

        // Send 4-byte HELLO magic so host knows both ends are connected.
        const std::uint32_t hello = helloMagic;
        if (! writeExact (pipe, &hello, sizeof (hello), 5000))
            return 4;

        std::vector<std::uint8_t> rxPayload;
        std::vector<std::uint8_t> txPayload;
        std::vector<std::uint8_t> txWire;

        // Receive Init frame.
        MsgType initType {};
        std::uint8_t initStatus = 0;
        if (! recvFrame (pipe, initType, initStatus, rxPayload, 10000) || initType != MsgType::init)
            return 5;

        double initRate = 48000.0;
        std::int32_t initBlock = 512;
        {
            ByteReader r (rxPayload.data(), rxPayload.size());
            if (! r.readPod (initRate) || ! r.readPod (initBlock))
                return 6;
        }

        std::string loadError;
        auto plugin = loadPluginFile (core::pathFromUtf8 (pluginFile.getFullPathName().toStdString()),
                                      initRate, initBlock, loadError, prefer);
        {
            ByteWriter w (txPayload);
            if (plugin == nullptr)
            {
                w.appendPod (static_cast<std::uint8_t> (0));
                w.appendString (loadError.empty() ? std::string ("could not load plugin") : loadError);
                (void) sendFrame (pipe, MsgType::init, 1, txPayload, txWire, 5000);
                return 1;
            }

            const auto pi = plugin->info();
            const auto params = plugin->parameters();
            w.appendPod (static_cast<std::uint8_t> (1));
            w.appendString ({});
            w.appendString (pi.name);
            w.appendString (pi.vendor);
            w.appendString (pi.version);
            w.appendString (pi.format);
            w.appendString (pi.stableId);
            w.appendString (pi.category);
            w.appendPod (static_cast<std::uint8_t> (pi.isInstrument ? 1 : 0));
            w.appendPod (static_cast<std::uint8_t> (pi.hasEditor ? 1 : 0));
            w.appendPod (static_cast<std::int32_t> (pi.latencySamples));
            w.appendPod (static_cast<std::uint8_t> (pi.hasSidechainInput ? 1 : 0));
            w.appendPod (static_cast<std::uint8_t> (plugin->takesNoteExpressions() ? 1 : 0));
            w.appendPod (static_cast<std::uint32_t> (params.size()));
            for (const auto& p : params)
            {
                w.appendString (p.id);
                w.appendString (p.name);
                w.appendPod (p.defaultValue);
                w.appendPod (static_cast<std::int32_t> (p.steps));
            }
            if (! sendFrame (pipe, MsgType::init, 0, txPayload, txWire, 5000))
                return 7;
        }

        bool pluginPrepared = false;
        int preparedMaxBlock = 0;
        int blocksProcessed = 0;
        juce::AudioBuffer<float> audioBuf;
        std::vector<float> sidechainL, sidechainR;
        std::vector<float*> chPtrs;
        juce::MidiBuffer midiBuf;

        // Main worker IPC loop.
        for (;;)
        {
            std::uint8_t hdr[frameHeaderBytes] {};
           #if JUCE_WINDOWS
            if (! readExact (pipe, hdr, frameHeaderBytes, -1))
                break;
           #else
            bool gotHeader = false;
            while (! gotHeader)
            {
                const int n = pipe.read (hdr, static_cast<int> (frameHeaderBytes), 1000);
                if (n == static_cast<int> (frameHeaderBytes))
                {
                    gotHeader = true;
                    break;
                }
                if (n > 0)
                {
                    if (readExact (pipe, hdr + n, frameHeaderBytes - static_cast<size_t> (n), 2000))
                    {
                        gotHeader = true;
                        break;
                    }
                    break;
                }
                if (! pipe.isOpen() || ::getppid() != parentPid)
                    break;
            }
            if (! gotHeader)
                break;
           #endif

            MsgType msgType {};
            std::uint8_t msgStatus = 0;
            std::uint32_t payloadSize = 0;
            if (! parseHeader (hdr, msgType, msgStatus, payloadSize))
                break;
            rxPayload.resize (payloadSize);
            if (payloadSize > 0 && ! readExact (pipe, rxPayload.data(), payloadSize, 5000))
                break;

            if (msgType == MsgType::shutdown)
            {
                if (pluginPrepared)
                {
                    plugin->release();
                    pluginPrepared = false;
                }
                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (1));
                (void) sendFrame (pipe, MsgType::shutdown, 0, txPayload, txWire, 1000);
                return 0;
            }

            if (msgType == MsgType::prepare)
            {
                ByteReader r (rxPayload.data(), rxPayload.size());
                double sr = 48000.0;
                std::int32_t maxBlock = 512;
                std::string prepErr;
                bool ok = false;
                if (r.readPod (sr) && r.readPod (maxBlock) && sr > 0.0 && maxBlock > 0 && maxBlock <= maxSandboxBlockSize)
                {
                    if (pluginPrepared)
                    {
                        plugin->release();
                        pluginPrepared = false;
                    }
                    ok = plugin->prepare (sr, maxBlock, prepErr);
                    if (ok)
                    {
                        pluginPrepared = true;
                        preparedMaxBlock = maxBlock;
                        audioBuf.setSize (maxSandboxChannels, maxBlock, false, true, true);
                        sidechainL.assign (static_cast<size_t> (maxBlock), 0.0f);
                        sidechainR.assign (static_cast<size_t> (maxBlock), 0.0f);
                        chPtrs.resize (static_cast<size_t> (maxSandboxChannels));
                        midiBuf.ensureSize (32768);
                    }
                }
                else
                {
                    prepErr = "invalid prepare arguments";
                }

                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (ok ? 1 : 0));
                w.appendString (prepErr);
                w.appendPod (static_cast<std::int32_t> (plugin->info().latencySamples));
                w.appendPod (static_cast<std::uint8_t> (plugin->takesNoteExpressions() ? 1 : 0));
                w.appendPod (static_cast<std::uint8_t> (plugin->info().hasSidechainInput ? 1 : 0));
                if (! sendFrame (pipe, MsgType::prepare, ok ? 0 : 1, txPayload, txWire, 5000))
                    break;
            }
            else if (msgType == MsgType::release)
            {
                if (pluginPrepared)
                {
                    plugin->release();
                    pluginPrepared = false;
                }
                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (1));
                if (! sendFrame (pipe, MsgType::release, 0, txPayload, txWire, 2000))
                    break;
            }
            else if (msgType == MsgType::process)
            {
                // Deterministic fault injection hooks for automated tests.
                if (hangOnProcess)
                    std::this_thread::sleep_for (std::chrono::minutes (5));
                if (crashAfterBlocks > 0 && blocksProcessed >= crashAfterBlocks)
                    std::_Exit (139);

                ByteReader r (rxPayload.data(), rxPayload.size());
                std::int32_t numChannels = 0, numSamples = 0;
                std::uint8_t hasTransport = 0, hasSc = 0;
                if (! r.readPod (numChannels) || ! r.readPod (numSamples) || ! r.readPod (hasTransport)
                    || numChannels <= 0 || numChannels > maxSandboxChannels
                    || numSamples <= 0 || numSamples > preparedMaxBlock || ! pluginPrepared)
                {
                    ByteWriter w (txPayload);
                    w.appendPod (static_cast<std::uint8_t> (0));
                    w.appendPod (static_cast<std::int32_t> (0));
                    w.appendPod (static_cast<std::uint8_t> (0));
                    if (! sendFrame (pipe, MsgType::process, 1, txPayload, txWire, 2000))
                        break;
                    continue;
                }

                if (hasTransport != 0)
                {
                    HostTransport transport;
                    if (! r.readTransport (transport))
                        break;
                    plugin->setTransport (transport);
                }

                if (! r.readPod (hasSc))
                    break;
                const size_t chBytes = static_cast<size_t> (numSamples) * sizeof (float);
                if (hasSc != 0)
                {
                    if (! r.readBytes (sidechainL.data(), chBytes) || ! r.readBytes (sidechainR.data(), chBytes))
                        break;
                    plugin->setSidechain (sidechainL.data(), sidechainR.data());
                }
                else
                {
                    plugin->setSidechain (nullptr, nullptr);
                }

                std::uint32_t paramUpdates = 0;
                if (! r.readPod (paramUpdates) || paramUpdates > 16384u)
                    break;
                for (std::uint32_t i = 0; i < paramUpdates; ++i)
                {
                    std::int32_t idx = -1;
                    float val = 0.0f;
                    if (! r.readPod (idx) || ! r.readPod (val))
                        return 8;
                    plugin->setParameter (idx, val);
                }

                midiBuf.clear();
                std::uint32_t midiCount = 0;
                if (! r.readPod (midiCount) || midiCount > 65536u)
                    break;
                for (std::uint32_t i = 0; i < midiCount; ++i)
                {
                    std::int32_t samplePos = 0;
                    std::uint32_t numBytes = 0;
                    if (! r.readPod (samplePos) || ! r.readPod (numBytes) || numBytes > 4096u)
                        return 9;
                    const auto* raw = r.remainingPtr (numBytes);
                    if (raw == nullptr)
                        return 9;
                    midiBuf.addEvent (raw, static_cast<int> (numBytes), samplePos);
                }

                for (int ch = 0; ch < numChannels; ++ch)
                {
                    chPtrs[static_cast<size_t> (ch)] = audioBuf.getWritePointer (ch);
                    if (! r.readBytes (chPtrs[static_cast<size_t> (ch)], chBytes))
                        return 10;
                }

                plugin->process (chPtrs.data(), numChannels, numSamples, midiBuf);
                const bool latChanged = plugin->takeLatencyChanged();
                const int latency = plugin->info().latencySamples;

                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (1));
                w.appendPod (static_cast<std::int32_t> (latency));
                w.appendPod (static_cast<std::uint8_t> (latChanged ? 1 : 0));
                for (int ch = 0; ch < numChannels; ++ch)
                    w.appendBytes (chPtrs[static_cast<size_t> (ch)], chBytes);

                if (! sendFrame (pipe, MsgType::process, 0, txPayload, txWire, 2000))
                    break;
                ++blocksProcessed;
            }
            else if (msgType == MsgType::saveState)
            {
                std::vector<std::uint8_t> state;
                const bool ok = plugin->saveState (state) && state.size() <= HostedPlugin::maxStateBytes;
                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (ok ? 1 : 0));
                w.appendPod (static_cast<std::uint32_t> (ok ? state.size() : 0));
                if (ok && ! state.empty())
                    w.appendBytes (state.data(), state.size());
                if (! sendFrame (pipe, MsgType::saveState, ok ? 0 : 1, txPayload, txWire, 5000))
                    break;
            }
            else if (msgType == MsgType::loadState)
            {
                ByteReader r (rxPayload.data(), rxPayload.size());
                std::uint32_t stateSize = 0;
                bool ok = false;
                if (r.readPod (stateSize) && stateSize <= HostedPlugin::maxStateBytes)
                {
                    const auto* raw = r.remainingPtr (stateSize);
                    if (raw != nullptr)
                    {
                        std::vector<std::uint8_t> state (raw, raw + stateSize);
                        ok = plugin->loadState (state);
                    }
                }
                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (ok ? 1 : 0));
                if (! sendFrame (pipe, MsgType::loadState, ok ? 0 : 1, txPayload, txWire, 5000))
                    break;
            }
            else if (msgType == MsgType::getParam)
            {
                ByteReader r (rxPayload.data(), rxPayload.size());
                std::int32_t index = -1;
                bool ok = false;
                float val = 0.0f;
                if (r.readPod (index) && index >= 0)
                {
                    val = plugin->parameterValue (index);
                    ok = true;
                }
                ByteWriter w (txPayload);
                w.appendPod (static_cast<std::uint8_t> (ok ? 1 : 0));
                w.appendPod (val);
                if (! sendFrame (pipe, MsgType::getParam, ok ? 0 : 1, txPayload, txWire, 2000))
                    break;
            }
        }

        if (plugin != nullptr && pluginPrepared)
            plugin->release();
        return 0;
    }
}
